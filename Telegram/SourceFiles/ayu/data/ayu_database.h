// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"

#include <functional>

class SchemaVersion
{
public:
	int id;
	int version;
};

namespace AyuDatabase {

void initialize();

void addEditedMessage(const EditedMessage &message);
std::vector<EditedMessage> getEditedMessages(ID userId, ID dialogId, ID messageId, ID minId, ID maxId, int totalLimit);
bool hasRevisions(ID userId, ID dialogId, ID messageId);

void addDeletedMessage(const DeletedMessage &message);
std::vector<DeletedMessage> getDeletedMessages(ID userId, ID dialogId, ID topicId, ID minId, ID maxId, int totalLimit, const std::string &searchQuery = "");
bool hasDeletedMessages(ID userId, ID dialogId, ID topicId);
void removeDeletedMessage(ID userId, ID dialogId, ID messageId);
void clearDeletedMessages(ID userId, ID dialogId, ID topicId);

std::vector<RegexFilter> getAllRegexFilters();
RegexFilter getById(std::vector<char> id);
std::vector<RegexFilter> getShared();
std::vector<RegexFilter> getByDialogId(ID dialogId);
std::vector<RegexFilterGlobalExclusion> getAllFiltersExclusions();
std::vector<RegexFilter> getExcludedByDialogId(ID dialogId);

int getCount();


void addRegexFilter(const RegexFilter &filter);
void addRegexExclusion(const RegexFilterGlobalExclusion &exclusion);

void updateRegexFilter(const RegexFilter &filter);

void deleteFilter(const std::vector<char> &id);
void deleteExclusionsByFilterId(const std::vector<char> &id);
void deleteExclusion(ID dialogId, std::vector<char> filterId);

void deleteAllFilters();
void deleteAllExclusions();

bool hasFilters();
bool hasPerDialogFilters();

void moveCurrentDatabase();

}

// Search across all saved deleted messages and edit revisions.
namespace AyuDatabase {

// Position in a result list ordered by (entityCreateDate desc, fakeId desc).
// fakeId == 0 means "start from the newest row".
struct SavedSearchCursor {
	int date = 0;
	ID fakeId = 0;
};

struct SavedSearchFilter {
	std::string query; // UTF-8, matched case-insensitively, empty matches all
	ID dialogId = 0; // 0 means all dialogs
	int minDate = 0; // inclusive lower bound for entityCreateDate, 0 = none
	int maxDate = 0; // exclusive upper bound for entityCreateDate, 0 = none
};

struct SavedSearchRow {
	bool deleted = false; // false means it's an edit revision
	ID fakeId = 0;
	ID dialogId = 0;
	ID topicId = 0;
	int messageId = 0;
	ID fromId = 0;
	int date = 0; // original message date
	int eventDate = 0; // when it was deleted or edited (entityCreateDate)
	std::string text;
};

struct SavedSearchRequest {
	SavedSearchFilter filter;
	bool includeDeleted = true;
	bool includeEdited = true;
	SavedSearchCursor deletedBefore;
	SavedSearchCursor editedBefore;
};

struct SavedSearchPage {
	std::vector<SavedSearchRow> rows;
	SavedSearchRequest next; // pass it back to get the following page
	bool finished = false;
};

std::vector<SavedSearchRow> searchDeletedMessages(
	ID userId,
	const SavedSearchFilter &filter,
	SavedSearchCursor before,
	int limit);
std::vector<SavedSearchRow> searchEditedMessages(
	ID userId,
	const SavedSearchFilter &filter,
	SavedSearchCursor before,
	int limit);

// Both tables merged, newest first.
SavedSearchPage searchSavedMessages(
	ID userId,
	const SavedSearchRequest &request,
	int limit);

}
