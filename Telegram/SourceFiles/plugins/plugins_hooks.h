/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

#include "base/basic_types.h"
#include "data/data_msg_id.h"
#include "data/data_types.h"
#include "settings/settings_type.h"
#include "ui/text/text_entity.h"

#include <optional>

class History;
class HistoryItem;
class PeerData;
class UserData;
class ChannelData;
class DocumentData;
class QWidget;
struct HistoryMessageMarkupButton;

namespace Main {
class Account;
class Session;
} // namespace Main

namespace InlineBots {
class Result;
} // namespace InlineBots

namespace Window {
class SessionController;
} // namespace Window

namespace MTP {
class Instance;
} // namespace MTP

namespace Ui {
class PopupMenu;
class VerticalLayout;
} // namespace Ui

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

// The only surface between the client and the plugin runtime.
//
// Every call from client code into this header is marked with
// "// PLUGIN-HOOK: <name>", tools/check_plugin_hooks.py verifies after a
// merge of a new AyuGram / Telegram Desktop version that none got lost.
//
// All functions are main-thread only. Without an attached runtime, or
// with a hook nobody subscribed to, every call is a single bit test.
namespace Plugins {

enum class Hook : uint32 {
	SendText,     // filter: cancel / modify outgoing text
	SendMedia,    // filter: cancel outgoing files
	NewMessage,   // event: a new message was added to a chat
	OpenUrl,      // filter: external link or tg:// link
	AppState,     // event: started / stopping / active / inactive
	Screen,       // event: chat list, chat or profile shown
	PeerMenu,     // ui: items in the chat and profile "..." menus
	ClientEvent,  // filter: cancel a user action (reply, reaction, call...)
	MessageMenu,  // ui: items in the message context menu
	DisplayText,  // filter: replace shown text (message, chat name...)
	MainMenu,     // ui: items in the main (drawer) menu
	Update,       // filter: drop an incoming update from the server
	ProfileRows,  // ui: extra rows in the profile info block
	Request,      // filter: cancel / replace an outgoing MTProto request
	Response,     // filter: replace a response to a request
	Updates,      // filter: drop / replace a raw incoming updates container
	SendMenu,     // ui: items in the menu of the send button
	SettingsSection, // ui: rows at the end of a settings section
	Commands,     // ui: commands in the command palette

	Count,
};

enum class Verdict {
	Default,
	Cancel,
	Modify,
};

// Events with a generic payload. Each has its own bit, see Has(Signal);
// the runtime turns EventData into a Lua table. The order matches the
// table of names in plugins/runtime/flua_signals.h.
enum class Signal : uint32 {
	MessageEdit,          // a message was edited (by anyone)
	MessageDelete,        // messages were deleted on the server
	MediaSend,            // filter: a sticker, gif, photo or dice is sent
	InlineSend,           // filter: an inline bot result is sent
	MessageForward,       // filter: messages are forwarded
	ReactionNew,          // someone reacted to your message
	MessageRead,          // your messages were read
	Typing,               // someone types (records, uploads...)
	CallIncoming,         // filter: an incoming call rings
	CallState,            // the state of a call changed
	MessageDeleteRequest, // filter: the user deletes messages
	MessageEditSend,      // filter: an edit is sent, may change its text
	MessageSent,          // an outgoing message got its real id
	MessageFailed,        // an outgoing message could not be sent
	BotButton,            // filter: an inline / reply button is pressed
	ComposeChange,        // the text being typed changed (debounced)
	ComposePaste,         // filter: something is pasted into the field
	InlineQuery,          // filter: an inline bot query, may replace it
	LinkPreview,          // filter: a link preview is requested
	PollVote,             // filter: a vote in a poll
	Record,               // a voice / round message recording
	AccountSwitch,        // another account became active
	AccountLogin,         // an account session was created
	AccountLogout,        // an account logged out
	Connection,           // the connection state of the active account
	StoryView,            // filter: a story is marked as viewed
	ChatRead,             // filter: messages of a chat are marked as read
	DialogArchive,        // filter: a chat is archived / unarchived
	DialogMute,           // filter: notifications of a chat change
	DialogPin,            // filter: a chat is pinned / unpinned
	PlayerTrack,          // the player switched to another track
	Theme,                // the palette changed (debounced)
	Window,               // the main window is minimized, restored...
	DownloadDone,         // a file finished downloading
	AuthNew,              // a new login to your account
	UserStatus,           // online status of a user changed
	Contact,              // a user was added to / removed from contacts
	Block,                // a user or chat was blocked / unblocked
	ChatMember,           // you joined / left a channel or supergroup
	Upload,               // progress of a file upload

