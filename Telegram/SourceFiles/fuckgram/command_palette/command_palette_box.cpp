/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/command_palette/command_palette_box.h"

#include "fuckgram/command_palette/command_palette.h"
#include "core/application.h"
#include "data/data_folder.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "plugins/plugins_hooks.h"
#include "ui/layers/box_content.h"
#include "ui/text/text_entity.h"
#include "ui/userpic_view.h"
#include "ui/widgets/multi_select.h"
#include "ui/painter.h"
#include "ui/qt_object_factory.h"
#include "ui/rp_widget.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtGui/QCursor>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEvent>

namespace Fuckgram::CommandPalette {
namespace {

using Controller = not_null<Window::SessionController*>;

constexpr auto kChatsLimit = 8;
constexpr auto kVisibleRows = 9;
constexpr auto kStrongScore = 500; // listed before the chats

// Everything the list shows, commands and chats alike.
struct Item {
	QString title;
	QString subtitle;
	QString state; // "on" / "off" for switches
	const style::icon *icon = nullptr;
	PeerData *peer = nullptr; // painted as a userpic instead of the icon
	QString titleLower;
	QStringList titleWords;
	QStringList keywords; // lower case
	Fn<void(Controller)> action;
};

[[nodiscard]] int RowHeight() {
	return style::ConvertScale(48);
}

[[nodiscard]] QString Normalize(const QString &text) {
	auto result = text.toLower();
	result.replace(QChar(0x0451), QChar(0x0435)); // "ё" -> "е"
	return result;
}

void Prepare(Item &item) {
	item.titleLower = Normalize(item.title);
	item.titleWords = item.titleLower.split(' ', Qt::SkipEmptyParts);
	for (auto &keyword : item.keywords) {
		keyword = Normalize(keyword);
	}
}

// Letters of the query in the same order: "gm" finds "ghost mode".
[[nodiscard]] int FuzzyScore(const QString &text, const QString &query) {
	auto position = 0;
	auto previous = -1;
	auto gaps = 0;
	for (const auto &ch : query) {
		if (ch.isSpace()) {
			continue;
		}
		const auto found = int(text.indexOf(ch, position));
		if (found < 0) {
			return 0;
		} else if (previous >= 0 && found != previous + 1) {
			++gaps;
		}
		previous = found;
		position = found + 1;
	}
	return std::max(400 - gaps * 40 - int(text.size()), 1);
}

// 0 means the item does not match the query.
[[nodiscard]] int Score(
		const Item &item,
		const QString &query,
		const QStringList &words) {
	if (query.isEmpty()) {
		return 1;
	} else if (item.titleLower.startsWith(query)) {
		return 1000;
	}
	for (const auto &word : item.titleWords) {
		if (word.startsWith(query)) {
			return 900;
		}
	}
	if (item.titleLower.contains(query)) {
		return 800;
	}
	for (const auto &keyword : item.keywords) {
		if (keyword.startsWith(query)) {
			return 700;
		}
	}
	for (const auto &keyword : item.keywords) {
		if (keyword.contains(query)) {
			return 600;
		}
	}
	if (words.size() > 1) {
		// Every word of the query somewhere in the title or keywords.
		const auto found = [&](const QString &word) {
			if (item.titleLower.contains(word)) {
				return true;
			}
			for (const auto &keyword : item.keywords) {
				if (keyword.contains(word)) {
					return true;
				}
			}
			return false;
		};
		if (ranges::all_of(words, found)) {
			return kStrongScore;
		}
	}
	if (query.size() < 2) {
		return 0;
	} else if (const auto fuzzy = FuzzyScore(item.titleLower, query)) {
		return fuzzy;
	}
	for (const auto &keyword : item.keywords) {
		if (const auto fuzzy = FuzzyScore(keyword, query)) {
			return std::max(fuzzy / 2, 1);
		}
	}
	return 0;
}

class List final : public Ui::RpWidget {
public:
	List(QWidget *parent, not_null<Main::Session*> session);

	void setItems(std::vector<Item> items);
	void selectSkip(int delta);
	void activateSelected();

	[[nodiscard]] const Item *item(int index) const;
	[[nodiscard]] rpl::producer<int> activations() const;
	// Top and bottom of the selected row, to keep it visible.
	[[nodiscard]] rpl::producer<std::pair<int, int>> scrollRequests() const;

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	void paintRow(Painter &p, int index, int top);
	void setSelected(int index, bool scroll);
	void updateRow(int index);
	[[nodiscard]] int rowAt(QPoint position) const;

