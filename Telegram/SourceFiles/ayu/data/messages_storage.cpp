// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/data/messages_storage.h"

#include "ayu/ayu_settings.h"
#include "ayu/data/ayu_database.h"
#include "ayu/utils/ayu_mapper.h"
#include "ayu/utils/telegram_helpers.h"
#include "api/api_text_entities.h"
#include "base/unixtime.h"
#include "data/data_document.h"
#include "data/data_forum_topic.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"

namespace AyuMessages {
namespace {

// How many saved deleted messages are put into one loaded slice at most.
constexpr auto kRestoreLimit = 500;

// Same bit as in AyuMapper::mapItemFlagsToMTPFlags().
constexpr auto kSavedFlagOut = 0x00000002;

// Kind of media the deleted message had, kept in documentType.
constexpr auto kDocumentTypeNone = 0;
constexpr auto kDocumentTypePhoto = 1;
constexpr auto kDocumentTypeSticker = 2;
constexpr auto kDocumentTypeFile = 3;

[[nodiscard]] int documentTypeFor(not_null<HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		return kDocumentTypeNone;
	} else if (media->photo()) {
		return kDocumentTypePhoto;
	} else if (const auto document = media->document()) {
		return document->sticker()
			? kDocumentTypeSticker
			: kDocumentTypeFile;
	}
	return kDocumentTypeNone;
}

[[nodiscard]] QString mediaPlaceholder(const AyuMessageBase &message) {
	switch (message.documentType) {
	case kDocumentTypePhoto: return tr::lng_in_dlg_photo(tr::now);
	case kDocumentTypeSticker: return tr::lng_in_dlg_sticker(tr::now);
	case kDocumentTypeFile: {
		const auto mime = QString::fromStdString(message.mimeType);
		if (mime.startsWith(u"video/"_q)) {
			return tr::lng_in_dlg_video(tr::now);
		} else if (mime.startsWith(u"audio/"_q)) {
			return tr::lng_in_dlg_audio_file(tr::now);
		}
		return tr::lng_in_dlg_file(tr::now);
	}
	}
	return QString();
}

[[nodiscard]] bool canRestoreInto(not_null<History*> history) {
	const auto peer = history->peer;
	return AyuSettings::getInstance().saveDeletedMessages()
		&& !peer->isSelf()
		&& !peer->isMonoforum();
}

[[nodiscard]] PeerId senderOf(
		not_null<History*> history,
		const AyuMessageBase &message,
		bool out) {
	const auto peer = history->peer;
	const auto &owner = history->owner();
	const auto bare = BareId(message.fromId);
	if (!bare) {
		return out ? history->session().userPeerId() : PeerId();
	} else if (bare == (peer->id.value & PeerId::kChatTypeMask)) {
		return peer->id;
	} else if (out) {
		return history->session().userPeerId();
	} else if (owner.userLoaded(UserId(bare))) {
		return peerFromUser(UserId(bare));
	} else if (owner.channelLoaded(ChannelId(bare))) {
		return peerFromChannel(ChannelId(bare));
	} else if (owner.chatLoaded(ChatId(bare))) {
		return peerFromChat(ChatId(bare));
	}
	// Senders are users in most cases.
	return peerFromUser(UserId(bare));
}

[[nodiscard]] MTPMessage prepareRestored(
		not_null<History*> history,
		const AyuMessageBase &message) {
	using Flag = MTPDmessage::Flag;

	const auto peer = history->peer;
	const auto session = &history->session();
	const auto selfBare = BareId(session->userId().bare);
	const auto out = (message.flags & kSavedFlagOut)
		|| (message.fromId && BareId(message.fromId) == selfBare);
	const auto from = senderOf(history, message, out);
	// Channel posts and anonymous admins have no separate sender.
	const auto withFrom = from && !(peer->isChannel() && from == peer->id);

	const auto text = savedMessageText(session, message);

	const auto author = QString::fromStdString(message.postAuthor);
	const auto topicRootId = MsgId(message.topicId);
	const auto inTopic = peer->isForum()
		&& (topicRootId.bare > Data::ForumTopic::kGeneralId);
	const auto reply = inTopic
		? MTPMessageReplyHeader(MTP_messageReplyHeader(
			MTP_flags(MTPDmessageReplyHeader::Flag::f_reply_to_msg_id
				| MTPDmessageReplyHeader::Flag::f_forum_topic),
			MTP_int(int(topicRootId.bare)),
			MTPPeer(), // reply_to_peer_id
			MTPMessageFwdHeader(), // reply_from
			MTPMessageMedia(), // reply_media
			MTPint(), // reply_to_top_id
			MTPstring(), // quote_text
			MTPVector<MTPMessageEntity>(), // quote_entities
			MTPint(), // quote_offset
			MTPint(), // todo_item_id
			MTPbytes(), // poll_option
			MTPVector<MTPRichText>())) // quote_rich
		: MTPMessageReplyHeader();
	const auto fromPeer = withFrom ? MTPPeer(peerToMTP(from)) : MTPPeer();

	const auto flags = Flag::f_entities
		| (out ? Flag::f_out : Flag())
		| (withFrom ? Flag::f_from_id : Flag())
		| (peer->isBroadcast() ? Flag::f_post : Flag())
		| (author.isEmpty() ? Flag() : Flag::f_post_author)
		| (inTopic ? Flag::f_reply_to : Flag());

	return MTP_message(
		MTP_flags(flags),
		MTP_int(message.messageId),
		fromPeer,
		MTPint(), // from_boosts_applied
		MTPstring(), // from_rank
		peerToMTP(peer->id),
		MTPPeer(), // saved_peer_id
		MTPMessageFwdHeader(),
		MTPlong(), // via_bot_id
		MTPlong(), // via_business_bot_id
		MTPPeer(), // guestchat_via_from
		reply,
		MTP_int(message.date),
		MTP_string(text.text),
		MTP_messageMediaEmpty(),
		MTPReplyMarkup(),
		Api::EntitiesToMTP(session, text.entities),
		MTPint(), // views
		MTPint(), // forwards
		MTPMessageReplies(),
		MTPint(), // edit_date
		MTP_string(author),
		MTPlong(), // grouped_id
		MTPMessageReactions(),
		MTPVector<MTPRestrictionReason>(),
		MTPint(), // ttl_period
		MTPint(), // quick_reply_shortcut_id
		MTPlong(), // effect
		MTPFactCheck(),
		MTPint(), // report_delivery_until_date
		MTPlong(), // paid_message_stars
		MTPSuggestedPost(),
		MTPint(), // schedule_repeat_period
		MTPstring(), // summary_from_language
		MTPRichMessage());
}

// Smallest and largest server message id in the slice.
[[nodiscard]] std::pair<MsgId, MsgId> serverIdsRange(
		const QVector<MTPMessage> &slice) {
	auto result = std::pair<MsgId, MsgId>();
	for (const auto &message : slice) {
		const auto id = IdFromMessage(message);
		if (!IsServerMsgId(id)) {
			continue;
		} else if (!result.first || id < result.first) {
			result.first = id;
		}
		if (id > result.second) {
			result.second = id;
		}
	}
	return result;
}

// Whether a slice with this newest id reaches the bottom of the history.
[[nodiscard]] bool reachesBottom(not_null<History*> history, MsgId newest) {
	auto last = MsgId();
	if (const auto item = history->lastServerMessage()) {
		last = item->id;
	}
	if (const auto item = history->lastMessage(); item && item->isRegular()) {
		last = std::max(last, item->id);
	}
	return last && (newest >= last);
}

} // namespace

