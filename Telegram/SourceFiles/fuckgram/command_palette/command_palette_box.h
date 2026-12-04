/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

#include "base/object_ptr.h"

namespace Ui {
class BoxContent;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Fuckgram::CommandPalette {

// The palette itself: a search field over a list of commands, accounts,
// plugin commands and chats.
[[nodiscard]] object_ptr<Ui::BoxContent> MakeBox(
	not_null<Window::SessionController*> controller);

} // namespace Fuckgram::CommandPalette