	std::vector<Item> _items;
	int _selected = -1;
	int _pressed = -1;
	QPoint _lastGlobalPosition;
	base::flat_map<not_null<PeerData*>, Ui::PeerUserpicView> _userpics;
	rpl::event_stream<int> _activations;
	rpl::event_stream<std::pair<int, int>> _scrollRequests;

};

List::List(QWidget *parent, not_null<Main::Session*> session)
: RpWidget(parent) {
	setMouseTracking(true);
	session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
}

void List::setItems(std::vector<Item> items) {
	_items = std::move(items);
	_selected = _items.empty() ? -1 : 0;
	_pressed = -1;
	resizeToWidth(width());
	update();
}

void List::selectSkip(int delta) {
	if (_items.empty()) {
		return;
	}
	const auto count = int(_items.size());
	auto index = (_selected < 0) ? 0 : (_selected + delta);
	if (delta == 1 || delta == -1) {
		// Single steps wrap around, page jumps stop at the ends.
		index = (index + count) % count;
	} else {
		index = std::clamp(index, 0, count - 1);
	}
	setSelected(index, true);
}

void List::activateSelected() {
	if (_selected >= 0 && _selected < int(_items.size())) {
		_activations.fire_copy(_selected);
	}
}

const Item *List::item(int index) const {
	return (index >= 0 && index < int(_items.size()))
		? &_items[index]
		: nullptr;
}

rpl::producer<int> List::activations() const {
	return _activations.events();
}

rpl::producer<std::pair<int, int>> List::scrollRequests() const {
	return _scrollRequests.events();
}

int List::resizeGetHeight(int newWidth) {
	return _items.empty()
		? (RowHeight() * 2)
		: (RowHeight() * int(_items.size()));
}

void List::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	const auto clip = e->rect();
	p.fillRect(clip, st::boxBg);
	if (_items.empty()) {
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(0, 0, width(), RowHeight() * 2),
			tr::fg_command_palette_empty(tr::now),
			style::al_center);
		return;
	}
	const auto height = RowHeight();
	const auto from = std::max(clip.y() / height, 0);
	const auto till = std::min(
		int(_items.size()),
		(clip.y() + clip.height() + height - 1) / height);
	for (auto i = from; i < till; ++i) {
		paintRow(p, i, i * height);
	}
}

void List::paintRow(Painter &p, int index, int top) {
	const auto &item = _items[index];
	const auto height = RowHeight();
	if (index == _selected) {
		p.fillRect(0, top, width(), height, st::windowBgOver);
	}
	const auto skip = style::ConvertScale(16);
	const auto iconSize = style::ConvertScale(30);
	if (item.peer) {
		auto &view = _userpics[not_null<PeerData*>(item.peer)];
		item.peer->paintUserpic(
			p,
			view,
			skip,
			top + (height - iconSize) / 2,
			iconSize);
	} else if (item.icon) {
		item.icon->paint(
			p,
			skip + (iconSize - item.icon->width()) / 2,
			top + (height - item.icon->height()) / 2,
			width());
	}
	const auto &font = st::normalFont;
	const auto left = skip * 2 + iconSize;
	auto right = skip;
	if (!item.state.isEmpty()) {
		const auto stateWidth = font->width(item.state);
		p.setFont(font);
		p.setPen(st::windowSubTextFg);
		p.drawTextLeft(
			width() - right - stateWidth,
			top + (height - font->height) / 2,
			width(),
			item.state,
			stateWidth);
		right += stateWidth + skip;
	}
	const auto available = std::max(width() - left - right, 0);
	p.setFont(font);
	p.setPen(st::windowFg);
	const auto title = font->elided(item.title, available);
	if (item.subtitle.isEmpty()) {
		p.drawTextLeft(
			left,
			top + (height - font->height) / 2,
			width(),
			title);
		return;
	}
	const auto gap = style::ConvertScale(2);
	const auto titleTop = top + (height - font->height * 2 - gap) / 2;
	p.drawTextLeft(left, titleTop, width(), title);
	p.setPen(st::windowSubTextFg);
	p.drawTextLeft(
		left,
		titleTop + font->height + gap,
		width(),
		font->elided(item.subtitle, available));
}

void List::setSelected(int index, bool scroll) {
	if (_selected != index) {
		updateRow(_selected);
		_selected = index;
		updateRow(_selected);
	}
	if (scroll && _selected >= 0) {
		const auto top = _selected * RowHeight();
		_scrollRequests.fire({ top, top + RowHeight() });
	}
}

void List::updateRow(int index) {
	if (index >= 0 && index < int(_items.size())) {
		update(0, index * RowHeight(), width(), RowHeight());
	}
}

