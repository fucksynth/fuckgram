/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "plugins/plugins_hooks.h"

#include "base/call_delayed.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_message_reactions.h"
#include "data/data_poll.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_key.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_reply_markup.h"
#include "history/view/history_view_element.h"
#include "inline_bots/inline_bot_result.h"
#include "lang/lang_keys.h"
#include "logs.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/facade.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "ayu/ui/settings/settings_appearance.h"
#include "ayu/ui/settings/settings_ayu.h"
#include "ayu/ui/settings/settings_chats.h"
#include "ayu/ui/settings/settings_filters.h"
#include "ayu/ui/settings/settings_general.h"
#include "ayu/ui/settings/settings_main.h"
#include "ayu/ui/settings/settings_other.h"
#include "settings/sections/settings_active_sessions.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_blocked_peers.h"
#include "settings/sections/settings_calls.h"
#include "settings/sections/settings_chat.h"
#include "settings/sections/settings_folders.h"
#include "settings/sections/settings_information.h"
#include "settings/sections/settings_main.h"
#include "settings/sections/settings_notifications.h"
#include "settings/sections/settings_privacy_security.h"
#include "settings/sections/settings_shortcuts.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/popup_menu.h"
#include "styles/style_menu_icons.h"

#include <crl/crl.h>

#include <cstring>

#include <QtCore/QCoreApplication>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtCore/QThread>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

