/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/saved_search/saved_search_box.h"

#include "ayu/data/ayu_database.h"
#include "ayu/ui/message_history/history_section.h"
#include "ayu/utils/telegram_helpers.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "base/weak_qptr.h"
#include "crl/crl_async.h"
#include "crl/crl_on_main.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_key.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/box_content.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/text/text.h"
#include "ui/ui_utility.h"
#include "ui/userpic_view.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/multi_select.h"
#include "ui/wrap/vertical_layout.h"
#include "core/file_utilities.h"
#include "plugins/runtime/flua_runtime.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>

namespace Fuckgram {
namespace {

constexpr auto kPerPage = 50;
constexpr auto kSearchDelay = crl::time(300);
constexpr auto kTextLines = 2;
constexpr auto kPreloadRows = 5;
constexpr auto kSnippetLead = 40;
constexpr auto kSnippetLimit = 400;

enum class Kind {
	All,
	Deleted,
	Edited,
};

enum class Period {
	Any,
	Today,
	Week,
	Month,
};

const TextParseOptions kSnippetOptions = {
	TextParseMultiline, // flags
	0, // maxw
	0, // maxh
	Qt::LayoutDirectionAuto, // dir
};

struct Entry {
	AyuDatabase::SavedSearchRow row;
	PeerData *chat = nullptr;
	QString chatName;
	QString senderName;
	QString dateText;
	QString matched; // the exact matched part, to search for it in the chat
	Ui::Text::String text;
	Ui::PeerUserpicView userpic;
};

[[nodiscard]] PeerData *ResolveDialog(
		not_null<Main::Session*> session,
		ID dialogId) {
	auto &data = session->data();
	if (dialogId > 0) {
		return data.userLoaded(UserId(BareId(dialogId)));
	} else if (dialogId < 0) {
		const auto bare = BareId(-dialogId);
		if (const auto channel = data.channelLoaded(ChannelId(bare))) {
			return channel;
		}
		return data.chatLoaded(ChatId(bare));
	}
	return nullptr;
}

[[nodiscard]] PeerData *ResolveSender(
		not_null<Main::Session*> session,
		ID fromId) {
	if (fromId <= 0) {
		return nullptr;
	}
	auto &data = session->data();
	const auto bare = BareId(fromId);
	if (const auto user = data.userLoaded(UserId(bare))) {
		return user;
	} else if (const auto channel = data.channelLoaded(ChannelId(bare))) {
		return channel;
	}
	return data.chatLoaded(ChatId(bare));
}

[[nodiscard]] QString PeerName(not_null<PeerData*> peer) {
	return peer->isSelf()
		? tr::lng_saved_messages(tr::now)
		: peer->name();
}

// Builds a one-paragraph preview of the text with the match in bold,
// starting a bit before the match so that it is visible.
[[nodiscard]] TextWithEntities PrepareSnippet(
		const QString &full,
		const QString &query,
		QString *matched) {
	auto text = full;
	text.replace(QChar('\n'), QChar(' '));
	text.replace(QChar('\r'), QChar(' '));

	const auto index = query.isEmpty()
		? -1
		: int(text.indexOf(query, 0, Qt::CaseInsensitive));
	auto from = 0;
	if (index > kSnippetLead) {
		from = index - kSnippetLead;
		if (text[from].isLowSurrogate() && from > 0) {
			--from;
		}
	}
	auto result = TextWithEntities();
	const auto ellipsis = QString::fromUtf8("\xE2\x80\xA6");
	const auto prefix = (from > 0) ? int(ellipsis.size()) : 0;
	if (from > 0) {
		result.text = ellipsis + text.mid(from, kSnippetLimit);
	} else {
		result.text = text.mid(0, kSnippetLimit);
	}
	if (index >= 0) {
		const auto offset = index - from + prefix;
		const auto length = std::min(
			int(query.size()),
			int(result.text.size()) - offset);
		if (length > 0) {
			result.entities.push_back(
				EntityInText(EntityType::Bold, offset, length));
		}
		if (matched) {
			*matched = full.mid(index, query.size());
			if (matched->contains(QChar('\n'))
				|| matched->contains(QChar('\r'))) {
				*matched = query;
			}
		}
	}
	return result;
}

class List final : public Ui::RpWidget {
public:
	List(QWidget *parent, not_null<Main::Session*> session);

