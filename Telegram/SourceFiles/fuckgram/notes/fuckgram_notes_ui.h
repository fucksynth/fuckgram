/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

class PeerData;

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

namespace Window {
class SessionController;
} // namespace Window

namespace Fuckgram::Notes {

// Our phrases are not in the cloud language packs, the Russian ones
// are applied here. Cheap, called before the phrases are used.
void EnsureTranslations();

// A box to add, edit or delete the note about this peer.
void ShowEditBox(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

// Asks before deleting the note.
void ShowDeleteBox(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

// "Add note" or "Edit note" for the chat list and chat menus.
void FillPeerMenu(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer,
	const Ui::Menu::MenuCallback &addAction);

// The status line in the chat header with the first line of the note
// appended, if there is one. Safe to call on an already decorated text.
[[nodiscard]] QString DecorateStatus(
	not_null<PeerData*> peer,
	QString status);

// The label of the note row in the profile.
[[nodiscard]] rpl::producer<QString> LabelValue();

} // namespace Fuckgram::Notes

// Opens the note editor, for the command palette and other entry points.
void FuckgramEditNote(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