namespace Plugins {
namespace details {

uint64 EnabledMask = 0;
uint64 SignalMask = 0;

} // namespace details
namespace {

constexpr auto kSlowCall = crl::time(50);

constexpr auto kComposeDelay = crl::time(400);
constexpr auto kThemeDelay = crl::time(300);
constexpr auto kTypingRepeat = crl::time(3000);
constexpr auto kUploadProgressDelay = crl::time(500);

Sink *CurrentSink = nullptr;
uint64 InFlightMask = 0;
uint64 SignalInFlightMask = 0;
int BypassDepth = 0;
int DisplayGenerationValue = 0;
int SettingCompose = 0; // a plugin sets the text: no compose.change

struct ComposeEntry {
	QPointer<QWidget> widget;
	Fn<TextWithTags()> get;
	Fn<void(const TextWithTags&)> set;
	rpl::lifetime lifetime;
};

[[nodiscard]] std::vector<ComposeEntry> &ComposeFields() {
	static auto result = std::vector<ComposeEntry>();
	std::erase_if(result, [](const ComposeEntry &entry) {
		return !entry.widget;
	});
	return result;
}

// The focused field, else the most recently registered visible one.
[[nodiscard]] ComposeEntry *CurrentCompose() {
	auto &list = ComposeFields();
	const auto focus = QApplication::focusWidget();
	if (focus) {
		for (auto &entry : list) {
			if (entry.widget == focus || entry.widget->isAncestorOf(focus)) {
				return &entry;
			}
		}
	}
	for (auto i = list.rbegin(); i != list.rend(); ++i) {
		if (i->widget->isVisible()) {
			return &*i;
		}
	}
	return nullptr;
}

[[nodiscard]] uint64 Bit(Hook hook) {
	return uint64(1) << uint32(hook);
}

[[nodiscard]] uint64 Bit(Signal signal) {
	return uint64(1) << uint32(signal);
}

[[nodiscard]] bool IsMainThread() {
	const auto app = QCoreApplication::instance();
	return app && (QThread::currentThread() == app->thread());
}

[[nodiscard]] const char *Name(Hook hook) {
	switch (hook) {
	case Hook::SendText: return "send_text";
	case Hook::SendMedia: return "send_media";
	case Hook::NewMessage: return "new_message";
	case Hook::OpenUrl: return "open_url";
	case Hook::AppState: return "app_state";
	case Hook::Screen: return "screen";
	case Hook::PeerMenu: return "peer_menu";
	case Hook::ClientEvent: return "client_event";
	case Hook::MessageMenu: return "message_menu";
	case Hook::DisplayText: return "display_text";
	case Hook::MainMenu: return "main_menu";
	case Hook::Update: return "update";
	case Hook::ProfileRows: return "profile_rows";
	case Hook::Request: return "request";
	case Hook::Response: return "response";
	case Hook::Updates: return "updates";
	case Hook::SendMenu: return "send_menu";
	case Hook::SettingsSection: return "settings_section";
	case Hook::Commands: return "commands";
	case Hook::Count: break;
	}
	return "unknown";
}

// Marks a hook as running, so a plugin that triggers the same hook from
// inside its own handler does not recurse into itself.
class InFlight final {
public:
	explicit InFlight(Hook hook)
	: _bit(Bit(hook))
	, _hook(hook)
	, _started(crl::now()) {
		InFlightMask |= _bit;
	}
	~InFlight() {
		InFlightMask &= ~_bit;
		if (const auto spent = crl::now() - _started; spent > kSlowCall) {
			LOG(("Plugins Warning: %1 hook took %2 ms"
				).arg(Name(_hook)
				).arg(spent));
		}
	}

private:
	const uint64 _bit = 0;
	const Hook _hook = Hook::Count;
	const crl::time _started = 0;

};

[[nodiscard]] bool Ready(Hook hook) {
	return CurrentSink && Has(hook) && !(InFlightMask & Bit(hook));
}

// The same for the generic events, see Notify() / Filter().
class SignalInFlight final {
public:
	explicit SignalInFlight(Signal signal)
	: _bit(Bit(signal))
	, _signal(signal)
	, _started(crl::now()) {
		SignalInFlightMask |= _bit;
	}
	~SignalInFlight() {
		SignalInFlightMask &= ~_bit;
		if (const auto spent = crl::now() - _started; spent > kSlowCall) {
			LOG(("Plugins Warning: event %1 took %2 ms"
				).arg(int(_signal)
				).arg(spent));
		}
	}

private:
	const uint64 _bit = 0;
	const Signal _signal = Signal::Count;
	const crl::time _started = 0;

};

[[nodiscard]] bool Ready(Signal signal) {
	return CurrentSink
		&& Has(signal)
		&& !(SignalInFlightMask & Bit(signal))
		&& IsMainThread();
}

[[nodiscard]] PeerData *ActivePeer() {
	if (!Core::IsAppLaunched()) {
		return nullptr;
	}
	const auto window = Core::App().activeWindow();
	const auto controller = window ? window->sessionController() : nullptr;
	return controller ? controller->activeChatCurrent().peer() : nullptr;
}

// Subscriptions that exist only while a plugin listens.
rpl::lifetime *StatusLifetime = nullptr;
rpl::lifetime *StatusSessionLifetime = nullptr;
rpl::lifetime *ThemeLifetime = nullptr;

crl::time ThemeChangedAt = 0;
bool ThemeScheduled = false;

QPointer<QWidget> ComposeChangedWidget;
crl::time ComposeChangedAt = 0;
bool ComposeScheduled = false;

void NotifyUserStatus(not_null<PeerData*> peer);
void RefreshSubscriptions();

} // namespace

void SetSink(Sink *sink) {
	CurrentSink = sink;
	if (!sink) {
		details::EnabledMask = 0;
		details::SignalMask = 0;
		RefreshSubscriptions();
	}
}

void SetEnabled(Hook hook, bool enabled) {
	if (hook == Hook::Count) {
		return;
	} else if (enabled) {
		details::EnabledMask |= Bit(hook);
	} else {
		details::EnabledMask &= ~Bit(hook);
	}
}

void SetEnabled(Signal signal, bool enabled) {
	if (signal == Signal::Count) {
		return;
	}
	const auto was = details::SignalMask;
	if (enabled) {
		details::SignalMask |= Bit(signal);
	} else {
		details::SignalMask &= ~Bit(signal);
	}
	if (details::SignalMask != was) {
		RefreshSubscriptions();
	}
}

BypassScope::BypassScope() {
	++BypassDepth;
}

BypassScope::~BypassScope() {
	--BypassDepth;
}

SendTextResult FilterSendText(SendTextRequest &&request) {
	if (BypassDepth > 0 || !Ready(Hook::SendText)) {
		return {};
	}
	const auto guard = InFlight(Hook::SendText);
	auto result = CurrentSink->sendText(request);
	if (result.verdict == Verdict::Modify && result.text.text.isEmpty()) {
		// Nothing left to send.
		result.verdict = Verdict::Cancel;
	}
	return result;
}

bool SendMedia(SendMediaRequest &&request) {
	if (BypassDepth > 0 || !Ready(Hook::SendMedia)) {
		return false;
	}
	const auto guard = InFlight(Hook::SendMedia);
	return CurrentSink->sendMedia(request);
}

void NewMessage(not_null<HistoryItem*> item, mtpTypeId service) {
	if (!Ready(Hook::NewMessage)) {
		return;
	}
	const auto guard = InFlight(Hook::NewMessage);
	CurrentSink->newMessage(item, service);
}

bool OpenUrl(const QString &url, bool local) {
	if (!Ready(Hook::OpenUrl)) {
		return false;
	}
	const auto guard = InFlight(Hook::OpenUrl);
	return CurrentSink->openUrl(url, local);
}

void NotifyAppState(AppState state) {
	if (!Ready(Hook::AppState)) {
		return;
	}
	const auto guard = InFlight(Hook::AppState);
	CurrentSink->appState(state);
}

void NotifyScreen(Screen screen, PeerData *peer, MsgId topic) {
	if (!Ready(Hook::Screen)) {
		return;
	}
	const auto guard = InFlight(Hook::Screen);
	CurrentSink->screen(screen, peer, topic);
}

void FillPeerMenu(
		PeerMenuPlace place,
		not_null<PeerData*> peer,
		const Ui::Menu::MenuCallback &addAction) {
	if (!Ready(Hook::PeerMenu)) {
		return;
	}
	auto items = std::vector<MenuItem>();
	{
		const auto guard = InFlight(Hook::PeerMenu);
		CurrentSink->peerMenu(place, peer, items);
	}
	std::erase_if(items, [](const MenuItem &item) {
		return item.text.isEmpty() || !item.handler;
	});
	if (items.empty()) {
		return;
	}
	if (place == PeerMenuPlace::Profile) {
		for (auto &item : items) {
			addAction(
				item.text,
				std::move(item.handler),
				item.icon ? item.icon : &st::menuIconBotCommands);
		}
		return;
	}
	addAction(Ui::Menu::MenuCallback::Args{
		.text = tr::fg_plugins(tr::now),
		.handler = nullptr,
		.icon = &st::menuIconBotCommands,
		.fillSubmenu = [items = std::move(items)](
				not_null<Ui::PopupMenu*> menu) mutable {
			for (auto &item : items) {
				menu->addAction(
					item.text,
					std::move(item.handler),
					item.icon ? item.icon : &st::menuIconBotCommands);
			}
		},
	});
}

bool InterceptClientEvent(ClientEventArgs &&args) {
	if (!Ready(Hook::ClientEvent)) {
		return false;
	}
	const auto guard = InFlight(Hook::ClientEvent);
	return CurrentSink->clientEvent(args);
}

void FillMessageMenu(not_null<Ui::PopupMenu*> menu, HistoryItem *item) {
	if (!item || !Ready(Hook::MessageMenu)) {
		return;
	}
	auto items = std::vector<MenuItem>();
	{
		const auto guard = InFlight(Hook::MessageMenu);
		CurrentSink->messageMenu(item, items);
	}
	for (auto &entry : items) {
		if (entry.text.isEmpty() || !entry.handler) {
			continue;
		}
		menu->addAction(
			entry.text,
			std::move(entry.handler),
			entry.icon ? entry.icon : &st::menuIconBotCommands);
	}
}

std::optional<QString> DisplayText(
		DisplayTextPlace place,
		PeerData *peer,
		HistoryItem *item,
		const QString &text) {
	if (!Ready(Hook::DisplayText)) {
		return std::nullopt;
	}
	const auto guard = InFlight(Hook::DisplayText);
	auto result = CurrentSink->displayText(place, peer, item, text);
	if (result && *result == text) {
		return std::nullopt;
	}
	return result;
}

int DisplayGeneration() {
	return DisplayGenerationValue;
}

void RefreshDisplayText() {
	++DisplayGenerationValue;
	for (const auto &entry : Core::App().domain().accounts()) {
		if (!entry.account->sessionExists()) {
			continue;
		}
		auto &data = entry.account->session().data();
		const auto refresh = [&](not_null<PeerData*> peer) {
			const auto history = data.historyLoaded(peer->id);
			if (!history) {
				return;
			}
			for (const auto &block : history->blocks) {
				for (const auto &view : block->messages) {
					data.requestItemTextRefresh(view->data());
				}
			}
		};
		// Fn<void(not_null<UserData*>)> can't take a PeerData handler.
		data.enumerateUsers([&](not_null<UserData*> user) {
			refresh(user);
		});
		data.enumerateGroups(refresh);
		data.enumerateBroadcasts([&](not_null<ChannelData*> channel) {
			refresh(channel);
		});
	}
}

void FillSendMenu(not_null<Ui::PopupMenu*> menu, PeerData *peer) {
	if (!Ready(Hook::SendMenu)) {
		return;
	}
	auto items = std::vector<MenuItem>();
	{
		const auto guard = InFlight(Hook::SendMenu);
		CurrentSink->sendMenu(peer, items);
	}
	for (auto &entry : items) {
		if (entry.text.isEmpty() || !entry.handler) {
			continue;
		}
		menu->addAction(
			entry.text,
			std::move(entry.handler),
			entry.icon ? entry.icon : &st::menuIconBotCommands);
	}
}

QString SettingsSectionName(const Settings::Type &type) {
	const auto known = std::vector<std::pair<Settings::Type, const char*>>{
		{ Settings::MainId(), "main" },
		{ Settings::InformationId(), "account" },
		{ Settings::NotificationsId(), "notifications" },
		{ Settings::PrivacySecurityId(), "privacy" },
		{ Settings::ChatId(), "chats" },
		{ Settings::FoldersId(), "folders" },
		{ Settings::AdvancedId(), "advanced" },
		{ Settings::CallsId(), "calls" },
		{ Settings::SessionsId(), "sessions" },
		{ Settings::BlockedPeersId(), "blocked" },
		{ Settings::ShortcutsId(), "shortcuts" },
		{ Settings::AyuMainId(), "fuckgram" },
		{ Settings::AyuGhostId(), "fuckgram.ghost" },
		{ Settings::AyuFiltersId(), "fuckgram.filters" },
		{ Settings::AyuGeneralId(), "fuckgram.general" },
		{ Settings::AyuAppearanceId(), "fuckgram.appearance" },
		{ Settings::AyuChatsId(), "fuckgram.chats" },
		{ Settings::AyuOtherId(), "fuckgram.other" },
	};
	for (const auto &[id, name] : known) {
		if (id == type) {
			return QString::fromLatin1(name);
		}
	}
	return QString();
}

void FillSettingsSection(
		const Settings::Type &type,
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	if (!Ready(Hook::SettingsSection)) {
		return;
	}
	if (const auto name = SettingsSectionName(type); !name.isEmpty()) {
		FillSettingsSection(name, container, controller);
	}
}

void FillSettingsSection(
		const QString &section,
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	if (!Ready(Hook::SettingsSection)) {
		return;
	}
	const auto guard = InFlight(Hook::SettingsSection);
	CurrentSink->settingsSection(section, container, controller);
}

std::vector<PaletteCommand> PaletteCommands() {
	if (!Ready(Hook::Commands)) {
		return {};
	}
	auto items = std::vector<PaletteCommand>();
	{
		const auto guard = InFlight(Hook::Commands);
		CurrentSink->paletteCommands(items);
	}
	std::erase_if(items, [](const PaletteCommand &item) {
		return item.text.isEmpty() || !item.handler;
	});
	return items;
}

std::vector<MenuItem> MainMenuItems() {
	if (!Ready(Hook::MainMenu)) {
		return {};
	}
	auto items = std::vector<MenuItem>();
	{
		const auto guard = InFlight(Hook::MainMenu);
		CurrentSink->mainMenu(items);
	}
	std::erase_if(items, [](const MenuItem &item) {
		return item.text.isEmpty() || !item.handler;
	});
	return items;
}

namespace {

void FlushComposeChange() {
	const auto left = ComposeChangedAt + kComposeDelay - crl::now();
	if (left > 0) {
		base::call_delayed(left, [] { FlushComposeChange(); });
		return;
	}
	ComposeScheduled = false;
	const auto widget = ComposeChangedWidget.data();
	if (!widget || !Has(Signal::ComposeChange)) {
		return;
	}
	for (const auto &entry : ComposeFields()) {
		if (entry.widget.data() != widget) {
			continue;
		}
		auto data = EventData();
		data.text("text", entry.get().text);
		if (const auto peer = ActivePeer()) {
			data.peer("peer", peer->id);
		}
		Notify(Signal::ComposeChange, std::move(data));
		return;
	}
}

void ComposeChanged(QPointer<QWidget> widget) {
	if (!Has(Signal::ComposeChange) || SettingCompose > 0 || !widget) {
		return;
	}
	ComposeChangedWidget = widget;
	ComposeChangedAt = crl::now();
	if (!ComposeScheduled) {
		ComposeScheduled = true;
		base::call_delayed(kComposeDelay, [] { FlushComposeChange(); });
	}
}

} // namespace

void RegisterComposeField(
		not_null<QWidget*> widget,
		Fn<TextWithTags()> get,
		Fn<void(const TextWithTags&)> set,
		rpl::producer<> changes) {
	auto &list = ComposeFields();
	list.push_back({
		.widget = widget.get(),
		.get = std::move(get),
		.set = std::move(set),
	});
	const auto weak = QPointer<QWidget>(widget.get());
	std::move(
		changes
	) | rpl::on_next([=] {
		ComposeChanged(weak);
	}, list.back().lifetime);
}

std::optional<TextWithTags> ComposeText() {
	if (const auto entry = CurrentCompose()) {
		return entry->get();
	}
	return std::nullopt;
}

bool SetComposeText(const TextWithTags &text) {
	if (const auto entry = CurrentCompose()) {
		++SettingCompose;
		entry->set(text);
		--SettingCompose;
		return true;
	}
	return false;
}

bool FilterUpdate(
		not_null<Main::Session*> session,
		const MTPUpdate &update) {
	if (!Ready(Hook::Update)) {
		return false;
	}
	const auto guard = InFlight(Hook::Update);
	return CurrentSink->update(session, update);
}

std::vector<ProfileRow> ProfileRows(not_null<PeerData*> peer) {
	if (!Ready(Hook::ProfileRows)) {
		return {};
	}
	auto rows = std::vector<ProfileRow>();
	{
		const auto guard = InFlight(Hook::ProfileRows);
		CurrentSink->profileRows(peer, rows);
	}
	std::erase_if(rows, [](const ProfileRow &row) {
		return row.label.isEmpty() || row.value.isEmpty();
	});
	return rows;
}

namespace {

[[nodiscard]] bool OnMainThread() {
	const auto app = QCoreApplication::instance();
	return app && (QThread::currentThread() == app->thread());
}

} // namespace

RawResult FilterRequest(const RawRequest &request) {
	if (!OnMainThread() || !Ready(Hook::Request)) {
		return {};
	}
	const auto guard = InFlight(Hook::Request);
	auto result = CurrentSink->request(request);
	if (result.verdict == Verdict::Modify && result.body.isEmpty()) {
		result.verdict = Verdict::Default;
	}
	return result;
}

std::optional<mtpBuffer> FilterResponse(
		not_null<MTP::Instance*> instance,
		mtpRequestId requestId,
		const mtpBuffer &reply) {
	if (!OnMainThread() || !Ready(Hook::Response)) {
		return std::nullopt;
	}
	const auto guard = InFlight(Hook::Response);
	auto result = CurrentSink->response(instance, requestId, reply);
	if (result && result->isEmpty()) {
		return std::nullopt;
	}
	return result;
}

RawResult FilterUpdates(
		not_null<MTP::Instance*> instance,
		const mtpBuffer &updates) {
	if (!OnMainThread() || !Ready(Hook::Updates)) {
		return {};
	}
	const auto guard = InFlight(Hook::Updates);
	auto result = CurrentSink->updates(instance, updates);
	if (result.verdict == Verdict::Modify && result.body.isEmpty()) {
		result.verdict = Verdict::Default;
	}
	return result;
}

bool HasPluginManager() {
	return CurrentSink && CurrentSink->hasPluginManager();
}

void OpenPluginManager(Window::SessionController *controller) {
	if (HasPluginManager()) {
		CurrentSink->openPluginManager(controller);
	}
}

void RaiseOverlays(not_null<QWidget*> body) {
	// children() is the stacking order: raising in it keeps the overlays
	// in the order they were opened.
	const auto children = body->children();
	for (const auto child : children) {
		const auto widget = qobject_cast<QWidget*>(child);
		if (widget && widget->objectName() == QLatin1String(kOverlayObjectName)) {
			widget->raise();
		}
	}
}

// Generic events.

EventData &EventData::flag(const char *key, bool value) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Bool;
	field.number = value ? 1 : 0;
	return *this;
}

