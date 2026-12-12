/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/command_palette/command_palette_box.h"

#include "fuckgram/command_palette/command_palette.h"
#include "ayu/ayu_settings.h"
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
constexpr auto kStrongScore = 500; // listed before the chats

enum class Kind {
	Action,
	Plugin,
	Account,
	Chat,
	Header, // a group title in the compact look, not selectable
};

// Everything the list shows, commands and chats alike.
struct Item {
	QString title;
	QString subtitle;
	QString state; // "on" / "off" for switches
	const style::icon *icon = nullptr;
	PeerData *peer = nullptr; // painted as a userpic instead of the icon
	Kind kind = Kind::Action;
	QString titleLower;
	QStringList titleWords;
	QStringList keywords; // lower case
	Fn<void(Controller)> action;
};

// The look chosen in the fuckgram settings.
enum class Look {
	Standard,
	Compact,
	SearchBar,
	Terminal,
};

[[nodiscard]] Look CurrentLook() {
	switch (AyuSettings::getInstance().quickActionsStyle()) {
	case 1: return Look::Compact;
	case 2: return Look::SearchBar;
	case 3: return Look::Terminal;
	}
	return Look::Standard;
}

struct Metrics {
	int row = 0;
	int header = 0;
	int icon = 0;
	int skip = 0;
	int width = 0;
	int visibleRows = 0;
	bool twoLines = false;
	bool footer = false;
};

[[nodiscard]] Metrics MetricsFor(Look look) {
	const auto px = [](int value) { return style::ConvertScale(value); };
	switch (look) {
	case Look::Compact: return {
		.row = px(32),
		.header = px(26),
		.icon = px(22),
		.skip = px(12),
		.width = st::boxWidth,
		.visibleRows = 12,
		.footer = true,
	};
	case Look::SearchBar: return {
		.row = px(44),
		.icon = px(28),
		.skip = px(18),
		.width = st::boxWideWidth + px(120),
		.visibleRows = 8,
	};
	case Look::Terminal: return {
		.row = px(24),
		.skip = px(14),
		.width = st::boxWideWidth,
		.visibleRows = 14,
		.footer = true,
	};
	case Look::Standard: break;
	}
	return {
		.row = px(48),
		.icon = px(30),
		.skip = px(16),
		.width = st::boxWideWidth,
		.visibleRows = 9,
		.twoLines = true,
	};
}

// The terminal look keeps its colors in any theme.
[[nodiscard]] QColor TerminalBg() { return QColor(10, 15, 20); }
[[nodiscard]] QColor TerminalSelectedBg() { return QColor(22, 50, 74); }
[[nodiscard]] QColor TerminalFg() { return QColor(159, 224, 168); }
[[nodiscard]] QColor TerminalSelectedFg() { return QColor(255, 255, 255); }
[[nodiscard]] QColor TerminalDim() { return QColor(92, 111, 128); }

[[nodiscard]] QString TerminalKind(Kind kind) {
	switch (kind) {
	case Kind::Plugin: return u"plugin"_q;
	case Kind::Account: return u"account"_q;
	case Kind::Chat: return u"chat"_q;
	case Kind::Action:
	case Kind::Header: break;
	}
	return u"action"_q;
}