int List::rowAt(QPoint position) const {
	if (position.y() < 0) {
		return -1;
	}
	const auto index = position.y() / RowHeight();
	return (index < int(_items.size())) ? index : -1;
}

void List::mouseMoveEvent(QMouseEvent *e) {
	// Rows move under a still cursor while scrolling with the keyboard,
	// only a real mouse move changes the selection.
	const auto global = QCursor::pos();
	if (global == _lastGlobalPosition) {
		return;
	}
	_lastGlobalPosition = global;
	const auto index = rowAt(e->pos());
	if (index >= 0) {
		setSelected(index, false);
	}
}

void List::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton) {
		_pressed = rowAt(e->pos());
	}
}

void List::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto pressed = std::exchange(_pressed, -1);
	if (pressed >= 0 && pressed == rowAt(e->pos())) {
		setSelected(pressed, false);
		_activations.fire_copy(pressed);
	}
}

void List::leaveEventHook(QEvent *e) {
	_lastGlobalPosition = QPoint();
}

class PaletteBox final : public Ui::BoxContent {
public:
	PaletteBox(QWidget*, Controller controller);

	void setInnerFocus() override;

protected:
	void prepare() override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	void collect();
	void refilter(const QString &query);
	void activate(int index);
	[[nodiscard]] std::vector<Item> chats(const QString &query) const;

	const Controller _controller;
	std::vector<Item> _commands;
	QPointer<Ui::MultiSelect> _select;
	QPointer<List> _list;
	bool _activated = false;

};

PaletteBox::PaletteBox(QWidget*, Controller controller)
: _controller(controller) {
}

void PaletteBox::prepare() {
	const auto width = st::boxWideWidth;

	const auto select = Ui::CreateChild<Ui::MultiSelect>(
		this,
		st::defaultMultiSelect,
		tr::fg_command_palette_placeholder());
	_select = select;
	select->resizeToWidth(width);
	select->moveToLeft(0, 0);

	const auto list = setInnerWidget(
		object_ptr<List>(this, &_controller->session()),
		st::boxScroll,
		select->height());
	_list = list;
	list->resizeToWidth(width);

	setDimensions(width, select->height() + RowHeight() * kVisibleRows);

	select->heightValue(
	) | rpl::on_next([=](int height) {
		setInnerTopSkip(height);
	}, lifetime());

	select->setQueryChangedCallback([=](const QString &query) {
		refilter(query);
	});
	select->setSubmittedCallback([=](Qt::KeyboardModifiers) {
		if (_list) {
			_list->activateSelected();
		}
	});

	list->activations(
	) | rpl::on_next([=](int index) {
		activate(index);
	}, list->lifetime());

	list->scrollRequests(
	) | rpl::on_next([=](std::pair<int, int> request) {
		scrollToY(request.first, request.second);
	}, list->lifetime());

	collect();
	refilter(QString());
}

void PaletteBox::setInnerFocus() {
	if (_select) {
		_select->setInnerFocus();
	}
}

void PaletteBox::keyPressEvent(QKeyEvent *e) {
	const auto key = e->key();
	const auto page = std::max(kVisibleRows - 1, 1);
	if (key == Qt::Key_Escape) {
		closeBox();
	} else if (!_list) {
		BoxContent::keyPressEvent(e);
	} else if (key == Qt::Key_Down) {
		_list->selectSkip(1);
	} else if (key == Qt::Key_Up) {
		_list->selectSkip(-1);
	} else if (key == Qt::Key_PageDown) {
		_list->selectSkip(page);
	} else if (key == Qt::Key_PageUp) {
		_list->selectSkip(-page);
	} else {
		BoxContent::keyPressEvent(e);
	}
}