TextWithEntities savedMessageText(
		not_null<Main::Session*> session,
		const AyuMessageBase &message) {
	auto text = TextWithEntities{ QString::fromStdString(message.text) };
	if (!message.textEntities.empty()) {
		const auto entities = AyuMapper::deserializeTextWithEntities(
			message.textEntities);
		text.entities = Api::EntitiesFromMTP(session, entities.v);
	}
	const auto placeholder = mediaPlaceholder(message);
	if (placeholder.isEmpty()) {
		return text;
	}
	// The media itself is not kept, show what it was.
	auto result = TextWithEntities{ u"["_q + placeholder + u"]"_q };
	result.entities.push_back(
		EntityInText(EntityType::Italic, 0, int(result.text.size())));
	if (!text.text.isEmpty()) {
		result.text.append(QChar('\n'));
		result.append(std::move(text));
	}
	return result;
}

template<typename DerivedMessage>
std::vector<AyuMessageBase> convertToBase(const std::vector<DerivedMessage> &messages) {
	std::vector<AyuMessageBase> based;
	based.reserve(messages.size());
	for (const auto &msg : messages) {
		based.push_back(static_cast<AyuMessageBase>(msg));
	}
	return based;
}

void map(not_null<HistoryItem*> item, AyuMessageBase &message) {
	const ID userId = item->history()->owner().session().userId().bare & PeerId::kChatTypeMask;

	message.userId = userId;
	message.dialogId = getDialogIdFromPeer(item->history()->peer);
	message.groupedId = item->groupId().raw();
	message.peerId = item->history()->peer->id.value & PeerId::kChatTypeMask;
	message.fromId = item->from()->id.value & PeerId::kChatTypeMask;
	if (item->topic()) {
		message.topicId = item->topicRootId().bare;
	} else {
		message.topicId = 0;
	}
	message.messageId = item->id.bare;
	message.date = item->date();
	message.flags = AyuMapper::mapItemFlagsToMTPFlags(item);

	if (const auto edited = item->Get<HistoryMessageEdited>()) {
		message.editDate = edited->date;
	} else {
		message.editDate = base::unixtime::now();
	}

	message.views = item->viewsCount();
	message.fwdFlags = 0;
	message.fwdFromId = 0;
	// message.fwdName
	message.fwdDate = 0;
	// message.fwdPostAuthor
	if (const auto msgsigned = item->Get<HistoryMessageSigned>()) {
		message.postAuthor = msgsigned->author.toStdString();
	}
	message.replyFlags = 0;
	message.replyMessageId = 0;
	message.replyPeerId = 0;
	message.replyTopId = 0;
	message.replyForumTopic = false;
	// message.replySerialized
	// message.replyMarkupSerialized
	message.entityCreateDate = base::unixtime::now();

	auto serializedText = AyuMapper::serializeTextWithEntities(item);
	message.text = serializedText.first;
	message.textEntities = serializedText.second;

	// todo: implement mapping
	message.mediaPath = "/";
	// message.hqThumbPath
	message.documentType = documentTypeFor(item);
	if (const auto document = item->media()
		? item->media()->document()
		: nullptr) {
		message.mimeType = document->mimeString().toStdString();
	}
	// message.documentSerialized
	// message.thumbsSerialized
	// message.documentAttributesSerialized
	// message.mimeType
}