[[nodiscard]] QString GroupTitle(Kind kind) {
	switch (kind) {
	case Kind::Plugin: return tr::fg_command_palette_group_plugins(tr::now);
	case Kind::Account:
		return tr::fg_command_palette_group_accounts(tr::now);
	case Kind::Chat: return tr::fg_command_palette_group_chats(tr::now);
	case Kind::Action:
	case Kind::Header: break;
	}
	return tr::fg_command_palette_group_actions(tr::now);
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
	List(QWidget *parent, not_null<Main::Session*> session, Look look);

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
	void paintIcon(
		QPainter &p,
		const Item &item,
		int left,
		int top,
		int height,
		int size,
		bool selected);
	void paintHeader(QPainter &p, const Item &item, int top);
	void paintStandard(QPainter &p, const Item &item, int top, bool selected);
	void paintCompact(QPainter &p, const Item &item, int top, bool selected);
	void paintSearchBar(QPainter &p, const Item &item, int top, bool selected);
	void paintTerminal(QPainter &p, const Item &item, int top, bool selected);
	void setSelected(int index, bool scroll);
	void updateRow(int index);
	[[nodiscard]] int rowTop(int index) const;
	[[nodiscard]] int rowHeight(int index) const;
	[[nodiscard]] bool selectable(int index) const;
	[[nodiscard]] int rowAt(QPoint position) const;

	const Look _look;
	const Metrics _metrics;
	std::vector<Item> _items;
	std::vector<int> _tops; // one more than the items, the last is the end
	int _selected = -1;
	int _pressed = -1;
	QPoint _lastGlobalPosition;
	base::flat_map<not_null<PeerData*>, Ui::PeerUserpicView> _userpics;
	rpl::event_stream<int> _activations;
	rpl::event_stream<std::pair<int, int>> _scrollRequests;

};

List::List(QWidget *parent, not_null<Main::Session*> session, Look look)
: RpWidget(parent)
, _look(look)
, _metrics(MetricsFor(look)) {
	setMouseTracking(true);
	session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
}

void List::setItems(std::vector<Item> items) {
	_items = std::move(items);
	_tops.clear();
	_tops.reserve(_items.size() + 1);
	auto top = 0;
	for (const auto &item : _items) {
		_tops.push_back(top);
		top += (item.kind == Kind::Header) ? _metrics.header : _metrics.row;
	}
	_tops.push_back(top);

	_selected = -1;
	for (auto i = 0, count = int(_items.size()); i != count; ++i) {
		if (selectable(i)) {
			_selected = i;
			break;
		}
	}
	_pressed = -1;
	resizeToWidth(width());
	update();
}

bool List::selectable(int index) const {
	return (index >= 0)
		&& (index < int(_items.size()))
		&& (_items[index].kind != Kind::Header);
}

int List::rowTop(int index) const {
	return (index >= 0 && index < int(_tops.size())) ? _tops[index] : 0;
}

int List::rowHeight(int index) const {
	return (index >= 0 && index + 1 < int(_tops.size()))
		? (_tops[index + 1] - _tops[index])
		: 0;
}

void List::selectSkip(int delta) {
	if (_items.empty() || _selected < 0) {
		return;
	}
	const auto count = int(_items.size());
	auto index = _selected;
	if (delta == 1 || delta == -1) {
		// Single steps wrap around and jump over group titles.
		for (auto i = 0; i != count; ++i) {
			index = (index + delta + count) % count;
			if (selectable(index)) {
				break;
			}
		}
	} else {
		// Page jumps stop at the ends.
		index = std::clamp(index + delta, 0, count - 1);
		const auto step = (delta > 0) ? -1 : 1;
		while (!selectable(index) && index >= 0 && index < count) {
			index += step;
		}
		if (!selectable(index)) {
			return;
		}
	}
	setSelected(index, true);
}