EventData &EventData::number(const char *key, int64 value) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Int;
	field.number = value;
	return *this;
}

EventData &EventData::text(const char *key, const QString &value) {
	for (auto &field : fields) {
		if (field.type == EventField::Type::String
			&& !strcmp(field.key, key)) {
			field.string = value;
			return *this;
		}
	}
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::String;
	field.string = value;
	return *this;
}

EventData &EventData::bytes(const char *key, const QByteArray &value) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Bytes;
	field.bytes = value;
	return *this;
}

EventData &EventData::peer(const char *key, PeerId value) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Peer;
	field.peer = value;
	return *this;
}

EventData &EventData::message(const char *key, not_null<HistoryItem*> item) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Message;
	field.item = item.get();
	return *this;
}

EventData &EventData::numbers(const char *key, std::vector<int64> values) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Ints;
	field.numbers = std::move(values);
	return *this;
}

EventData &EventData::texts(const char *key, std::vector<QString> values) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Strings;
	field.strings = std::move(values);
	return *this;
}

EventData &EventData::records(
		const char *key,
		std::vector<EventData> values) {
	auto &field = fields.emplace_back();
	field.key = key;
	field.type = EventField::Type::Records;
	field.records = std::move(values);
	return *this;
}

const EventField *EventData::find(const char *key) const {
	for (const auto &field : fields) {
		if (!strcmp(field.key, key)) {
			return &field;
		}
	}
	return nullptr;
}