	void clear();
	void append(std::vector<std::unique_ptr<Entry>> &&entries);
	void setStatus(const QString &status);

	[[nodiscard]] int count() const;
	[[nodiscard]] rpl::producer<not_null<const Entry*>> chosen() const;
	[[nodiscard]] rpl::producer<> needMore() const;

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) override;

private:
	[[nodiscard]] int rowHeight() const;
	[[nodiscard]] int rowAt(QPoint position) const;
	void paintRow(QPainter &p, Entry &entry, int top, bool selected);
	void setSelected(int index);
	void checkNeedMore();

	const not_null<Main::Session*> _session;
	std::vector<std::unique_ptr<Entry>> _entries;
	QString _status;
	int _selected = -1;
	int _pressed = -1;
	int _visibleBottom = 0;
	rpl::event_stream<not_null<const Entry*>> _chosen;
	rpl::event_stream<> _needMore;

};

List::List(QWidget *parent, not_null<Main::Session*> session)
: RpWidget(parent)
, _session(session) {
	setMouseTracking(true);

	_session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
}

void List::clear() {
	_entries.clear();
	_selected = _pressed = -1;
	setCursor(style::cur_default);
	resizeToWidth(width());
	update();
}

void List::append(std::vector<std::unique_ptr<Entry>> &&entries) {
	for (auto &entry : entries) {
		_entries.push_back(std::move(entry));
	}
	resizeToWidth(width());
	update();
	checkNeedMore();
}

void List::setStatus(const QString &status) {
	_status = status;
	if (_entries.empty()) {
		update();
	}
}

int List::count() const {
	return int(_entries.size());
}

rpl::producer<not_null<const Entry*>> List::chosen() const {
	return _chosen.events();
}

rpl::producer<> List::needMore() const {
	return _needMore.events();
}

int List::rowHeight() const {
	return style::ConvertScale(10) * 2
		+ st::semiboldFont->height
		+ st::normalFont->height
		+ style::ConvertScale(2)
		+ kTextLines * st::defaultTextStyle.font->height;
}

int List::rowAt(QPoint position) const {
	if (position.y() < 0 || position.x() < 0 || position.x() >= width()) {
		return -1;
	}
	const auto index = position.y() / rowHeight();
	return (index < int(_entries.size())) ? index : -1;
}

int List::resizeGetHeight(int newWidth) {
	return _entries.empty()
		? (rowHeight() * 2)
		: (int(_entries.size()) * rowHeight());
}

void List::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto clip = e->rect();
	const auto height = rowHeight();

	if (_entries.empty()) {
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(QRect(0, 0, width(), height * 2), _status, style::al_center);
		return;
	}
	const auto from = std::max(clip.y() / height, 0);
	const auto till = std::min(
		int(_entries.size()),
		(clip.y() + clip.height() + height - 1) / height);
	for (auto i = from; i < till; ++i) {
		paintRow(p, *_entries[i], i * height, (i == _selected));
	}
}

