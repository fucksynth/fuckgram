/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Fuckgram {

// Opens the search across all saved deleted messages and edit revisions
// of the current account. If chat is given, an "only in this chat" filter
// is offered for it.
void ShowSavedSearch(
	not_null<Window::SessionController*> controller,
	PeerData *chat = nullptr);

} // namespace Fuckgram

// Same as above, uses the currently opened chat for the chat filter.
void FuckgramShowSavedSearch(
	not_null<Window::SessionController*> controller);