void addEditedMessage(not_null<HistoryItem *> item) {
	EditedMessage message;
	map(item, message);

	if (message.text.empty()) {
		return;
	}

	AyuDatabase::addEditedMessage(message);
}

std::vector<AyuMessageBase> getEditedMessages(not_null<HistoryItem*> item, ID minId, ID maxId, int totalLimit) {
	const ID userId = item->history()->owner().session().userId().bare & PeerId::kChatTypeMask;
	const auto dialogId = getDialogIdFromPeer(item->history()->peer);
	const auto msgId = item->id.bare;

	return convertToBase(AyuDatabase::getEditedMessages(userId, dialogId, msgId, minId, maxId, totalLimit));
}

bool hasRevisions(not_null<HistoryItem*> item) {
	const ID userId = item->history()->owner().session().userId().bare & PeerId::kChatTypeMask;
	const auto dialogId = getDialogIdFromPeer(item->history()->peer);
	const auto msgId = item->id.bare;

	return AyuDatabase::hasRevisions(userId, dialogId, msgId);
}

void addDeletedMessage(not_null<HistoryItem*> item) {
	DeletedMessage message;
	map(item, message);

	// Messages with only a photo or a file are kept as a note about it.
	if (message.text.empty() && message.documentType == kDocumentTypeNone) {
		return;
	}

	AyuDatabase::addDeletedMessage(message);
	LOG(("Saved history: kept deleted %1 of %2"
		).arg(message.messageId
		).arg(message.dialogId));
}

std::vector<AyuMessageBase>
getDeletedMessages(not_null<PeerData*> peer, ID topicId, ID minId, ID maxId, int totalLimit, const QString &searchQuery) {
	const ID userId = peer->session().userId().bare & PeerId::kChatTypeMask;
	return convertToBase(
		AyuDatabase::getDeletedMessages(userId, getDialogIdFromPeer(peer), topicId, minId, maxId, totalLimit, searchQuery.toStdString()));
}

bool hasDeletedMessages(not_null<PeerData*> peer, ID topicId) {
	const ID userId = peer->session().userId().bare & PeerId::kChatTypeMask;
	return AyuDatabase::hasDeletedMessages(userId, getDialogIdFromPeer(peer), topicId);
}

void removeDeletedMessage(not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	const ID userId = peer->session().userId().bare & PeerId::kChatTypeMask;
	AyuDatabase::removeDeletedMessage(userId, getDialogIdFromPeer(peer), item->id.bare);
}

void clearDeletedMessages(not_null<PeerData*> peer, ID topicId) {
	const ID userId = peer->session().userId().bare & PeerId::kChatTypeMask;
	AyuDatabase::clearDeletedMessages(userId, getDialogIdFromPeer(peer), topicId);
}

