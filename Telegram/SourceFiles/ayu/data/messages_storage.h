// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"

class History;

namespace Main {
class Session;
} // namespace Main

namespace AyuMessages {

void addEditedMessage(not_null<HistoryItem *> item);
std::vector<AyuMessageBase> getEditedMessages(not_null<HistoryItem*> item, ID minId, ID maxId, int totalLimit);
bool hasRevisions(not_null<HistoryItem*> item);

void addDeletedMessage(not_null<HistoryItem*> item);
std::vector<AyuMessageBase> getDeletedMessages(not_null<PeerData*> peer, ID topicId, ID minId, ID maxId, int totalLimit, const QString &searchQuery = QString());
bool hasDeletedMessages(not_null<PeerData*> peer, ID topicId);
void removeDeletedMessage(not_null<HistoryItem*> item);
void clearDeletedMessages(not_null<PeerData*> peer, ID topicId);

// Text of a saved message with a note about the media it had.
[[nodiscard]] TextWithEntities savedMessageText(
	not_null<Main::Session*> session,
	const AyuMessageBase &message);

// Saved deleted messages are put back into the chat after a restart.
// These take a server slice (sorted by id, newest first) before it is
// turned into items, merge in the saved deleted messages that belong to the
// range the slice covers and return their ids. Once the items are created
// markRestoredDeleted() gives them the same "deleted" mark as in a session.
std::vector<MsgId> restoreIntoOlderSlice(
	not_null<History*> history,
	QVector<MTPMessage> &slice);
std::vector<MsgId> restoreIntoNewerSlice(
	not_null<History*> history,
	QVector<MTPMessage> &slice);

// Ids are exclusive bounds, zero means "no bound". Used for topic lists.
std::vector<MsgId> restoreIntoSlice(
	not_null<History*> history,
	MsgId topicRootId,
	QVector<MTPMessage> &slice,
	MsgId minId,
	MsgId maxId,
	bool skipShown);

void markRestoredDeleted(
	not_null<History*> history,
	const std::vector<MsgId> &ids);

}