void List::activateSelected() {
	if (selectable(_selected)) {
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
	const auto content = _items.empty() ? (_metrics.row * 2) : _tops.back();
	// The terminal keeps its dark background down to the hint line.
	return (_look == Look::Terminal)
		? std::max(content, _metrics.row * _metrics.visibleRows)
		: content;
}

void List::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto clip = e->rect();
	const auto terminal = (_look == Look::Terminal);
	if (terminal) {
		p.fillRect(clip, TerminalBg());
	} else {
		p.fillRect(clip, st::boxBg);
	}
	if (_items.empty()) {
		p.setFont(terminal ? st::normalFont->monospace() : st::normalFont);
		if (terminal) {
			p.setPen(TerminalDim());
		} else {
			p.setPen(st::windowSubTextFg);
		}
		p.drawText(
			QRect(0, 0, width(), _metrics.row * 2),
			tr::fg_command_palette_empty(tr::now),
			style::al_center);
		return;
	}
	const auto from = int(std::upper_bound(
		begin(_tops),
		end(_tops) - 1,
		clip.y()) - begin(_tops)) - 1;
	for (auto i = std::max(from, 0), count = int(_items.size()); i < count; ++i) {
		const auto top = _tops[i];
		if (top >= clip.y() + clip.height()) {
			break;
		}
		const auto &item = _items[i];
		const auto selected = (i == _selected);
		if (item.kind == Kind::Header) {
			paintHeader(p, item, top);
			continue;
		}
		switch (_look) {
		case Look::Standard: paintStandard(p, item, top, selected); break;
		case Look::Compact: paintCompact(p, item, top, selected); break;
		case Look::SearchBar: paintSearchBar(p, item, top, selected); break;
		case Look::Terminal: paintTerminal(p, item, top, selected); break;
		}
	}
}

void List::paintIcon(
		QPainter &p,
		const Item &item,
		int left,
		int top,
		int height,
		int size,
		bool selected) {
	if (item.peer) {
		auto &view = _userpics[not_null<PeerData*>(item.peer)];
		item.peer->paintUserpic(
			p,
			view,
			left,
			top + (height - size) / 2,
			size);
	} else if (item.icon) {
		const auto x = left + (size - item.icon->width()) / 2;
		const auto y = top + (height - item.icon->height()) / 2;
		if (selected && _look == Look::Compact) {
			item.icon->paint(p, x, y, width(), st::windowFgActive->c);
		} else {
			item.icon->paint(p, x, y, width());
		}
	}
}

void List::paintHeader(QPainter &p, const Item &item, int top) {
	const auto &font = st::semiboldFont;
	p.setFont(font);
	p.setPen(st::windowActiveTextFg);
	Ui::DrawTextLeft(
		p,
		_metrics.skip,
		top + _metrics.header - font->height - style::ConvertScale(3),
		width(),
		font->elided(item.title.toUpper(), width() - _metrics.skip * 2));
}