	Count,
};

struct EventData;

// A field of EventData: one of the values, by `type`.
struct EventField {
	enum class Type : uchar {
		Bool,
		Int,
		String,
		Bytes,
		Peer,    // written as a Bot API chat id
		Message, // the message table, as in message.new
		Ints,
		Strings,
		Records, // a list of tables
	};
	const char *key = "";
	Type type = Type::Int;
	int64 number = 0; // Bool, Int
	PeerId peer = 0;
	HistoryItem *item = nullptr;
	QString string;
	QByteArray bytes;
	std::vector<int64> numbers;
	std::vector<QString> strings;
	std::vector<EventData> records;
};

// Keys must be string literals: they are kept as pointers.
struct EventData {
	std::vector<EventField> fields;

	EventData &flag(const char *key, bool value);
	EventData &number(const char *key, int64 value);
	EventData &text(const char *key, const QString &value); // replaces
	EventData &bytes(const char *key, const QByteArray &value);
	EventData &peer(const char *key, PeerId value);
	EventData &message(const char *key, not_null<HistoryItem*> item);
	EventData &numbers(const char *key, std::vector<int64> values);
	EventData &texts(const char *key, std::vector<QString> values);
	EventData &records(const char *key, std::vector<EventData> values);

	[[nodiscard]] const EventField *find(const char *key) const;
};

struct EventResult {
	Verdict verdict = Verdict::Default;
	QString text; // Modify: the string a plugin returned
};

struct SendTextRequest {
	not_null<History*> history;
	TextWithTags text;
	MsgId replyTo = 0;
	TimeId scheduled = 0;
	bool silent = false;
};

struct SendTextResult {
	Verdict verdict = Verdict::Default;
	TextWithTags text; // used when verdict == Verdict::Modify
};

struct SendMediaRequest {
	not_null<History*> history;
	QStringList paths;
	QString caption;
};

enum class AppState {
	Started,
	Stopping,
	Active,
	Inactive,
};

enum class Screen {
	ChatList,
	Chat,
	Profile,
};

enum class PeerMenuPlace {
	Chat,
	Profile,
};

struct MenuItem {
	QString text;
	Fn<void()> handler;
	const style::icon *icon = nullptr; // the plugins icon if not set
};

// A command of a plugin in the command palette (Ctrl+K).
struct PaletteCommand {
	QString id; // unique inside the plugin, may be empty
	QString text;
	QString plugin; // the name of the plugin, shown under the text
	QStringList keywords;
	Fn<void()> handler;
	const style::icon *icon = nullptr; // the plugins icon if not set
};

enum class ClientEvent {
	Reply,        // the user starts replying to a message
	Reaction,     // the user sets or removes a reaction
	Call,         // an outgoing call is about to start
	Transcribe,   // voice / video message transcription requested
	Notification, // a notification is about to be shown
	PlayerNext,     // the music player goes to the next track
	PlayerPrevious, // the music player goes to the previous track
	PlayerStop,     // the music player is closed
	PlayMedia,      // an audio, voice or round video message starts playing
	OpenFile,       // a downloaded file is opened (also .flua packages)
	SelectMessage,  // a message gets selected
	MessageMenu,    // a message context menu is about to open
	AvatarClick,    // the chat header (avatar / name) is clicked
};

struct ClientEventArgs {
	ClientEvent event = ClientEvent::Reply;
	HistoryItem *item = nullptr;
	PeerData *peer = nullptr;
	QString emoji;            // Reaction: the emoji, empty for a custom one
	uint64 customEmojiId = 0; // Reaction: custom emoji document id
	bool remove = false;      // Reaction: the chosen reaction is toggled off
	bool video = false;       // Call: a video call
	bool reaction = false;    // Notification: about a reaction, not a message
	QString path;             // OpenFile: local path of the file
};

// Raw MTProto data. `body` is a complete TL object starting with its
// constructor id, the runtime decodes / encodes it with the TL schema.
struct RawRequest {
	not_null<MTP::Instance*> instance; // one per account
	mtpRequestId requestId = 0;
	int32 dcId = 0;      // ShiftedDcId, 0 for the main dc
	mtpTypeId type = 0;  // constructor of the request, e.g. messages.setTyping
	const mtpBuffer &body;
};

struct RawResult {
	Verdict verdict = Verdict::Default;
	mtpBuffer body; // Modify: the new TL object
};

struct ProfileRow {
	QString label;
	QString value; // also what "Copy" in the row's context menu copies
};

enum class DisplayTextPlace {
	Message,      // message text in a chat (display only, not sent)
	ChatListName, // chat name in the chat list
	ChatTitle,    // chat name in the chat header
	ChatSubtitle, // status line in the chat header
	CopiedText,   // text put to the clipboard by "Copy text"
};

// Implemented by the plugin runtime.
class Sink {
public:
	virtual ~Sink() = default;