void List::paintRow(QPainter &p, Entry &entry, int top, bool selected) {
	const auto padding = style::ConvertScale(10);
	const auto photo = style::ConvertScale(42);
	const auto left = st::boxRowPadding.left();
	const auto right = st::boxRowPadding.right();
	const auto textLeft = left + photo + style::ConvertScale(12);
	const auto textWidth = std::max(width() - textLeft - right, 1);
	const auto outer = width();

	if (selected) {
		p.fillRect(0, top, outer, rowHeight(), st::windowBgOver);
	}
	if (entry.chat) {
		entry.chat->paintUserpicLeft(
			p,
			entry.userpic,
			left,
			top + padding,
			outer,
			photo);
	}

	auto y = top + padding;

	p.setFont(st::normalFont);
	p.setPen(st::windowSubTextFg);
	const auto dateWidth = st::normalFont->width(entry.dateText);
	Ui::DrawTextRight(p, right, y, outer, entry.dateText, dateWidth);

	p.setFont(st::semiboldFont);
	p.setPen(st::windowBoldFg);
	const auto nameWidth = std::max(
		textWidth - dateWidth - st::normalFont->spacew * 2,
		0);
	Ui::DrawTextLeft(
		p,
		textLeft,
		y,
		outer,
		st::semiboldFont->elided(entry.chatName, nameWidth));
	y += st::semiboldFont->height;

	p.setFont(st::normalFont);
	p.setPen(entry.row.deleted
		? st::attentionButtonFg
		: st::windowActiveTextFg);
	const auto tag = entry.row.deleted
		? tr::fg_saved_search_tag_deleted(tr::now)
		: tr::fg_saved_search_tag_edited(tr::now);
	const auto tagWidth = st::normalFont->width(tag);
	Ui::DrawTextLeft(p, textLeft, y, outer, tag, tagWidth);
	if (!entry.senderName.isEmpty()) {
		const auto senderLeft = textLeft + tagWidth + st::normalFont->spacew;
		const auto available = textLeft + textWidth - senderLeft;
		if (available > 0) {
			p.setPen(st::windowSubTextFg);
			Ui::DrawTextLeft(
				p,
				senderLeft,
				y,
				outer,
				st::normalFont->elided(
					QString::fromUtf8("\xC2\xB7 ") + entry.senderName,
					available));
		}
	}
	y += st::normalFont->height + style::ConvertScale(2);

	p.setPen(st::windowFg);
	entry.text.drawLeftElided(p, textLeft, y, textWidth, outer, kTextLines);
}

void List::setSelected(int index) {
	if (_selected == index) {
		return;
	}
	const auto height = rowHeight();
	if (_selected >= 0) {
		update(0, _selected * height, width(), height);
	}
	_selected = index;
	if (_selected >= 0) {
		update(0, _selected * height, width(), height);
	}
	setCursor((_selected >= 0) ? style::cur_pointer : style::cur_default);
}

void List::mouseMoveEvent(QMouseEvent *e) {
	setSelected(rowAt(e->pos()));
}

void List::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	_pressed = rowAt(e->pos());
}

void List::mouseReleaseEvent(QMouseEvent *e) {
	const auto pressed = std::exchange(_pressed, -1);
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto index = rowAt(e->pos());
	if (index >= 0 && index == pressed) {
		_chosen.fire(_entries[index].get());
	}
}

void List::leaveEventHook(QEvent *e) {
	setSelected(-1);
}

void List::visibleTopBottomUpdated(int visibleTop, int visibleBottom) {
	_visibleBottom = visibleBottom;
	checkNeedMore();
}

void List::checkNeedMore() {
	if (_entries.empty()) {
		return;
	}
	if (_visibleBottom + rowHeight() * kPreloadRows >= height()) {
		_needMore.fire({});
	}
}

class SavedSearchBox final : public Ui::BoxContent {
public:
	SavedSearchBox(
		QWidget*,
		not_null<Window::SessionController*> controller,
		PeerData *chat);

protected:
	void prepare() override;
	void setInnerFocus() override;

private:
	void restart();
	void loadMore();
	void applyPage(int requestId, AyuDatabase::SavedSearchPage &&page);
	void choose(not_null<const Entry*> entry);
	void exportAll();
	void exportTo(
		const QString &path,
		std::vector<AyuDatabase::SavedSearchRow> &&rows);
	[[nodiscard]] std::unique_ptr<Entry> prepareEntry(
		AyuDatabase::SavedSearchRow &&row) const;
	[[nodiscard]] AyuDatabase::SavedSearchRequest firstRequest() const;

	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;
	PeerData * const _chat = nullptr;
	const ID _userId = 0;

	QPointer<Ui::MultiSelect> _select;
	QPointer<List> _list;

	QString _query;
	Kind _kind = Kind::All;
	Period _period = Period::Any;
	bool _onlyChat = false;

	AyuDatabase::SavedSearchRequest _next;
	bool _loading = false;
	bool _finished = true;
	int _requestId = 0;
	base::Timer _searchTimer;

};

SavedSearchBox::SavedSearchBox(
	QWidget*,
	not_null<Window::SessionController*> controller,
	PeerData *chat)
: _controller(controller)
, _session(&controller->session())
, _chat(chat)
, _userId(ID(controller->session().userId().bare & PeerId::kChatTypeMask))
, _searchTimer([=] { restart(); }) {
}

