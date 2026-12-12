/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "plugins/runtime/flua_text.h"

namespace Plugins::Flua {
namespace {

// Myers below takes O((n + m) * d) time and O(d * d) memory, d the
// number of changed characters: past this the ends are matched only.
constexpr auto kMaxEdits = 1024;

struct TypeName {
	EntityType type;
	const char *name;
};

constexpr auto kTypeNames = std::array{
	TypeName{ EntityType::Bold, "bold" },
	TypeName{ EntityType::Italic, "italic" },
	TypeName{ EntityType::Underline, "underline" },
	TypeName{ EntityType::StrikeOut, "strikethrough" },
	TypeName{ EntityType::Spoiler, "spoiler" },
	TypeName{ EntityType::Code, "code" },
	TypeName{ EntityType::Pre, "pre" },
	TypeName{ EntityType::Blockquote, "blockquote" },
	TypeName{ EntityType::CustomUrl, "text_link" },
	TypeName{ EntityType::MentionName, "text_mention" },
	TypeName{ EntityType::CustomEmoji, "custom_emoji" },
	TypeName{ EntityType::Marked, "marked" },
	TypeName{ EntityType::Subscript, "subscript" },
	TypeName{ EntityType::Superscript, "superscript" },
};

[[nodiscard]] const char *NameOf(EntityType type) {
	for (const auto &entry : kTypeNames) {
		if (entry.type == type) {
			return entry.name;
		}
	}
	return nullptr;
}

[[nodiscard]] std::optional<EntityType> TypeOf(const QString &name) {
	for (const auto &entry : kTypeNames) {
		if (name == QLatin1String(entry.name)) {
			return entry.type;
		}
	}
	return std::nullopt;
}

// UTF-16 position in `text` -> UTF-8 bytes before it.
class BytePositions final {
public:
	explicit BytePositions(const QString &text) {
		_bytes.reserve(text.size() + 1);
		auto total = 0;
		_bytes.push_back(0);
		for (auto i = 0; i != text.size(); ++i) {
			const auto ch = text[i].unicode();
			if (ch < 0x80) {
				total += 1;
			} else if (ch < 0x800) {
				total += 2;
			} else if (QChar::isHighSurrogate(ch)) {
				total += 4; // the pair; its low half adds nothing
			} else if (QChar::isLowSurrogate(ch)) {
			} else {
				total += 3;
			}
			_bytes.push_back(total);
		}
	}

	[[nodiscard]] int bytes(int position) const {
		return _bytes[std::clamp(position, 0, int(_bytes.size()) - 1)];
	}

	// The first UTF-16 position at or after `bytes` bytes.
	[[nodiscard]] int position(int bytes) const {
		const auto i = ranges::lower_bound(_bytes, bytes);
		return int(i - begin(_bytes));
	}

