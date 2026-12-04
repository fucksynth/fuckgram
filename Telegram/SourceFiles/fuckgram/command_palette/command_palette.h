/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

class QKeyEvent;

namespace rpl {
class lifetime;
} // namespace rpl

namespace style {
namespace internal {
class Icon;
} // namespace internal
using icon = internal::Icon;
} // namespace style

namespace Window {
class SessionController;
} // namespace Window

namespace Fuckgram::CommandPalette {

// The command palette: Ctrl+K (or Ctrl+Shift+K) opens a search over
// everything registered here, plugin commands, accounts and chats.
//
// Any feature can add its own commands:
//
//	Fuckgram::CommandPalette::Register({
//		.id = u"notes.open"_q,
//		.title = [] { return tr::fg_note_label(tr::now); },
//		.keywords = { u"notes"_q, u"заметки"_q },
//		.icon = &st::menuIconEdit,
//		.callback = [](not_null<Window::SessionController*> controller) {
//			...
//		},
//	});
//
// Titles are taken every time the palette opens, so a translated title
// follows the interface language. Keywords are matched as well; put both
// English and Russian words there, the title is only in one language.

struct Command {
	QString id; // unique, a second Register() with it replaces the command
	Fn<QString()> title;
	QStringList keywords;
	const style::icon *icon = nullptr; // a menu icon, st::menuIcon*
	Fn<void(not_null<Window::SessionController*>)> callback;

	// Optional: the command is listed only while this returns true.
	Fn<bool(not_null<Window::SessionController*>)> available;

	// Optional: makes the command a switch, the row shows "on" / "off".
	Fn<bool(not_null<Window::SessionController*>)> toggled;
};

void Register(Command command);
void Unregister(const QString &id);

// The registered commands in the order they were added.
[[nodiscard]] const std::vector<Command> &Commands();

// Adds the built-in commands and starts listening to the shortcut.
// Called once by Core::Application when it starts.
void Start(rpl::lifetime &lifetime);

// Opens the palette in the window, or closes it if it is already open.
void Toggle(not_null<Window::SessionController*> controller);

// Ctrl+K is also the "add link" key of text fields. Inside a field the
// palette shortcut would clash with the field's own one, so the
// application passes key events here first:
// - FilterShortcutOverride() lets a focused text field get Ctrl+K as a
//   plain key press (accepts the event);
// - FilterKeyPress() opens the palette from that key press, unless the
//   field has formatting and text is selected or the cursor is inside a
//   link: then Ctrl+K edits the link as before. Returns true if the key
//   was used.
void FilterShortcutOverride(not_null<QKeyEvent*> e);
[[nodiscard]] bool FilterKeyPress(not_null<QKeyEvent*> e);

// Russian texts of the palette's own phrases.
void EnsureTranslations();

} // namespace Fuckgram::CommandPalette