void SavedSearchBox::prepare() {
	const auto boxWidth = st::boxWideWidth + style::ConvertScale(96);

	setTitle(tr::fg_saved_search());
	addButton(tr::lng_close(), [=] { closeBox(); });
	addLeftButton(
		rpl::single(Plugins::Flua::Translated("Save to file", "Выгрузить")),
		[=] { exportAll(); });

	const auto top = Ui::CreateChild<Ui::VerticalLayout>(this);
	_select = top->add(object_ptr<Ui::MultiSelect>(
		top,
		st::defaultMultiSelect,
		tr::fg_saved_search_placeholder()));

	const auto kinds = top->add(
		object_ptr<Ui::SettingsSlider>(top, st::settingsSlider),
		st::boxRowPadding);
	kinds->setSections({
		tr::fg_saved_search_all(tr::now),
		tr::fg_saved_search_deleted(tr::now),
		tr::fg_saved_search_edited(tr::now),
	});
	kinds->setActiveSectionFast(0);
	kinds->sectionActivated(
	) | rpl::on_next([=](int section) {
		const auto kind = (section == 1)
			? Kind::Deleted
			: (section == 2)
			? Kind::Edited
			: Kind::All;
		if (_kind != kind) {
			_kind = kind;
			restart();
		}
	}, kinds->lifetime());

	const auto periods = top->add(
		object_ptr<Ui::SettingsSlider>(top, st::settingsSlider),
		st::boxRowPadding);
	periods->setSections({
		tr::fg_saved_search_any_time(tr::now),
		tr::fg_saved_search_today(tr::now),
		tr::fg_saved_search_week(tr::now),
		tr::fg_saved_search_month(tr::now),
	});
	periods->setActiveSectionFast(0);
	periods->sectionActivated(
	) | rpl::on_next([=](int section) {
		const auto period = (section == 1)
			? Period::Today
			: (section == 2)
			? Period::Week
			: (section == 3)
			? Period::Month
			: Period::Any;
		if (_period != period) {
			_period = period;
			restart();
		}
	}, periods->lifetime());

	if (_chat) {
		const auto skip = style::ConvertScale(8);
		const auto only = top->add(
			object_ptr<Ui::Checkbox>(
				top,
				tr::fg_saved_search_only_chat(
					tr::now,
					lt_chat,
					PeerName(_chat)),
				_onlyChat,
				st::defaultBoxCheckbox),
			st::boxRowPadding + QMargins(0, skip, 0, skip));
		only->checkedChanges(
		) | rpl::on_next([=](bool checked) {
			if (_onlyChat != checked) {
				_onlyChat = checked;
				restart();
			}
		}, only->lifetime());
	}
	top->resizeToWidth(boxWidth);

	_list = setInnerWidget(
		object_ptr<List>(this, _session),
		st::boxScroll,
		top->height());
	_list->resizeToWidth(boxWidth);

	top->heightValue(
	) | rpl::on_next([=](int height) {
		setInnerTopSkip(height);
	}, _list->lifetime());

	_list->chosen(
	) | rpl::on_next([=](not_null<const Entry*> entry) {
		choose(entry);
	}, _list->lifetime());

	_list->needMore(
	) | rpl::on_next([=] {
		loadMore();
	}, _list->lifetime());

	_select->setQueryChangedCallback([=](const QString &query) {
		_searchTimer.callOnce(kSearchDelay);
	});
	_select->setSubmittedCallback([=](Qt::KeyboardModifiers) {
		_searchTimer.cancel();
		restart();
	});
	_select->setCancelledCallback([=] {
		if (_select->getQuery().isEmpty()) {
			closeBox();
		} else {
			_select->clearQuery();
		}
	});

	setDimensions(boxWidth, st::boxMaxListHeight);

	restart();
}

void SavedSearchBox::setInnerFocus() {
	if (_select) {
		_select->setInnerFocus();
	}
}

AyuDatabase::SavedSearchRequest SavedSearchBox::firstRequest() const {
	auto result = AyuDatabase::SavedSearchRequest();
	result.filter.query = _query.toStdString();
	result.filter.dialogId = (_onlyChat && _chat)
		? getDialogIdFromPeer(_chat)
		: 0;

	constexpr auto kDay = 86400;
	const auto now = int(base::unixtime::now());
	switch (_period) {
	case Period::Any:
		break;
	case Period::Today:
		result.filter.minDate = int(QDateTime(
			QDate::currentDate(),
			QTime(0, 0)).toSecsSinceEpoch());
		break;
	case Period::Week:
		result.filter.minDate = now - 7 * kDay;
		break;
	case Period::Month:
		result.filter.minDate = now - 30 * kDay;
		break;
	}

	result.includeDeleted = (_kind != Kind::Edited);
	result.includeEdited = (_kind != Kind::Deleted);
	return result;
}

