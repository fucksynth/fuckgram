/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

#include "plugins/plugins_hooks.h"
#include "plugins/runtime/flua_package.h"

#include <iterator>

namespace Plugins::Flua {

// The plugin.on() names of Plugins::Signal, in the order of the enum.
struct SignalInfo {
	Signal signal = Signal::Count;
	const char *name = "";
	const char *permission = nullptr; // nullptr: none needed
	bool filter = false; // the handler's answer is used
	const char *modifies = nullptr; // a returned string replaces this field
};

inline constexpr SignalInfo kSignals[] = {
	{ Signal::MessageEdit, "message.edit", kPermMessagesRead },
	{ Signal::MessageDelete, "message.delete", kPermMessagesRead },
	{ Signal::MediaSend, "media.send", kPermMessagesSend, true },
	{ Signal::InlineSend, "inline.send", kPermMessagesSend, true },
	{ Signal::MessageForward, "message.forward", kPermMessagesSend, true },
	{ Signal::ReactionNew, "reaction.new", kPermMessagesRead },
	{ Signal::MessageRead, "message.read", kPermMessagesRead },
	{ Signal::Typing, "typing", kPermChatsRead },
	{ Signal::CallIncoming, "call.incoming", kPermActions, true },
	{ Signal::CallState, "call.state", kPermActions },
	{
		Signal::MessageDeleteRequest,
		"message.delete.request",
		kPermActions,
		true,
	},
	{
		Signal::MessageEditSend,
		"message.edit.send",
		kPermMessagesSend,
		true,
		"text",
	},
	{ Signal::MessageSent, "message.sent", kPermMessagesSend },
	{ Signal::MessageFailed, "message.failed", kPermMessagesSend },
	{ Signal::BotButton, "bot.button", kPermActions, true },
	{ Signal::ComposeChange, "compose.change", kPermCompose },
	{ Signal::ComposePaste, "compose.paste", kPermCompose, true, "text" },
	{ Signal::InlineQuery, "inline.query", kPermMessagesSend, true, "query" },
	{ Signal::LinkPreview, "link.preview", kPermLinks, true },
	{ Signal::PollVote, "poll.vote", kPermActions, true },
	{ Signal::Record, "record", kPermActions },
	{ Signal::AccountSwitch, "account.switch", kPermChatsRead },
	{ Signal::AccountLogin, "account.login", kPermChatsRead },
	{ Signal::AccountLogout, "account.logout", kPermChatsRead },
	{ Signal::Connection, "connection", nullptr },
	{ Signal::StoryView, "story.view", kPermActions, true },
	{ Signal::ChatRead, "chat.read", kPermActions, true },
	{ Signal::DialogArchive, "dialog.archive", kPermActions, true },
	{ Signal::DialogMute, "dialog.mute", kPermActions, true },
	{ Signal::DialogPin, "dialog.pin", kPermActions, true },
	{ Signal::PlayerTrack, "player.track", kPermPlayer },
	{ Signal::Theme, "theme", nullptr },
	{ Signal::Window, "window", nullptr },
	{ Signal::DownloadDone, "download.done", kPermMessagesRead },
	{ Signal::AuthNew, "auth.new", kPermMessagesRead },
	{ Signal::UserStatus, "user.status", kPermChatsRead },
	{ Signal::Contact, "contact", kPermChatsRead },
	{ Signal::Block, "block", kPermChatsRead },
	{ Signal::ChatMember, "chat.member", kPermChatsRead },
	{ Signal::Upload, "upload", kPermMessagesSend },
};

[[nodiscard]] constexpr bool SignalsInOrder() {
	if (std::size(kSignals) != size_t(Signal::Count)) {
		return false;
	}
	for (auto i = size_t(0); i != std::size(kSignals); ++i) {
		if (kSignals[i].signal != Signal(i)) {
			return false;
		}
	}
	return true;
}
static_assert(SignalsInOrder(), "kSignals must follow Plugins::Signal");

[[nodiscard]] inline const SignalInfo &InfoOf(Signal signal) {
	return kSignals[size_t(signal)];
}

} // namespace Plugins::Flua