	virtual SendTextResult sendText(const SendTextRequest &) {
		return {};
	}
	// true cancels sending.
	virtual bool sendMedia(const SendMediaRequest &) {
		return false;
	}
	// `service`: the constructor of the action of a service message.
	virtual void newMessage(not_null<HistoryItem*>, mtpTypeId) {
	}
	// true means the plugin handled the link and the client must not.
	// local == true for tg:// links.
	virtual bool openUrl(const QString &, bool) {
		return false;
	}
	virtual void appState(AppState) {
	}
	// `topic`: the root of the open forum topic, 0 for none.
	virtual void screen(Screen, PeerData*, MsgId) {
	}
	virtual void peerMenu(
			PeerMenuPlace,
			not_null<PeerData*>,
			std::vector<MenuItem> &) {
	}
	// true cancels the action.
	virtual bool clientEvent(const ClientEventArgs &) {
		return false;
	}
	virtual void messageMenu(
			not_null<HistoryItem*>,
			std::vector<MenuItem> &) {
	}
	// A value replaces the text that is shown, std::nullopt keeps it.
	virtual std::optional<QString> displayText(
			DisplayTextPlace,
			PeerData*,
			HistoryItem*,
			const QString &) {
		return std::nullopt;
	}
	virtual void mainMenu(std::vector<MenuItem> &) {
	}
	// `peer`: the chat of the send button, nullptr if not known.
	virtual void sendMenu(PeerData*, std::vector<MenuItem> &) {
	}
	// Rows of plugins at the end of a settings section; `section` is a
	// name from SettingsSectionName() or "plugins".
	virtual void settingsSection(
			const QString &,
			not_null<Ui::VerticalLayout*>,
			not_null<Window::SessionController*>) {
	}
	virtual void paletteCommands(std::vector<PaletteCommand> &) {
	}
	// true drops the update: it is not applied by the client. Its pts
	// is already counted, so the update state stays consistent.
	virtual bool update(not_null<Main::Session*>, const MTPUpdate &) {
		return false;
	}
	virtual void profileRows(
			not_null<PeerData*>,
			std::vector<ProfileRow> &) {
	}
	// Cancel: the request is not sent and its caller gets the error
	// CLIENT_PLUGIN_CANCELLED, so nothing waits for an answer forever.
	// Modify: the request is sent with the new body.
	virtual RawResult request(const RawRequest &) {
		return {};
	}
	// A value replaces the server reply (also an rpc_error) before the
	// caller sees it. Requests are matched by requestId from request().
	virtual std::optional<mtpBuffer> response(
			not_null<MTP::Instance*>,
			mtpRequestId,
			const mtpBuffer &) {
		return std::nullopt;
	}
	// Cancel drops the whole container, Modify replaces it. Dropping
	// updates that carry pts makes the client fetch them again with
	// getDifference, prefer Modify.
	virtual RawResult updates(
			not_null<MTP::Instance*>,
			const mtpBuffer &) {
		return {};
	}
	// Generic events, see Signal.
	virtual void notify(Signal, const EventData &) {
	}
	// Cancel / Modify for the filter signals, Default keeps it as is.
	virtual EventResult filter(Signal, const EventData &) {
		return {};
	}
	// The runtime's own UI: list of plugins, install, settings.
	virtual bool hasPluginManager() {
		return false;
	}
	virtual void openPluginManager(Window::SessionController*) {
	}
};

// The runtime attaches itself and says which hooks it needs.
void SetSink(Sink *sink); // nullptr detaches and disables every hook
void SetEnabled(Hook hook, bool enabled);
void SetEnabled(Signal signal, bool enabled);

// While alive, the send hooks are skipped. The runtime wraps its own
// sends with it, so a plugin never receives its own messages back.
class BypassScope final {
public:
	BypassScope();
	~BypassScope();

