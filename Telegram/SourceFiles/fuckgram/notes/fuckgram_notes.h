/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Fuckgram::Notes {

// Private notes about people and chats. They are kept only on this
// computer, one file per account (tdata/fuckgram/notes_<account>.json),
// and are never sent anywhere.

inline constexpr auto kMaxLength = 1000;

struct Note {
	QString text;
	TimeId updated = 0;
};

[[nodiscard]] std::optional<Note> Find(not_null<PeerData*> peer);
[[nodiscard]] QString Text(not_null<PeerData*> peer);
[[nodiscard]] bool Has(not_null<PeerData*> peer);

// The current text first, then every change of it.
[[nodiscard]] rpl::producer<QString> TextValue(not_null<PeerData*> peer);

// Ids of peers whose notes changed in this account.
[[nodiscard]] rpl::producer<PeerId> Changes(
	not_null<Main::Session*> session);

// An empty text removes the note.
void Set(not_null<PeerData*> peer, const QString &text);
void Remove(not_null<PeerData*> peer);

} // namespace Fuckgram::Notes
