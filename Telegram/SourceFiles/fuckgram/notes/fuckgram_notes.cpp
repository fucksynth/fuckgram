/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/notes/fuckgram_notes.h"

#include "base/unixtime.h"
#include "data/data_peer.h"
#include "logs.h"
#include "main/main_session.h"
#include "settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QSaveFile>

#include <map>

namespace Fuckgram::Notes {
namespace {

constexpr auto kVersion = 1;

struct Account {
	bool loaded = false;
	base::flat_map<PeerId, Note> notes;
};

struct Change {
	uint64 account = 0;
	PeerId peer = 0;
};

[[nodiscard]] std::map<uint64, Account> &Accounts() {
	static auto result = std::map<uint64, Account>();
	return result;
}

// Intentionally never destroyed, so nothing depends on the order
// of static destruction at exit.
[[nodiscard]] rpl::event_stream<Change> &Changed() {
	static const auto result = new rpl::event_stream<Change>();
	return *result;
}

[[nodiscard]] QString FolderPath() {
	return cWorkingDir() + u"tdata/fuckgram/"_q;
}

[[nodiscard]] QString FilePath(uint64 account) {
	return FolderPath()
		+ u"notes_"_q
		+ QString::number(account)
		+ u".json"_q;
}

void Load(uint64 id, Account &account) {
	account.loaded = true;
	const auto path = FilePath(id);
	auto file = QFile(path);
	if (!file.exists()) {
		return;
	} else if (!file.open(QIODevice::ReadOnly)) {
		LOG(("Notes: could not open %1 for reading.").arg(path));
		return;
	}
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(file.readAll(), &error);
	file.close();
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		// Keep the broken file aside, the next save would overwrite it.
		LOG(("Notes: bad file %1, moved aside.").arg(path));
		QFile::remove(path + u".bad"_q);
		QFile::rename(path, path + u".bad"_q);
		return;
	}
	const auto notes = document.object().value(u"notes"_q).toObject();
	for (auto i = notes.begin(); i != notes.end(); ++i) {
		auto ok = false;
		const auto bare = i.key().toULongLong(&ok);
		const auto object = i.value().toObject();
		const auto text = object.value(u"text"_q).toString();
		if (!ok || !bare || text.isEmpty()) {
			continue;
		}
		account.notes.emplace(PeerId(PeerIdHelper(bare)), Note{
			.text = text.left(kMaxLength),
			.updated = TimeId(object.value(u"updated"_q).toInteger()),
		});
	}
}

void Save(uint64 id, const Account &account) {
	QDir().mkpath(FolderPath());
	const auto path = FilePath(id);
	if (account.notes.empty()) {
		QFile::remove(path);
		return;
	}
	auto notes = QJsonObject();
	for (const auto &[peer, note] : account.notes) {
		auto object = QJsonObject();
		object.insert(u"text"_q, note.text);
		object.insert(u"updated"_q, qint64(note.updated));
		notes.insert(QString::number(peer.value), object);
	}
	auto root = QJsonObject();
	root.insert(u"version"_q, kVersion);
	root.insert(u"notes"_q, notes);

	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		LOG(("Notes: could not open %1 for writing.").arg(path));
		return;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	if (!file.commit()) {
		LOG(("Notes: could not write %1.").arg(path));
	}
}

[[nodiscard]] uint64 AccountId(not_null<PeerData*> peer) {
	return peer->session().uniqueId();
}

[[nodiscard]] Account &AccountFor(uint64 id) {
	auto &account = Accounts()[id];
	if (!account.loaded) {
		Load(id, account);
	}
	return account;
}

} // namespace

std::optional<Note> Find(not_null<PeerData*> peer) {
	const auto &notes = AccountFor(AccountId(peer)).notes;
	const auto i = notes.find(peer->id);
	if (i == notes.end()) {
		return std::nullopt;
	}
	return i->second;
}

QString Text(not_null<PeerData*> peer) {
	const auto note = Find(peer);
	return note ? note->text : QString();
}

bool Has(not_null<PeerData*> peer) {
	return Find(peer).has_value();
}

rpl::producer<QString> TextValue(not_null<PeerData*> peer) {
	const auto id = peer->id;
	return rpl::single(
		id
	) | rpl::then(
		Changes(&peer->session()) | rpl::filter([=](PeerId changed) {
			return (changed == id);
		})
	) | rpl::map([=] {
		return Text(peer);
	});
}

rpl::producer<PeerId> Changes(not_null<Main::Session*> session) {
	const auto account = session->uniqueId();
	return Changed().events(
	) | rpl::filter([=](const Change &change) {
		return (change.account == account);
	}) | rpl::map([](const Change &change) {
		return change.peer;
	});
}

void Set(not_null<PeerData*> peer, const QString &text) {
	const auto id = AccountId(peer);
	auto &account = AccountFor(id);
	const auto trimmed = text.trimmed().left(kMaxLength);
	if (trimmed.isEmpty()) {
		const auto i = account.notes.find(peer->id);
		if (i == account.notes.end()) {
			return;
		}
		account.notes.erase(i);
	} else {
		auto &note = account.notes[peer->id];
		if (note.text == trimmed) {
			return;
		}
		note.text = trimmed;
		note.updated = base::unixtime::now();
	}
	Save(id, account);
	Changed().fire({ .account = id, .peer = peer->id });
}

void Remove(not_null<PeerData*> peer) {
	Set(peer, QString());
}

} // namespace Fuckgram::Notes