void Notify(Signal signal, EventData &&data) {
	if (!Ready(signal)) {
		return;
	}
	const auto guard = SignalInFlight(signal);
	CurrentSink->notify(signal, data);
}

EventResult Filter(Signal signal, EventData &&data) {
	if (BypassDepth > 0 || !Ready(signal)) {
		return {};
	}
	const auto guard = SignalInFlight(signal);
	return CurrentSink->filter(signal, data);
}

namespace {

[[nodiscard]] bool Cancelled(Signal signal, EventData &&data) {
	return Filter(signal, std::move(data)).verdict == Verdict::Cancel;
}

// Delivered on the next event loop turn: the data code that calls these
// may be in the middle of applying a batch of updates.
void Post(Signal signal, EventData &&data) {
	crl::on_main([signal, data = std::move(data)] {
		auto copy = data;
		Notify(signal, std::move(copy));
	});
}

[[nodiscard]] EventData MessageRecord(not_null<HistoryItem*> item) {
	auto result = EventData();
	result.peer("peer", item->history()->peer->id)
		.number("id", item->id.bare)
		.message("message", item);
	return result;
}

void FlushTheme() {
	const auto left = ThemeChangedAt + kThemeDelay - crl::now();
	if (left > 0) {
		base::call_delayed(left, [] { FlushTheme(); });
		return;
	}
	ThemeScheduled = false;
	auto data = EventData();
	data.flag("dark", Window::Theme::IsNightMode());
	Notify(Signal::Theme, std::move(data));
}

void ThemeChanged() {
	ThemeChangedAt = crl::now();
	if (!ThemeScheduled) {
		ThemeScheduled = true;
		base::call_delayed(kThemeDelay, [] { FlushTheme(); });
	}
}

void NotifyUserStatus(not_null<PeerData*> peer) {
	const auto user = peer->asUser();
	if (!user || !Ready(Signal::UserStatus)) {
		return;
	}
	const auto status = user->lastseen();
	const auto now = base::unixtime::now();
	const auto online = status.isOnline(now);
	const auto name = online
		? "online"
		: status.isRecently()
		? "recently"
		: status.isWithinWeek()
		? "week"
		: status.isWithinMonth()
		? "month"
		: status.isLongAgo()
		? "long_ago"
		: (status.onlineTill() > 0)
		? "offline"
		: "hidden";
	auto data = EventData();
	data.peer("peer", user->id)
		.flag("online", online)
		.text("status", QString::fromLatin1(name))
		.number("last_seen", status.onlineTill());
	Notify(Signal::UserStatus, std::move(data));
}

void RefreshSubscriptions() {
	const auto status = Has(Signal::UserStatus);
	if (status && !StatusLifetime && Core::IsAppLaunched()) {
		StatusLifetime = new rpl::lifetime();
		StatusSessionLifetime = new rpl::lifetime();
		Core::App().domain().activeSessionValue(
		) | rpl::on_next([](Main::Session *session) {
			StatusSessionLifetime->destroy();
			if (!session) {
				return;
			}
			session->changes().peerUpdates(
				Data::PeerUpdate::Flag::OnlineStatus
			) | rpl::on_next([](const Data::PeerUpdate &update) {
				NotifyUserStatus(update.peer);
			}, *StatusSessionLifetime);
		}, *StatusLifetime);
	} else if (!status && StatusLifetime) {
		delete base::take(StatusLifetime);
		delete base::take(StatusSessionLifetime);
	}

	const auto theme = Has(Signal::Theme);
	if (theme && !ThemeLifetime) {
		ThemeLifetime = new rpl::lifetime();
		style::PaletteChanged(
		) | rpl::on_next([] {
			ThemeChanged();
		}, *ThemeLifetime);
	} else if (!theme && ThemeLifetime) {
		delete base::take(ThemeLifetime);
	}
}

[[nodiscard]] QString ReactionKey(const Data::ReactionId &id) {
	if (const auto custom = id.custom()) {
		return u"#"_q + QString::number(custom);
	}
	return id.emoji();
}

[[nodiscard]] const char *TypingName(mtpTypeId type) {
	switch (type) {
	case mtpc_sendMessageTypingAction: return "typing";
	case mtpc_sendMessageCancelAction: return "cancel";
	case mtpc_sendMessageRecordVideoAction: return "record_video";
	case mtpc_sendMessageUploadVideoAction: return "upload_video";
	case mtpc_sendMessageRecordAudioAction: return "record_voice";
	case mtpc_sendMessageUploadAudioAction: return "upload_voice";
	case mtpc_sendMessageUploadPhotoAction: return "upload_photo";
	case mtpc_sendMessageUploadDocumentAction: return "upload_document";
	case mtpc_sendMessageGeoLocationAction: return "location";
	case mtpc_sendMessageChooseContactAction: return "contact";
	case mtpc_sendMessageGamePlayAction: return "game";
	case mtpc_sendMessageRecordRoundAction: return "record_round";
	case mtpc_sendMessageUploadRoundAction: return "upload_round";
	case mtpc_sendMessageChooseStickerAction: return "sticker";
	case mtpc_sendMessageHistoryImportAction: return "import";
	}
	return "other";
}

[[nodiscard]] const char *ButtonTypeName(HistoryMessageMarkupButton::Type type) {
	using Type = HistoryMessageMarkupButton::Type;
	switch (type) {
	case Type::Default: return "text";
	case Type::Url: return "url";
	case Type::Callback: return "callback";
	case Type::CallbackWithPassword: return "callback_password";
	case Type::RequestPhone: return "request_phone";
	case Type::RequestLocation: return "request_location";
	case Type::RequestPoll: return "request_poll";
	case Type::RequestPeer: return "request_peer";
	case Type::SwitchInline: return "switch_inline";
	case Type::SwitchInlineSame: return "switch_inline_same";
	case Type::Game: return "game";
	case Type::Buy: return "buy";
	case Type::Auth: return "login_url";
	case Type::UserProfile: return "user_profile";
	case Type::WebView: return "web_app";
	case Type::SimpleWebView: return "simple_web_app";
	case Type::CopyText: return "copy";
	default: break;
	}
	return "other";
}

} // namespace

