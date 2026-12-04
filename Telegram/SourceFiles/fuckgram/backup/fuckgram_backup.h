/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

namespace Window {
class SessionController;
} // namespace Window

// A backup is one .fgbackup file: the fuckgram settings, the plugin
// engine switches and the installed plugins with their packages, enabled
// state and (optionally) their settings. It goes to Saved Messages, so it
// is there on any computer the account is logged in on. Sessions, keys,
// messages and the deleted messages database are never included.

// Asks what to include and sends a fresh backup to Saved Messages.
void FuckgramBackupNow(not_null<Window::SessionController*> controller);

// Picks a .fgbackup file on disk and offers to restore it.
void FuckgramRestoreFromFile(
	not_null<Window::SessionController*> controller);

namespace Fuckgram::Backup {

// The name ends with .fgbackup.
[[nodiscard]] bool IsBackupFile(const QString &path);

// Reads the backup at `path` and shows what is inside, with checkboxes.
// Plugins are installed through the usual install box, one by one.
void OfferRestore(
	not_null<Window::SessionController*> controller,
	const QString &path);

} // namespace Fuckgram::Backup