std::vector<MsgId> restoreIntoSlice(
		not_null<History*> history,
		MsgId topicRootId,
		QVector<MTPMessage> &slice,
		MsgId minId,
		MsgId maxId,
		bool skipShown) {
	if (!canRestoreInto(history)) {
		return {};
	} else if (minId && maxId && (maxId - minId) <= MsgId(1)) {
		return {};
	}
	const auto peer = history->peer;
	const ID userId = peer->session().userId().bare & PeerId::kChatTypeMask;
	const auto saved = AyuDatabase::getDeletedMessages(
		userId,
		getDialogIdFromPeer(peer),
		topicRootId.bare,
		minId.bare,
		maxId.bare,
		kRestoreLimit);
	LOG(("Saved history: %1 in (%2, %3), saved %4"
		).arg(peer->id.value
		).arg(minId.bare
		).arg(maxId.bare
		).arg(saved.size()));
	if (saved.empty()) {
		return {};
	}

	auto present = base::flat_set<MsgId>();
	present.reserve(slice.size() + saved.size());
	for (const auto &message : slice) {
		present.emplace(IdFromMessage(message));
	}

	// The database gives them sorted by id, newest first, like the slice.
	auto restored = QVector<MTPMessage>();
	auto result = std::vector<MsgId>();
	for (const auto &message : saved) {
		const auto id = MsgId(message.messageId);
		if (!IsServerMsgId(id) || present.contains(id)) {
			continue;
		} else if (skipShown) {
			const auto existing = history->owner().message(peer, id);
			if (existing && existing->mainView()) {
				continue;
			}
		}
		present.emplace(id);
		restored.push_back(prepareRestored(history, message));
		result.push_back(id);
	}
	LOG(("Saved history: %1 restored %2").arg(peer->id.value).arg(result.size()));
	if (restored.isEmpty()) {
		return {};
	}

	auto merged = QVector<MTPMessage>();
	merged.reserve(slice.size() + restored.size());
	std::merge(
		slice.begin(),
		slice.end(),
		restored.begin(),
		restored.end(),
		std::back_inserter(merged),
		[](const MTPMessage &a, const MTPMessage &b) {
			return IdFromMessage(a) > IdFromMessage(b);
		});
	slice = std::move(merged);
	return result;
}

std::vector<MsgId> restoreIntoOlderSlice(
		not_null<History*> history,
		QVector<MTPMessage> &slice) {
	if (!canRestoreInto(history)) {
		return {};
	}
	// Everything between this slice and the part loaded before it.
	const auto loadedMin = history->minMsgId();
	if (slice.isEmpty()) {
		// The top of the history is reached.
		return restoreIntoSlice(history, 0, slice, 0, loadedMin, true);
	}
	const auto [sliceMin, sliceMax] = serverIdsRange(slice);
	if (!sliceMax) {
		return {};
	}
	// With nothing loaded yet a slice shown at the end of the chat takes
	// every newer saved message too: the last one deleted is newer than
	// anything the server still has.
	const auto maxId = loadedMin
		? loadedMin
		: (history->loadedAtBottom() || reachesBottom(history, sliceMax))
		? MsgId(0)
		: (sliceMax + 1);
	return restoreIntoSlice(
		history,
		0,
		slice,
		sliceMin - 1,
		maxId,
		true);
}

std::vector<MsgId> restoreIntoNewerSlice(
		not_null<History*> history,
		QVector<MTPMessage> &slice) {
	if (!canRestoreInto(history)) {
		return {};
	}
	const auto loadedMax = history->maxMsgId();
	if (slice.isEmpty()) {
		// The bottom of the history is reached.
		return restoreIntoSlice(history, 0, slice, loadedMax, 0, true);
	}
	const auto [sliceMin, sliceMax] = serverIdsRange(slice);
	if (!sliceMax) {
		return {};
	}
	const auto minId = loadedMax ? loadedMax : (sliceMin - 1);
	const auto maxId = reachesBottom(history, sliceMax)
		? MsgId(0)
		: (sliceMax + 1);
	return restoreIntoSlice(history, 0, slice, minId, maxId, true);
}

void markRestoredDeleted(
		not_null<History*> history,
		const std::vector<MsgId> &ids) {
	for (const auto id : ids) {
		if (const auto item = history->owner().message(history->peer, id)) {
			if (!item->isDeleted()) {
				item->setDeleted();
			}
		}
	}
}

}