void NotifyMessageEdit(not_null<HistoryItem*> item, const QString &oldText) {
	if (!Ready(Signal::MessageEdit) || item->isService()) {
		return;
	}
	const auto text = item->originalText().text;
	if (text == oldText) {
		return;
	}
	auto data = MessageRecord(item);
	data.text("old_text", oldText)
		.text("text", text)
		.number("date", item->date());
	Notify(Signal::MessageEdit, std::move(data));
}

void NotifyMessagesDeleted(
		not_null<Main::Session*> session,
		PeerId channel,
		const QVector<MTPint> &ids) {
	if (!Ready(Signal::MessageDelete) || ids.isEmpty()) {
		return;
	}
	const auto owner = &session->data();
	auto list = std::vector<int64>();
	list.reserve(ids.size());
	auto messages = std::vector<EventData>();
	for (const auto &id : ids) {
		list.push_back(id.v);
		const auto item = channel
			? owner->message(channel, MsgId(id.v))
			: owner->nonChannelMessage(MsgId(id.v));
		if (!item) {
			continue;
		}
		auto entry = EventData();
		entry.number("id", id.v)
			.peer("peer", item->history()->peer->id)
			.peer("from", item->from()->id)
			.text("text", item->originalText().text)
			.flag("out", item->out())
			.number("date", item->date());
		messages.push_back(std::move(entry));
	}
	auto data = EventData();
	if (channel) {
		data.peer("peer", channel);
	}
	data.numbers("ids", std::move(list))
		.records("messages", std::move(messages));
	Notify(Signal::MessageDelete, std::move(data));
}

