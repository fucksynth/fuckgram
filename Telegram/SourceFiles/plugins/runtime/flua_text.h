/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

#include "ui/text/text_entity.h"

namespace Plugins::Flua {

// Formatting of a message as plugins see it: byte positions in the UTF-8
// text, 1-based and inclusive, so string.sub(text, from, to) is the part.
// `data` is the link of a "text_link", the language of a "pre", the id of
// a "custom_emoji" and the user of a "text_mention".
struct TextEntity {
	QString type;
	int from = 0;
	int to = 0;
	QString data;
};

[[nodiscard]] std::vector<TextEntity> EntitiesOf(const TextWithTags &text);

// The text with the formatting a plugin gave; unknown types and parts
// outside the text are skipped.
[[nodiscard]] TextWithTags TextWithEntitiesOf(
	const QString &text,
	const std::vector<TextEntity> &entities);

// A plugin changed the text: the formatting stays on the parts that did
// not change (a bold word stays bold when a link next to it is cleaned).
[[nodiscard]] TextWithTags KeepFormatting(
	const TextWithTags &was,
	const QString &now);

} // namespace Plugins::Flua