void SavedSearchBox::restart() {
	_searchTimer.cancel();
	_query = _select ? _select->getQuery().trimmed() : QString();
	++_requestId;
	_next = firstRequest();
	_loading = false;
	_finished = false;
	if (_list) {
		_list->clear();
		_list->setStatus(tr::fg_saved_search_loading(tr::now));
	}
	loadMore();
}

void SavedSearchBox::loadMore() {
	if (_loading || _finished) {
		return;
	}
	_loading = true;

	const auto requestId = _requestId;
	const auto request = _next;
	const auto userId = _userId;
	const auto weak = base::make_weak(this);
	crl::async([=] {
		auto page = AyuDatabase::searchSavedMessages(
			userId,
			request,
			kPerPage);
		crl::on_main([=, page = std::move(page)]() mutable {
			if (!weak) {
				return;
			}
			applyPage(requestId, std::move(page));
		});
	});
}

void SavedSearchBox::applyPage(
		int requestId,
		AyuDatabase::SavedSearchPage &&page) {
	if (requestId != _requestId || !_list) {
		return;
	}
	_loading = false;
	_next = std::move(page.next);
	_finished = page.finished;

	auto entries = std::vector<std::unique_ptr<Entry>>();
	entries.reserve(page.rows.size());
	for (auto &row : page.rows) {
		entries.push_back(prepareEntry(std::move(row)));
	}
	if (_finished) {
		_list->setStatus(tr::fg_saved_search_empty(tr::now));
	}
	_list->append(std::move(entries));
}

std::unique_ptr<Entry> SavedSearchBox::prepareEntry(
		AyuDatabase::SavedSearchRow &&row) const {
	auto result = std::make_unique<Entry>();
	result->row = std::move(row);

	const auto &data = result->row;
	result->chat = ResolveDialog(_session, data.dialogId);
	result->chatName = result->chat
		? PeerName(result->chat)
		: tr::fg_saved_search_unknown_chat(tr::now);
	if (const auto sender = ResolveSender(_session, data.fromId)) {
		result->senderName = PeerName(sender);
	}
	const auto when = data.eventDate ? data.eventDate : data.date;
	result->dateText = QLocale().toString(
		base::unixtime::parse(when),
		QLocale::ShortFormat);
	result->text.setMarkedText(
		st::defaultTextStyle,
		PrepareSnippet(
			QString::fromStdString(data.text),
			_query,
			&result->matched),
		kSnippetOptions);
	return result;
}

void SavedSearchBox::exportAll() {
	// What the box finds now: the same search, chat, kind and period.
	const auto request = firstRequest();
	const auto userId = _userId;
	const auto weak = base::make_weak(this);
	const auto name = u"saved_history_%1.txt"_q.arg(
		QDateTime::currentDateTime().toString(u"yyyy-MM-dd_HH-mm"_q));
	FileDialog::GetWritePath(
		this,
		Plugins::Flua::Translated("Save to file", "Выгрузить"),
		u"Text (*.txt);;JSON (*.json)"_q,
		name,
		[=](QString &&path) {
			if (path.isEmpty()) {
				return;
			}
			crl::async([=] {
				constexpr auto kPage = 500;
				constexpr auto kMaxRows = 200000;
				auto rows = std::vector<AyuDatabase::SavedSearchRow>();
				auto next = request;
				while (int(rows.size()) < kMaxRows) {
					auto page = AyuDatabase::searchSavedMessages(
						userId,
						next,
						kPage);
					for (auto &row : page.rows) {
						rows.push_back(std::move(row));
					}
					if (page.finished || page.rows.empty()) {
						break;
					}
					next = std::move(page.next);
				}
				crl::on_main([=, rows = std::move(rows)]() mutable {
					if (const auto strong = weak.get()) {
						strong->exportTo(path, std::move(rows));
					}
				});
			});
		});
}