void List::paintStandard(
		QPainter &p,
		const Item &item,
		int top,
		bool selected) {
	const auto height = _metrics.row;
	if (selected) {
		p.fillRect(0, top, width(), height, st::windowBgOver);
	}
	const auto skip = _metrics.skip;
	const auto iconSize = _metrics.icon;
	paintIcon(p, item, skip, top, height, iconSize, selected);

	const auto &font = st::normalFont;
	const auto left = skip * 2 + iconSize;
	auto right = skip;
	if (!item.state.isEmpty()) {
		const auto stateWidth = font->width(item.state);
		p.setFont(font);
		p.setPen(st::windowSubTextFg);
		Ui::DrawTextLeft(
			p,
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
		Ui::DrawTextLeft(
			p,
			left,
			top + (height - font->height) / 2,
			width(),
			title);
		return;
	}
	const auto gap = style::ConvertScale(2);
	const auto titleTop = top + (height - font->height * 2 - gap) / 2;
	Ui::DrawTextLeft(p, left, titleTop, width(), title);
	p.setPen(st::windowSubTextFg);
	Ui::DrawTextLeft(
		p,
		left,
		titleTop + font->height + gap,
		width(),
		font->elided(item.subtitle, available));
}

void List::paintCompact(
		QPainter &p,
		const Item &item,
		int top,
		bool selected) {
	const auto height = _metrics.row;
	if (selected) {
		p.fillRect(0, top, width(), height, st::windowBgActive);
	}
	const auto skip = _metrics.skip;
	const auto iconSize = _metrics.icon;
	paintIcon(p, item, skip, top, height, iconSize, selected);

	const auto &font = st::normalFont;
	const auto left = skip + iconSize + skip;
	auto right = skip;
	// Switches show their state, chats and accounts what they are.
	const auto aside = !item.state.isEmpty()
		? item.state
		: (item.kind == Kind::Chat && item.subtitle.startsWith('@'))
		? item.subtitle
		: QString();
	if (!aside.isEmpty()) {
		const auto asideWidth = font->width(aside);
		p.setFont(font);
		if (selected) {
			p.setPen(st::windowFgActive);
		} else {
			p.setPen(st::windowSubTextFg);
		}
		Ui::DrawTextLeft(
			p,
			width() - right - asideWidth,
			top + (height - font->height) / 2,
			width(),
			aside,
			asideWidth);
		right += asideWidth + skip;
	}
	p.setFont(font);
	if (selected) {
		p.setPen(st::windowFgActive);
	} else {
		p.setPen(st::windowFg);
	}
	Ui::DrawTextLeft(
		p,
		left,
		top + (height - font->height) / 2,
		width(),
		font->elided(item.title, std::max(width() - left - right, 0)));
}

void List::paintSearchBar(
		QPainter &p,
		const Item &item,
		int top,
		bool selected) {
	const auto height = _metrics.row;
	const auto skip = _metrics.skip;
	if (selected) {
		const auto inset = style::ConvertScale(8);
		const auto radius = style::ConvertScale(10);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(
			QRect(inset, top + inset / 4, width() - inset * 2, height - inset / 2),
			radius,
			radius);
	}
	const auto iconSize = _metrics.icon;
	paintIcon(p, item, skip, top, height, iconSize, selected);

	const auto &font = st::normalFont;
	const auto left = skip + iconSize + skip;
	auto right = skip;
	auto aside = item.subtitle;
	if (!item.state.isEmpty()) {
		aside = aside.isEmpty()
			? item.state
			: (aside + u" · "_q + item.state);
	}
	if (!aside.isEmpty()) {
		const auto asideWidth = std::min(
			font->width(aside),
			width() / 3);
		p.setFont(font);
		p.setPen(st::windowSubTextFg);
		Ui::DrawTextLeft(
			p,
			width() - right - asideWidth,
			top + (height - font->height) / 2,
			width(),
			font->elided(aside, asideWidth),
			asideWidth);
		right += asideWidth + skip;
	}
	p.setFont(font);
	p.setPen(st::windowFg);
	Ui::DrawTextLeft(
		p,
		left,
		top + (height - font->height) / 2,
		width(),
		font->elided(item.title, std::max(width() - left - right, 0)));
}

void List::paintTerminal(
		QPainter &p,
		const Item &item,
		int top,
		bool selected) {
	const auto height = _metrics.row;
	if (selected) {
		p.fillRect(0, top, width(), height, TerminalSelectedBg());
	}
	const auto font = st::normalFont->monospace();
	const auto skip = _metrics.skip;
	const auto column = font->width(u"account  "_q);
	const auto y = top + (height - font->height) / 2;
	p.setFont(font);

	p.setPen(selected ? TerminalSelectedFg() : TerminalDim());
	Ui::DrawTextLeft(p, skip, y, width(), TerminalKind(item.kind));

	auto right = skip;
	if (!item.state.isEmpty()) {
		const auto state = u"["_q + item.state + u"]"_q;
		const auto stateWidth = font->width(state);
		p.setPen(TerminalDim());
		Ui::DrawTextLeft(p, width() - right - stateWidth, y, width(), state);
		right += stateWidth + skip;
	}
	const auto left = skip + column;
	p.setPen(selected ? TerminalSelectedFg() : TerminalFg());
	Ui::DrawTextLeft(
		p,
		left,
		y,
		width(),
		font->elided(item.title, std::max(width() - left - right, 0)));
}

void List::setSelected(int index, bool scroll) {
	if (_selected != index) {
		updateRow(_selected);
		_selected = index;
		updateRow(_selected);
	}
	if (scroll && _selected >= 0) {
		auto top = rowTop(_selected);
		// Keep the group title of the first rows visible.
		if (_selected > 0 && _items[_selected - 1].kind == Kind::Header) {
			top = rowTop(_selected - 1);
		}
		_scrollRequests.fire({ top, rowTop(_selected) + rowHeight(_selected) });
	}
}

void List::updateRow(int index) {
	if (index >= 0 && index < int(_items.size())) {
		update(0, rowTop(index), width(), rowHeight(index));
	}
}

int List::rowAt(QPoint position) const {
	if (position.y() < 0 || _items.empty()) {
		return -1;
	}
	const auto index = int(std::upper_bound(
		begin(_tops),
		end(_tops),
		position.y()) - begin(_tops)) - 1;
	return selectable(index) ? index : -1;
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

// A line of key hints under the list.
class Hint final : public Ui::RpWidget {
public:
	Hint(QWidget *parent, Look look);

	[[nodiscard]] static int DefaultHeight();

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	const Look _look;

};

Hint::Hint(QWidget *parent, Look look)
: RpWidget(parent)
, _look(look) {
	resize(width(), DefaultHeight());
}

int Hint::DefaultHeight() {
	return st::normalFont->height + style::ConvertScale(16);
}

void Hint::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto terminal = (_look == Look::Terminal);
	const auto font = terminal
		? st::normalFont->monospace()
		: st::normalFont;
	if (terminal) {
		p.fillRect(rect(), TerminalBg());
		p.setPen(TerminalDim());
	} else {
		p.fillRect(rect(), st::boxBg);
		p.setPen(st::windowSubTextFg);
	}
	p.setFont(font);
	const auto skip = MetricsFor(_look).skip;
	Ui::DrawTextLeft(
		p,
		skip,
		(height() - font->height) / 2,
		width(),
		font->elided(
			tr::fg_command_palette_hint(tr::now),
			std::max(width() - skip * 2, 0)));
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
	const Look _look;
	const Metrics _metrics;
	std::vector<Item> _commands;
	QPointer<Ui::MultiSelect> _select;
	QPointer<List> _list;
	bool _activated = false;

};

PaletteBox::PaletteBox(QWidget*, Controller controller)
: _controller(controller)
, _look(CurrentLook())
, _metrics(MetricsFor(_look)) {
}

void PaletteBox::prepare() {
	const auto width = _metrics.width;

	const auto select = Ui::CreateChild<Ui::MultiSelect>(
		this,
		st::defaultMultiSelect,
		tr::fg_command_palette_placeholder());
	_select = select;
	select->resizeToWidth(width);
	select->moveToLeft(0, 0);

	const auto list = setInnerWidget(
		object_ptr<List>(this, &_controller->session(), _look),
		st::boxScroll,
		select->height());
	_list = list;
	list->resizeToWidth(width);

	auto footer = 0;
	if (_metrics.footer) {
		const auto hint = Ui::CreateChild<Hint>(this, _look);
		footer = Hint::DefaultHeight();
		setInnerBottomSkip(footer);
		sizeValue(
		) | rpl::on_next([=](QSize size) {
			hint->setGeometry(0, size.height() - footer, size.width(), footer);
		}, hint->lifetime());
	}

	setDimensions(
		width,
		select->height() + _metrics.row * _metrics.visibleRows + footer);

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
	const auto page = std::max(_metrics.visibleRows - 1, 1);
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
		item.kind = Kind::Account;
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
		item.kind = Kind::Plugin;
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
	if (_look == Look::Compact && !items.empty()) {
		// Grouped by kind, each group keeps its own order.
		auto grouped = std::vector<Item>();
		grouped.reserve(items.size() + 4);
		for (const auto kind : {
				Kind::Action,
				Kind::Plugin,
				Kind::Account,
				Kind::Chat }) {
			auto header = true;
			for (auto &item : items) {
				if (item.kind != kind) {
					continue;
				} else if (std::exchange(header, false)) {
					auto title = Item();
					title.kind = Kind::Header;
					title.title = GroupTitle(kind);
					grouped.push_back(std::move(title));
				}
				grouped.push_back(std::move(item));
			}
		}
		items = std::move(grouped);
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
			item.kind = Kind::Chat;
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