void PaletteBox::collect() {
	_commands.clear();
	const auto controller = _controller;
	for (const auto &command : Commands()) {
		if (!command.title || !command.callback) {
			continue;
		} else if (command.available && !command.available(controller)) {
			continue;
		}
		auto item = Item();
		item.title = command.title();
		item.icon = command.icon ? command.icon : &st::menuIconSettings;
		item.keywords = command.keywords;
		item.action = command.callback;
		if (command.toggled) {
			item.state = command.toggled(controller)
				? tr::fg_command_palette_on(tr::now)
				: tr::fg_command_palette_off(tr::now);
		}
		if (!item.title.isEmpty()) {
			Prepare(item);
			_commands.push_back(std::move(item));
		}
	}

	// The other accounts, to switch to them.
	const auto current = &controller->session();
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()
			|| (&account->session() == current)) {
			continue;
		}
		const auto user = account->session().user();
		auto item = Item();
		item.title = tr::fg_command_palette_switch_account(
			tr::now,
			lt_name,
			user->name());
		item.subtitle = tr::fg_command_palette_account(tr::now);
		item.peer = user.get();
		item.keywords = QStringList{
			u"account"_q,
			u"switch"_q,
			u"аккаунт"_q,
			u"переключить"_q,
			user->name(),
			user->username(),
		};
		const auto raw = account.get();
		item.action = [=](Controller) {
			// The account may be gone by now, look for it again.
			for (const auto &[index, existing] : Core::App().domain().accounts()) {
				if (existing.get() == raw) {
					Core::App().domain().maybeActivate(raw);
					return;
				}
			}
		};
		Prepare(item);
		_commands.push_back(std::move(item));
	}

	// PLUGIN-HOOK: command_palette
	for (auto &command : Plugins::PaletteCommands()) {
		auto item = Item();
		item.title = command.text;
		item.subtitle = tr::fg_command_palette_plugin(
			tr::now,
			lt_name,
			command.plugin);
		item.icon = command.icon ? command.icon : &st::menuIconBotCommands;
		item.keywords = command.keywords;
		item.keywords.push_back(command.plugin);
		item.keywords.push_back(u"plugin"_q);
		item.keywords.push_back(u"плагин"_q);
		item.action = [handler = std::move(command.handler)](Controller) {
			handler();
		};
		Prepare(item);
		_commands.push_back(std::move(item));
	}
}

void PaletteBox::refilter(const QString &query) {
	if (!_list) {
		return;
	}
	const auto normalized = Normalize(query.trimmed());
	const auto words = normalized.split(' ', Qt::SkipEmptyParts);

	auto scored = std::vector<std::pair<int, const Item*>>();
	for (const auto &item : _commands) {
		if (const auto score = Score(item, normalized, words)) {
			scored.emplace_back(score, &item);
		}
	}
	std::stable_sort(begin(scored), end(scored), [](
			const std::pair<int, const Item*> &a,
			const std::pair<int, const Item*> &b) {
		return a.first > b.first;
	});

	auto items = std::vector<Item>();
	auto weak = std::vector<Item>();
	for (const auto &[score, item] : scored) {
		if (score >= kStrongScore || normalized.isEmpty()) {
			items.push_back(*item);
		} else {
			weak.push_back(*item);
		}
	}
	if (!normalized.isEmpty()) {
		for (auto &chat : chats(query)) {
			items.push_back(std::move(chat));
		}
	}
	for (auto &item : weak) {
		items.push_back(std::move(item));
	}
	_list->setItems(std::move(items));
	scrollToY(0);
}

std::vector<Item> PaletteBox::chats(const QString &query) const {
	const auto words = TextUtilities::PrepareSearchWords(query);
	if (words.isEmpty()) {
		return {};
	}
	const auto data = &_controller->session().data();
	auto result = std::vector<Item>();
	auto seen = base::flat_set<not_null<History*>>();
	const auto add = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : list->indexed()->filtered(words)) {
			if (int(result.size()) >= kChatsLimit) {
				return;
			}
			const auto history = row->history();
			if (!history || !seen.emplace(history).second) {
				continue;
			}
			const auto peer = history->peer;
			const auto username = peer->username();
			auto item = Item();
			item.title = peer->isSelf()
				? tr::lng_saved_messages(tr::now)
				: peer->name();
			item.subtitle = username.isEmpty()
				? tr::fg_command_palette_chat(tr::now)
				: (u"@"_q + username);
			item.peer = peer.get();
			item.action = [=](Controller controller) {
				controller->showPeerHistory(
					history,
					Window::SectionShow::Way::ClearStack);
			};
			result.push_back(std::move(item));
		}
	};
	add(data->chatsList());
	if (const auto folder = data->folderLoaded(Data::Folder::kId)) {
		add(data->chatsList(folder));
	}
	return result;
}

void PaletteBox::activate(int index) {
	const auto item = _list ? _list->item(index) : nullptr;
	if (!item || !item->action || _activated) {
		return;
	}
	_activated = true;
	const auto action = item->action;
	const auto weak = base::make_weak(_controller.get());
	closeBox();

	// Run it after the palette is gone, the command may show its own box.
	crl::on_main([=] {
		if (const auto strong = weak.get()) {
			action(strong);
		}
	});
}

} // namespace

object_ptr<Ui::BoxContent> MakeBox(
		not_null<Window::SessionController*> controller) {
	return Box<PaletteBox>(controller);
}

} // namespace Fuckgram::CommandPalette