	[[nodiscard]] int size() const {
		return int(_bytes.size()) - 1;
	}

private:
	std::vector<int> _bytes;

};

// For every position of `a`, its position in `b` if the character stays
// (-1 if it was removed). Myers' diff, the shortest edit script; nullopt
// when the texts differ too much for it to be quick.
[[nodiscard]] std::optional<std::vector<int>> MatchPositions(
		const QString &a,
		const QString &b) {
	const auto n = int(a.size());
	const auto m = int(b.size());
	const auto max = n + m;
	const auto offset = max + 1;
	auto v = std::vector<int>(2 * max + 3, 0);
	// trace[d][k + d]: the furthest x on diagonal k after d edits.
	auto trace = std::vector<std::vector<int>>();
	for (auto d = 0; d <= max; ++d) {
		if (d > kMaxEdits) {
			return std::nullopt;
		}
		auto done = false;
		for (auto k = -d; k <= d; k += 2) {
			auto x = (k == -d
				|| (k != d && v[offset + k - 1] < v[offset + k + 1]))
				? v[offset + k + 1]
				: (v[offset + k - 1] + 1);
			auto y = x - k;
			while (x < n && y < m && a[x] == b[y]) {
				++x;
				++y;
			}
			v[offset + k] = x;
			if (x >= n && y >= m) {
				done = true;
			}
		}
		auto &row = trace.emplace_back(2 * d + 1);
		for (auto k = -d; k <= d; ++k) {
			row[k + d] = v[offset + k];
		}
		if (done) {
			break;
		}
	}
	auto result = std::vector<int>(n, -1);
	auto x = n;
	auto y = m;
	for (auto d = int(trace.size()) - 1; d > 0; --d) {
		const auto &previous = trace[d - 1];
		const auto at = [&](int k) {
			return (k >= -(d - 1) && k <= d - 1) ? previous[k + d - 1] : -1;
		};
		const auto k = x - y;
		const auto prevK = (k == -d || (k != d && at(k - 1) < at(k + 1)))
			? (k + 1)
			: (k - 1);
		const auto prevX = at(prevK);
		const auto prevY = prevX - prevK;
		while (x > prevX && y > prevY) {
			--x;
			--y;
			result[x] = y;
		}
		x = prevX;
		y = prevY;
	}
	while (x > 0 && y > 0) {
		--x;
		--y;
		result[x] = y;
	}
	return result;
}

// Common start and end only: for texts too long for the diff.
[[nodiscard]] std::vector<int> MatchEnds(const QString &a, const QString &b) {
	const auto n = int(a.size());
	const auto m = int(b.size());
	auto result = std::vector<int>(n, -1);
	auto start = 0;
	while (start < n && start < m && a[start] == b[start]) {
		result[start] = start;
		++start;
	}
	auto end = 0;
	while (end < n - start
		&& end < m - start
		&& a[n - 1 - end] == b[m - 1 - end]) {
		result[n - 1 - end] = m - 1 - end;
		++end;
	}
	return result;
}

} // namespace

std::vector<TextEntity> EntitiesOf(const TextWithTags &text) {
	auto result = std::vector<TextEntity>();
	const auto positions = BytePositions(text.text);
	const auto entities = TextUtilities::ConvertTextTagsToEntities(
		text.tags);
	for (const auto &entity : entities) {
		const auto name = NameOf(entity.type());
		if (!name || entity.length() <= 0) {
			continue;
		}
		const auto from = positions.bytes(entity.offset());
		const auto till = positions.bytes(entity.offset() + entity.length());
		if (till <= from) {
			continue;
		}
		result.push_back({
			.type = QString::fromLatin1(name),
			.from = from + 1,
			.to = till,
			.data = entity.data(),
		});
	}
	return result;
}

TextWithTags TextWithEntitiesOf(
		const QString &text,
		const std::vector<TextEntity> &entities) {
	const auto positions = BytePositions(text);
	const auto total = positions.bytes(positions.size());
	auto list = EntitiesInText();
	for (const auto &entity : entities) {
		const auto type = TypeOf(entity.type);
		if (!type
			|| entity.from < 1
			|| entity.to < entity.from
			|| entity.from > total) {
			continue;
		}
		const auto from = positions.position(entity.from - 1);
		const auto till = positions.position(std::min(entity.to, total));
		if (till <= from) {
			continue;
		}
		if ((*type == EntityType::CustomUrl
				|| *type == EntityType::MentionName
				|| *type == EntityType::CustomEmoji)
			&& entity.data.isEmpty()) {
			continue;
		}
		list.push_back(EntityInText(*type, from, till - from, entity.data));
	}
	ranges::stable_sort(list, std::less<>(), &EntityInText::offset);
	return {
		.text = text,
		.tags = TextUtilities::ConvertEntitiesToTextTags(list),
	};
}

TextWithTags KeepFormatting(const TextWithTags &was, const QString &now) {
	auto result = TextWithTags{ .text = now };
	if (was.tags.isEmpty()) {
		return result;
	}
	const auto matched = MatchPositions(was.text, now);
	const auto map = matched ? *matched : MatchEnds(was.text, now);
	const auto size = int(map.size());
	for (const auto &tag : was.tags) {
		const auto start = std::clamp(tag.offset, 0, size);
		const auto end = std::clamp(tag.offset + tag.length, start, size);
		// The first and the last character of the tag that stayed.
		auto first = -1;
		for (auto i = start; i != end; ++i) {
			if (map[i] >= 0) {
				first = map[i];
				break;
			}
		}
		auto last = -1;
		for (auto i = end; i != start; --i) {
			if (map[i - 1] >= 0) {
				last = map[i - 1];
				break;
			}
		}
		if (first < 0 || last < first) {
			continue;
		}
		result.tags.push_back({
			.offset = first,
			.length = last - first + 1,
			.id = tag.id,
		});
	}
	return result;
}

} // namespace Plugins::Flua