	BypassScope(const BypassScope &) = delete;
	BypassScope &operator=(const BypassScope &) = delete;

};

namespace details {
extern uint64 EnabledMask;
extern uint64 SignalMask;
} // namespace details

[[nodiscard]] inline bool Has(Hook hook) {
	return (details::EnabledMask & (uint64(1) << uint32(hook))) != 0;
}

[[nodiscard]] inline bool Has(Signal signal) {
	return (details::SignalMask & (uint64(1) << uint32(signal))) != 0;
}

// Safe to call unconditionally: they return the default answer when no
// runtime is attached or the hook is disabled.
[[nodiscard]] SendTextResult FilterSendText(SendTextRequest &&request);
[[nodiscard]] bool SendMedia(SendMediaRequest &&request);
void NewMessage(not_null<HistoryItem*> item, mtpTypeId service = 0);
[[nodiscard]] bool OpenUrl(const QString &url, bool local);
void NotifyAppState(AppState state);
void NotifyScreen(Screen screen, PeerData *peer, MsgId topic = 0);

// Adds the plugin items: a "Plugins" submenu in the chat menu, plain
// items in the profile menu.
void FillPeerMenu(
	PeerMenuPlace place,
	not_null<PeerData*> peer,
	const Ui::Menu::MenuCallback &addAction);

// true means a plugin cancelled the action.
[[nodiscard]] bool InterceptClientEvent(ClientEventArgs &&args);

// Adds the plugin items to a message context menu.
void FillMessageMenu(not_null<Ui::PopupMenu*> menu, HistoryItem *item);

// Text to show instead of `text`, std::nullopt keeps the original.
// Applied where the client rebuilds the text, not on every repaint.
[[nodiscard]] std::optional<QString> DisplayText(
	DisplayTextPlace place,
	PeerData *peer,
	HistoryItem *item,
	const QString &text);

// Bumped by RefreshDisplayText(); places that cache a hooked text add it
// to their own version so the cache is rebuilt.
[[nodiscard]] int DisplayGeneration();

// For the runtime: its display rules changed, rebuild what is shown.
// Messages of loaded chats are re-laid out now, chat names and headers
// on their next repaint.
void RefreshDisplayText();

// Items for the main (drawer) menu.
[[nodiscard]] std::vector<MenuItem> MainMenuItems();

// Adds the plugin items to the menu of the send button.
void FillSendMenu(not_null<Ui::PopupMenu*> menu, PeerData *peer);

// Commands of plugins for the command palette.
[[nodiscard]] std::vector<PaletteCommand> PaletteCommands();

// "main", "chats", "privacy", "fuckgram"...: how plugins name a settings
// section, empty for sections they can't add rows to.
[[nodiscard]] QString SettingsSectionName(const Settings::Type &type);

// Adds rows of plugins at the end of a settings section.
void FillSettingsSection(
	const Settings::Type &type,
	not_null<Ui::VerticalLayout*> container,
	not_null<Window::SessionController*> controller);
void FillSettingsSection(
	const QString &section,
	not_null<Ui::VerticalLayout*> container,
	not_null<Window::SessionController*> controller);

// Message input fields register themselves; the runtime reads and
// replaces the text of the current one (focused, else visible).
// `changes` fires on every edit of the text: compose.change listens to it.
void RegisterComposeField(
	not_null<QWidget*> widget,
	Fn<TextWithTags()> get,
	Fn<void(const TextWithTags&)> set,
	rpl::producer<> changes);
[[nodiscard]] std::optional<TextWithTags> ComposeText();
bool SetComposeText(const TextWithTags &text);

// true means a plugin dropped the update.
[[nodiscard]] bool FilterUpdate(
	not_null<Main::Session*> session,
	const MTPUpdate &update);

[[nodiscard]] std::vector<ProfileRow> ProfileRows(not_null<PeerData*> peer);

// MTProto filters. They run only on the main thread; a call from any
// other thread gets the default answer.
[[nodiscard]] RawResult FilterRequest(const RawRequest &request);
[[nodiscard]] std::optional<mtpBuffer> FilterResponse(
	not_null<MTP::Instance*> instance,
	mtpRequestId requestId,
	const mtpBuffer &reply);
[[nodiscard]] RawResult FilterUpdates(
	not_null<MTP::Instance*> instance,
	const mtpBuffer &updates);

// The "Plugins" entry in Settings is shown only with a runtime that has
// its own manager UI.
[[nodiscard]] bool HasPluginManager();
void OpenPluginManager(Window::SessionController *controller);

// Plugin overlays live in the window body. The body gets a new main or
// intro widget when the account changes; it must not cover them.
inline constexpr auto kOverlayObjectName = "fuckgram_plugin_overlay";
void RaiseOverlays(not_null<QWidget*> body);

// Generic events. Both skip the call when nobody listens; Filter() also
// skips it inside a BypassScope, so a plugin's own actions come through.
void Notify(Signal signal, EventData &&data);
[[nodiscard]] EventResult Filter(Signal signal, EventData &&data);

// The places in the client, each a thin wrapper over Notify / Filter.
// "bool Filter*" functions return true when a plugin cancelled.
void NotifyMessageEdit(not_null<HistoryItem*> item, const QString &oldText);
// `channel`: the channel of the ids, 0 for private chats and groups.
void NotifyMessagesDeleted(
	not_null<Main::Session*> session,
	PeerId channel,
	const QVector<MTPint> &ids);
// `dice`: the emoji of a dice; otherwise one of document / photo.
[[nodiscard]] bool FilterMediaSend(
	not_null<History*> history,
	DocumentData *document,
	bool photo,
	const QString &dice);
[[nodiscard]] bool FilterInlineSend(
	not_null<History*> history,
	not_null<UserData*> bot,
	not_null<InlineBots::Result*> result);
[[nodiscard]] bool FilterForward(
	not_null<History*> to,
	const HistoryItemsList &items,
	bool dropAuthor,
	bool dropCaptions);

// Reactors of a message before an update, to tell the new ones after it.
using ReactorsSnapshot = std::vector<std::pair<PeerId, QString>>;
[[nodiscard]] std::optional<ReactorsSnapshot> SnapshotReactors(
	not_null<HistoryItem*> item);
void NotifyReactions(
	not_null<HistoryItem*> item,
	const ReactorsSnapshot &was);

void NotifyOutboxRead(not_null<History*> history, MsgId till);
void NotifyTyping(
	not_null<History*> history,
	MsgId topic,
	not_null<PeerData*> from,
	const MTPSendMessageAction &action);
[[nodiscard]] bool FilterCallIncoming(not_null<UserData*> user, bool video);
void NotifyCallState(
	not_null<UserData*> user,
	const char *state,
	bool incoming,
	bool video,
	crl::time duration);
[[nodiscard]] bool FilterDeleteRequest(
	const MessageIdsList &ids,
	bool revoke);
// Modify: the text to send instead.
[[nodiscard]] EventResult FilterEditSend(
	not_null<HistoryItem*> item,
	const QString &text);
void NotifyMessageSent(not_null<HistoryItem*> item, MsgId localId);
void NotifyMessageFailed(not_null<HistoryItem*> item);
[[nodiscard]] bool FilterBotButton(
	not_null<HistoryItem*> item,
	const HistoryMessageMarkupButton &button);
// Modify: the text to insert instead.
[[nodiscard]] EventResult FilterComposePaste(
	const QString &text,
	bool hasImage,
	const QStringList &urls);
// Modify: the query to send instead.
[[nodiscard]] EventResult FilterInlineQuery(
	not_null<UserData*> bot,
	not_null<PeerData*> peer,
	const QString &query,
	const QString &offset);
[[nodiscard]] bool FilterLinkPreview(const QString &url);
[[nodiscard]] bool FilterPollVote(
	not_null<HistoryItem*> item,
	const std::vector<QByteArray> &options);
// `phase`: "start", "pause", "cancel" or "send".
void NotifyRecord(const char *phase, bool round, crl::time duration);
void NotifyAccount(Signal signal, not_null<Main::Account*> account);
void NotifyConnection(not_null<Main::Account*> account, int32 state);
[[nodiscard]] bool FilterStoryView(PeerId peer, StoryId story);
[[nodiscard]] bool FilterChatRead(not_null<History*> history, MsgId till);
[[nodiscard]] bool FilterArchive(not_null<History*> history, bool archived);
// `period`: seconds for a mute, 0 with `forever` or for an unmute.
[[nodiscard]] bool FilterMute(
	not_null<PeerData*> peer,
	MsgId topic,
	bool mute,
	bool forever,
	int period);
[[nodiscard]] bool FilterPin(
	not_null<PeerData*> peer,
	MsgId topic,
	bool pinned,
	FilterId filter);
void NotifyPlayerTrack(
	not_null<DocumentData*> document,
	FullMsgId context,
	bool voice);
// `state`: "minimized", "maximized", "normal", "fullscreen", "tray",
// "shown". Repeats of the same state are dropped.
void NotifyWindow(const char *state);
void NotifyDownload(
	not_null<HistoryItem*> item,
	DocumentData *document,
	const QString &path,
	int64 size);
void NotifyNewAuthorization(const MTPDupdateNewAuthorization &data);
// Changes of known values only, not the first load. Delivered on the
// next event loop turn.
void NotifyContact(not_null<UserData*> user, bool contact);
void NotifyBlock(not_null<PeerData*> peer, bool blocked);
void NotifyChatMember(not_null<ChannelData*> channel, bool joined);
// `phase`: "progress" (at most twice a second per file), "done", "fail".
void NotifyUpload(
	const char *phase,
	FullMsgId itemId,
	int64 sent,
	int64 total,
	const QString &name);

} // namespace Plugins