void SavedSearchBox::exportTo(
		const QString &path,
		std::vector<AyuDatabase::SavedSearchRow> &&rows) {
	const auto json = path.endsWith(u".json"_q, Qt::CaseInsensitive);
	const auto unknown = tr::fg_saved_search_unknown_chat(tr::now);
	const auto dateTime = [](int date) {
		return base::unixtime::parse(date).toString(
			u"yyyy-MM-dd HH:mm:ss"_q);
	};
	auto lines = QStringList();
	auto list = QJsonArray();
	for (const auto &row : rows) {
		const auto chat = ResolveDialog(_session, row.dialogId);
		const auto sender = ResolveSender(_session, row.fromId);
		const auto chatName = chat ? PeerName(chat) : unknown;
		const auto senderName = sender ? PeerName(sender) : QString();
		const auto text = QString::fromStdString(row.text);
		if (json) {
			auto object = QJsonObject();
			object.insert(u"kind"_q, row.deleted ? u"deleted"_q : u"edited"_q);
			object.insert(u"chat"_q, chatName);
			object.insert(u"chat_id"_q, QString::number(row.dialogId));
			object.insert(u"from"_q, senderName);
			object.insert(u"from_id"_q, QString::number(row.fromId));
			object.insert(u"message_id"_q, row.messageId);
			object.insert(u"date"_q, dateTime(row.date));
			object.insert(
				row.deleted ? u"deleted_at"_q : u"edited_at"_q,
				dateTime(row.eventDate ? row.eventDate : row.date));
			object.insert(u"text"_q, text);
			list.push_back(object);
		} else {
			const auto kind = row.deleted
				? Plugins::Flua::Translated("deleted", "удалено")
				: Plugins::Flua::Translated("before edit", "до правки");
			lines.push_back(u"[%1] %2%3 (%4)\n%5\n"_q
				.arg(dateTime(row.date))
				.arg(chatName)
				.arg(senderName.isEmpty() ? QString() : (u" / "_q + senderName))
				.arg(kind)
				.arg(text));
		}
	}
	auto file = QFile(path);
	const auto bytes = json
		? QJsonDocument(list).toJson(QJsonDocument::Indented)
		: lines.join(u'\n').toUtf8();
	if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
		showToast(Plugins::Flua::Translated(
			"Could not write the file.",
			"Не удалось записать файл."));
		return;
	}
	showToast(Plugins::Flua::Translated(
		"Saved: %1",
		"Выгружено: %1").arg(rows.size()));
}

void SavedSearchBox::choose(not_null<const Entry*> entry) {
	const auto peer = entry->chat;
	if (!peer) {
		showToast(tr::fg_saved_search_chat_unavailable(tr::now));
		return;
	}
	const auto controller = _controller;
	const auto msgId = MsgId(entry->row.messageId);
	const auto topicId = entry->row.topicId;
	const auto deleted = entry->row.deleted;
	const auto matched = entry->matched;
	const auto item = controller->session().data().message(peer->id, msgId);

	// This closes the box as well, so no members are used below.
	controller->window().hideSettingsAndLayer();

	if (item) {
		// The message is still in the loaded history, AyuGram keeps
		// deleted messages there until restart.
		controller->showMessage(item);
		return;
	}
	if (deleted) {
		auto memento = std::make_shared<MessageHistory::SectionMemento>(
			peer,
			nullptr,
			topicId);
		if (!matched.isEmpty()) {
			memento->setSearchQuery(QString(matched));
		}
		controller->showSection(std::move(memento));
		return;
	}
	if (topicId) {
		if (const auto forum = peer->forum()) {
			if (const auto topic = forum->topicFor(MsgId(topicId))) {
				controller->showTopic(topic, msgId);
				return;
			}
		}
	}
	controller->showPeerHistory(
		peer,
		Window::SectionShow::Way::ClearStack,
		msgId);
}

} // namespace

void ShowSavedSearch(
		not_null<Window::SessionController*> controller,
		PeerData *chat) {
	controller->show(Box<SavedSearchBox>(controller, chat));
}

} // namespace Fuckgram

void FuckgramShowSavedSearch(
		not_null<Window::SessionController*> controller) {
	Fuckgram::ShowSavedSearch(
		controller,
		controller->activeChatCurrent().peer());
}