bool FilterMediaSend(
		not_null<History*> history,
		DocumentData *document,
		bool photo,
		const QString &dice) {
	if (BypassDepth > 0 || !Ready(Signal::MediaSend)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", history->peer->id);
	if (!dice.isEmpty()) {
		data.text("kind", u"dice"_q).text("emoji", dice);
	} else if (photo) {
		data.text("kind", u"photo"_q);
	} else if (document) {
		const auto sticker = document->sticker();
		const auto kind = sticker
			? "sticker"
			: document->isVideoMessage()
			? "round"
			: document->isVoiceMessage()
			? "voice"
			: (document->isGifv() || document->isAnimation())
			? "gif"
			: document->isVideoFile()
			? "video"
			: document->isAudioFile()
			? "audio"
			: "file";
		data.text("kind", QString::fromLatin1(kind))
			.number("document", int64(document->id))
			.text("name", document->filename());
		if (sticker) {
			data.text("emoji", sticker->alt);
		}
	} else {
		return false;
	}
	return Cancelled(Signal::MediaSend, std::move(data));
}

bool FilterInlineSend(
		not_null<History*> history,
		not_null<UserData*> bot,
		not_null<InlineBots::Result*> result) {
	if (BypassDepth > 0 || !Ready(Signal::InlineSend)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", history->peer->id)
		.peer("bot", bot->id)
		.text("query_id", QString::number(result->getQueryId()))
		.text("id", result->getId())
		.text("title", result->getLayoutTitle())
		.text("description", result->getLayoutDescription())
		.text("url", result->contentUrl());
	if (const auto document = result->document()) {
		data.number("document", int64(document->id));
	}
	return Cancelled(Signal::InlineSend, std::move(data));
}

bool FilterForward(
		not_null<History*> to,
		const HistoryItemsList &items,
		bool dropAuthor,
		bool dropCaptions) {
	if (BypassDepth > 0 || !Ready(Signal::MessageForward) || items.empty()) {
		return false;
	}
	auto list = std::vector<int64>();
	list.reserve(items.size());
	for (const auto &item : items) {
		list.push_back(item->id.bare);
	}
	auto data = EventData();
	data.peer("peer", to->peer->id)
		.peer("from", items.front()->history()->peer->id)
		.numbers("ids", std::move(list))
		.flag("drop_author", dropAuthor)
		.flag("drop_captions", dropCaptions);
	return Cancelled(Signal::MessageForward, std::move(data));
}

std::optional<ReactorsSnapshot> SnapshotReactors(
		not_null<HistoryItem*> item) {
	if (!Ready(Signal::ReactionNew) || !item->out()) {
		return std::nullopt;
	}
	auto result = ReactorsSnapshot();
	for (const auto &entry : item->recentReactions()) {
		const auto key = ReactionKey(entry.first);
		for (const auto &one : entry.second) {
			result.emplace_back(one.peer->id, key);
		}
	}
	return result;
}

void NotifyReactions(
		not_null<HistoryItem*> item,
		const ReactorsSnapshot &was) {
	if (!Ready(Signal::ReactionNew)) {
		return;
	}
	auto added = std::vector<EventData>();
	for (const auto &entry : item->recentReactions()) {
		const auto &id = entry.first;
		const auto key = ReactionKey(id);
		for (const auto &one : entry.second) {
			if (one.my || one.peer->isSelf()) {
				continue;
			}
			const auto pair = std::make_pair(one.peer->id, key);
			if (std::find(begin(was), end(was), pair) != end(was)) {
				continue;
			}
			auto reactor = EventData();
			reactor.peer("peer", one.peer->id)
				.text("emoji", id.emoji())
				.number("custom_emoji_id", int64(id.custom()))
				.flag("paid", id.paid())
				.flag("big", one.big);
			added.push_back(std::move(reactor));
		}
	}
	if (added.empty()) {
		return;
	}
	auto data = MessageRecord(item);
	data.records("reactors", std::move(added));
	Notify(Signal::ReactionNew, std::move(data));
}

void NotifyOutboxRead(not_null<History*> history, MsgId till) {
	if (!Ready(Signal::MessageRead)) {
		return;
	}
	auto data = EventData();
	data.peer("peer", history->peer->id).number("max_id", till.bare);
	Notify(Signal::MessageRead, std::move(data));
}

void NotifyTyping(
		not_null<History*> history,
		MsgId topic,
		not_null<PeerData*> from,
		const MTPSendMessageAction &action) {
	if (!Ready(Signal::Typing)) {
		return;
	}
	static auto last = base::flat_map<QString, crl::time>();
	const auto name = TypingName(action.type());
	const auto key = QString(QString::number(history->peer->id.value)
		+ QChar(u':')
		+ QString::number(from->id.value)
		+ QChar(u':')
		+ QString::number(topic.bare)
		+ QChar(u':')
		+ QString::fromLatin1(name));
	const auto now = crl::now();
	if (action.type() != mtpc_sendMessageCancelAction) {
		const auto i = last.find(key);
		if (i != end(last) && now - i->second < kTypingRepeat) {
			return;
		}
	}
	if (last.size() > 512) {
		last.clear();
	}
	last[key] = now;
	auto data = EventData();
	data.peer("peer", history->peer->id)
		.peer("from", from->id)
		.number("topic", topic.bare)
		.text("action", QString::fromLatin1(name));
	Notify(Signal::Typing, std::move(data));
}

bool FilterCallIncoming(not_null<UserData*> user, bool video) {
	if (!Ready(Signal::CallIncoming)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", user->id).flag("video", video);
	return Cancelled(Signal::CallIncoming, std::move(data));
}

void NotifyCallState(
		not_null<UserData*> user,
		const char *state,
		bool incoming,
		bool video,
		crl::time duration) {
	if (!Ready(Signal::CallState)) {
		return;
	}
	auto data = EventData();
	data.peer("peer", user->id)
		.text("state", QString::fromLatin1(state))
		.flag("incoming", incoming)
		.flag("video", video)
		.number("duration_ms", duration);
	Notify(Signal::CallState, std::move(data));
}

bool FilterDeleteRequest(const MessageIdsList &ids, bool revoke) {
	if (BypassDepth > 0 || !Ready(Signal::MessageDeleteRequest)) {
		return false;
	}
	auto list = std::vector<EventData>();
	list.reserve(ids.size());
	for (const auto &id : ids) {
		auto entry = EventData();
		entry.peer("peer", id.peer).number("id", id.msg.bare);
		list.push_back(std::move(entry));
	}
	auto data = EventData();
	data.records("messages", std::move(list)).flag("revoke", revoke);
	return Cancelled(Signal::MessageDeleteRequest, std::move(data));
}

EventResult FilterEditSend(
		not_null<HistoryItem*> item,
		const QString &text) {
	if (BypassDepth > 0 || !Ready(Signal::MessageEditSend)) {
		return {};
	}
	auto data = MessageRecord(item);
	data.text("text", text);
	auto result = Filter(Signal::MessageEditSend, std::move(data));
	if (result.verdict == Verdict::Modify
		&& (result.text == text || result.text.isEmpty())) {
		result.verdict = result.text.isEmpty()
			? Verdict::Cancel
			: Verdict::Default;
	}
	return result;
}

void NotifyMessageSent(not_null<HistoryItem*> item, MsgId localId) {
	if (!Ready(Signal::MessageSent)) {
		return;
	}
	auto data = MessageRecord(item);
	data.number("local_id", localId.bare);
	Notify(Signal::MessageSent, std::move(data));
}

void NotifyMessageFailed(not_null<HistoryItem*> item) {
	if (!Ready(Signal::MessageFailed)) {
		return;
	}
	Notify(Signal::MessageFailed, MessageRecord(item));
}

bool FilterBotButton(
		not_null<HistoryItem*> item,
		const HistoryMessageMarkupButton &button) {
	if (BypassDepth > 0 || !Ready(Signal::BotButton)) {
		return false;
	}
	using Type = HistoryMessageMarkupButton::Type;
	auto data = MessageRecord(item);
	data.text("type", QString::fromLatin1(ButtonTypeName(button.type)))
		.text("text", button.text)
		.bytes("data", button.data);
	if (button.type == Type::Url) {
		data.text("url", QString::fromUtf8(button.data));
	}
	if (const auto bot = item->viaBot()) {
		data.peer("bot", bot->id);
	} else if (item->from()->isUser()) {
		data.peer("bot", item->from()->id);
	}
	return Cancelled(Signal::BotButton, std::move(data));
}

EventResult FilterComposePaste(
		const QString &text,
		bool hasImage,
		const QStringList &urls) {
	if (BypassDepth > 0 || !Ready(Signal::ComposePaste)) {
		return {};
	}
	auto list = std::vector<QString>();
	list.reserve(urls.size());
	for (const auto &url : urls) {
		list.push_back(url);
	}
	auto data = EventData();
	if (const auto peer = ActivePeer()) {
		data.peer("peer", peer->id);
	}
	data.text("text", text)
		.flag("has_image", hasImage)
		.texts("urls", std::move(list));
	auto result = Filter(Signal::ComposePaste, std::move(data));
	if (result.verdict == Verdict::Modify && result.text == text) {
		result.verdict = Verdict::Default;
	}
	return result;
}

EventResult FilterInlineQuery(
		not_null<UserData*> bot,
		not_null<PeerData*> peer,
		const QString &query,
		const QString &offset) {
	if (BypassDepth > 0 || !Ready(Signal::InlineQuery)) {
		return {};
	}
	auto data = EventData();
	data.peer("bot", bot->id)
		.peer("peer", peer->id)
		.text("query", query)
		.text("offset", offset);
	auto result = Filter(Signal::InlineQuery, std::move(data));
	if (result.verdict == Verdict::Modify && result.text == query) {
		result.verdict = Verdict::Default;
	}
	return result;
}

bool FilterLinkPreview(const QString &url) {
	if (BypassDepth > 0 || !Ready(Signal::LinkPreview)) {
		return false;
	}
	auto data = EventData();
	if (const auto peer = ActivePeer()) {
		data.peer("peer", peer->id);
	}
	data.text("url", url);
	return Cancelled(Signal::LinkPreview, std::move(data));
}

bool FilterPollVote(
		not_null<HistoryItem*> item,
		const std::vector<QByteArray> &options) {
	if (BypassDepth > 0 || !Ready(Signal::PollVote)) {
		return false;
	}
	const auto media = item->media();
	const auto poll = media ? media->poll() : nullptr;
	auto answers = std::vector<QString>();
	auto indices = std::vector<int64>();
	if (poll) {
		for (const auto &option : options) {
			for (auto i = 0; i != int(poll->answers.size()); ++i) {
				if (poll->answers[i].option == option) {
					answers.push_back(poll->answers[i].text.text);
					indices.push_back(i + 1);
					break;
				}
			}
		}
	}
	auto data = MessageRecord(item);
	data.texts("answers", std::move(answers))
		.numbers("options", std::move(indices))
		.flag("retract", options.empty());
	if (poll) {
		data.text("question", poll->question.text);
	}
	return Cancelled(Signal::PollVote, std::move(data));
}

void NotifyRecord(const char *phase, bool round, crl::time duration) {
	if (!Ready(Signal::Record)) {
		return;
	}
	auto data = EventData();
	if (const auto peer = ActivePeer()) {
		data.peer("peer", peer->id);
	}
	data.text("phase", QString::fromLatin1(phase))
		.flag("round", round)
		.number("duration_ms", duration);
	Notify(Signal::Record, std::move(data));
}

void NotifyAccount(Signal signal, not_null<Main::Account*> account) {
	if (!Ready(signal)) {
		return;
	}
	auto data = EventData();
	if (account->sessionExists()) {
		data.peer("peer", account->session().userPeerId());
	}
	Notify(signal, std::move(data));
}

void NotifyConnection(not_null<Main::Account*> account, int32 state) {
	if (!Ready(Signal::Connection) || !Core::IsAppLaunched()) {
		return;
	} else if (&Core::App().domain().active() != account.get()) {
		return;
	}
	static auto lastAccount = (const Main::Account*)nullptr;
	static auto lastState = (const char*)nullptr;
	const auto name = (state == MTP::ConnectedState)
		? "online"
		: (state == MTP::ConnectingState)
		? "connecting"
		: "waiting";
	if (lastAccount == account.get() && lastState == name) {
		return;
	}
	lastAccount = account.get();
	lastState = name;
	auto data = EventData();
	data.text("state", QString::fromLatin1(name));
	if (account->sessionExists()) {
		data.peer("account", account->session().userPeerId());
	}
	Notify(Signal::Connection, std::move(data));
}

bool FilterStoryView(PeerId peer, StoryId story) {
	if (BypassDepth > 0 || !Ready(Signal::StoryView)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", peer).number("id", story);
	return Cancelled(Signal::StoryView, std::move(data));
}

bool FilterChatRead(not_null<History*> history, MsgId till) {
	if (BypassDepth > 0 || !Ready(Signal::ChatRead)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", history->peer->id).number("max_id", till.bare);
	return Cancelled(Signal::ChatRead, std::move(data));
}

bool FilterArchive(not_null<History*> history, bool archived) {
	if (BypassDepth > 0 || !Ready(Signal::DialogArchive)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", history->peer->id).flag("archived", archived);
	return Cancelled(Signal::DialogArchive, std::move(data));
}

bool FilterMute(
		not_null<PeerData*> peer,
		MsgId topic,
		bool mute,
		bool forever,
		int period) {
	if (BypassDepth > 0 || !Ready(Signal::DialogMute)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", peer->id)
		.number("topic", topic.bare)
		.flag("mute", mute)
		.flag("forever", forever)
		.number("period", period);
	return Cancelled(Signal::DialogMute, std::move(data));
}

bool FilterPin(
		not_null<PeerData*> peer,
		MsgId topic,
		bool pinned,
		FilterId filter) {
	if (BypassDepth > 0 || !Ready(Signal::DialogPin)) {
		return false;
	}
	auto data = EventData();
	data.peer("peer", peer->id)
		.number("topic", topic.bare)
		.flag("pinned", pinned)
		.number("folder", filter);
	return Cancelled(Signal::DialogPin, std::move(data));
}

void NotifyPlayerTrack(
		not_null<DocumentData*> document,
		FullMsgId context,
		bool voice) {
	if (!Ready(Signal::PlayerTrack)) {
		return;
	}
	const auto song = document->song();
	const auto title = (song && !song->title.isEmpty())
		? song->title
		: document->filename();
	auto data = EventData();
	data.text("title", title)
		.text("performer", song ? song->performer : QString())
		.number("duration", document->duration() / 1000)
		.flag("voice", voice)
		.number("document", int64(document->id));
	if (context.peer) {
		data.peer("peer", context.peer).number("message", context.msg.bare);
	}
	Notify(Signal::PlayerTrack, std::move(data));
}

void NotifyWindow(const char *state) {
	if (!Ready(Signal::Window)) {
		return;
	}
	static auto last = (const char*)nullptr;
	if (last && !strcmp(last, state)) {
		return;
	}
	last = state;
	auto data = EventData();
	data.text("state", QString::fromLatin1(state));
	Notify(Signal::Window, std::move(data));
}

void NotifyDownload(
		not_null<HistoryItem*> item,
		DocumentData *document,
		const QString &path,
		int64 size) {
	if (!Ready(Signal::DownloadDone)) {
		return;
	}
	auto data = MessageRecord(item);
	data.text("name", document
			? document->filename()
			: QFileInfo(path).fileName())
		.text("mime", document ? document->mimeString() : u"image/jpeg"_q)
		.number("size", size)
		.text("path", path);
	Notify(Signal::DownloadDone, std::move(data));
}

void NotifyNewAuthorization(const MTPDupdateNewAuthorization &data) {
	if (!Ready(Signal::AuthNew)) {
		return;
	}
	auto event = EventData();
	event.text("device", qs(data.vdevice().value_or_empty()))
		.text("location", qs(data.vlocation().value_or_empty()))
		.number("date", data.vdate().value_or_empty())
		.flag("unconfirmed", data.is_unconfirmed());
	Notify(Signal::AuthNew, std::move(event));
}

void NotifyContact(not_null<UserData*> user, bool contact) {
	if (!Ready(Signal::Contact)) {
		return;
	}
	auto data = EventData();
	data.peer("peer", user->id).flag("is_contact", contact);
	Post(Signal::Contact, std::move(data));
}

void NotifyBlock(not_null<PeerData*> peer, bool blocked) {
	if (!Ready(Signal::Block)) {
		return;
	}
	auto data = EventData();
	data.peer("peer", peer->id).flag("blocked", blocked);
	Post(Signal::Block, std::move(data));
}

void NotifyChatMember(not_null<ChannelData*> channel, bool joined) {
	if (!Ready(Signal::ChatMember)) {
		return;
	}
	auto data = EventData();
	data.peer("peer", channel->id).flag("joined", joined);
	Post(Signal::ChatMember, std::move(data));
}

void NotifyUpload(
		const char *phase,
		FullMsgId itemId,
		int64 sent,
		int64 total,
		const QString &name) {
	if (!Ready(Signal::Upload)) {
		return;
	}
	static auto last = base::flat_map<FullMsgId, crl::time>();
	const auto progress = !strcmp(phase, "progress");
	if (progress) {
		const auto now = crl::now();
		const auto i = last.find(itemId);
		if (i != end(last) && now - i->second < kUploadProgressDelay) {
			return;
		}
		last[itemId] = now;
	} else {
		last.remove(itemId);
	}
	auto data = EventData();
	data.text("phase", QString::fromLatin1(phase))
		.peer("peer", itemId.peer)
		.number("id", itemId.msg.bare)
		.number("sent", sent)
		.number("total", total)
		.text("name", name);
	Notify(Signal::Upload, std::move(data));
}

} // namespace Plugins
