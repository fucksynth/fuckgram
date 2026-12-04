/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/backup/fuckgram_backup.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "ayu/ayu_settings.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "core/version.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "logs.h"
#include "main/main_session.h"
#include "plugins/plugins_hooks.h"
#include "plugins/runtime/flua_catalog.h"
#include "plugins/runtime/flua_package.h"
#include "plugins/runtime/flua_plugin.h"
#include "plugins/runtime/flua_runtime.h"
#include "settings.h"
#include "storage/localimageloader.h"
#include "storage/storage_media_prepare.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "window/main_window.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>

namespace Fuckgram::Backup {
namespace {

using Plugins::Flua::Translated;
using WeakPlugin = base::weak_ptr<Plugins::Flua::Plugin>;

constexpr auto kFormat = "fuckgram-backup";
constexpr auto kFormatVersion = 1;
// All plugin packages together; the rest is skipped with a warning.
constexpr auto kMaxPackages = qint64(20 * 1024 * 1024);
// Packages are base64 in the file, so it is a bit larger than that.
constexpr auto kMaxBackupFile = qint64(40 * 1024 * 1024);
constexpr auto kMaxSettingsFile = qint64(4 * 1024 * 1024);

struct PluginEntry {
	QString id;
	QString name;
	QString version;
	bool enabled = true;
	QByteArray package;
	QByteArray settings; // settings.json of the plugin, empty if none

	// Filled before a restore, from the package itself.
	QString path;
	QString error;
};

struct Contents {
	QDateTime created;
	QString app;
	QByteArray ayuSettings; // tdata/ayu_settings.json as it is
	QJsonObject engine; // harmless switches of the plugin engine
	std::vector<PluginEntry> plugins;
	std::vector<QString> skipped; // names of plugins that did not fit
};

[[nodiscard]] QString AyuSettingsPath() {
	return cWorkingDir() + u"tdata/ayu_settings.json"_q;
}

[[nodiscard]] QString BackupsPath() {
	return cWorkingDir() + u"backups/"_q;
}

[[nodiscard]] QString PluginSettingsPath(const QString &id) {
	return Plugins::Flua::PluginsDataPath() + id + u"/settings.json"_q;
}

[[nodiscard]] QByteArray ReadLimited(const QString &path, qint64 limit) {
	auto file = QFile(path);
	if (file.size() > limit || !file.open(QIODevice::ReadOnly)) {
		return QByteArray();
	}
	return file.readAll();
}

bool WriteWhole(const QString &path, const QByteArray &data) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return false;
	}
	return (file.write(data) == data.size());
}

[[nodiscard]] Contents Collect(bool withPluginSettings) {
	auto result = Contents();
	result.created = QDateTime::currentDateTime();
	result.app = QString::fromLatin1(AppVersionStr);

	// What is in memory is the newest: put it on disk and take the file,
	// so the backup has exactly the format the client reads back.
	AyuSettings::save();
	result.ayuSettings = ReadLimited(AyuSettingsPath(), kMaxSettingsFile);

	const auto host = Plugins::Flua::CurrentHost();
	if (!host) {
		return result;
	}
	// "Unknown sources", "Confirm sensitive" and the safe mode are not
	// taken: a file from someone else must not loosen the protection.
	const auto &engine = host->engine();
	result.engine.insert(u"enabled"_q, engine.enabled);
	result.engine.insert(u"dev_mode"_q, engine.devMode);
	result.engine.insert(u"compact"_q, engine.compact);

	auto total = qint64(0);
	for (const auto &view : host->pluginViews()) {
		// A .flua as installed, or a development folder packed into one.
		const auto path = host->sharePath(view.id);
		auto package = path.isEmpty()
			? QByteArray()
			: ReadLimited(path, kMaxPackages);
		if (package.isEmpty() || total + package.size() > kMaxPackages) {
			result.skipped.push_back(view.name);
			continue;
		}
		total += package.size();
		auto entry = PluginEntry{
			.id = view.id,
			.name = view.name,
			.version = view.version,
			.enabled = view.enabled,
			.package = std::move(package),
		};
		if (withPluginSettings) {
			entry.settings = ReadLimited(
				PluginSettingsPath(view.id),
				kMaxSettingsFile);
		}
		result.plugins.push_back(std::move(entry));
	}
	return result;
}

[[nodiscard]] QByteArray Serialize(const Contents &contents) {
	auto plugins = QJsonArray();
	for (const auto &entry : contents.plugins) {
		auto object = QJsonObject();
		object.insert(u"id"_q, entry.id);
		object.insert(u"name"_q, entry.name);
		object.insert(u"version"_q, entry.version);
		object.insert(u"enabled"_q, entry.enabled);
		object.insert(
			u"package"_q,
			QString::fromLatin1(entry.package.toBase64()));
		if (!entry.settings.isEmpty()) {
			// Kept as text: big numbers survive without a round trip.
			object.insert(u"settings"_q, QString::fromUtf8(entry.settings));
		}
		plugins.push_back(object);
	}
	auto root = QJsonObject();
	root.insert(u"format"_q, QString::fromLatin1(kFormat));
	root.insert(u"version"_q, kFormatVersion);
	root.insert(u"created"_q, contents.created.toString(Qt::ISODate));
	root.insert(u"app"_q, contents.app);
	if (!contents.ayuSettings.isEmpty()) {
		root.insert(
			u"settings"_q,
			QString::fromUtf8(contents.ayuSettings));
	}
	if (!contents.engine.isEmpty()) {
		root.insert(u"plugin_engine"_q, contents.engine);
	}
	root.insert(u"plugins"_q, plugins);
	return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

[[nodiscard]] std::optional<Contents> Parse(const QByteArray &data) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(data, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return std::nullopt;
	}
	const auto root = document.object();
	if (root.value(u"format"_q).toString() != QString::fromLatin1(kFormat)
		|| root.value(u"version"_q).toInt() < 1) {
		return std::nullopt;
	}
	auto result = Contents();
	result.created = QDateTime::fromString(
		root.value(u"created"_q).toString(),
		Qt::ISODate);
	result.app = root.value(u"app"_q).toString();
	result.ayuSettings = root.value(u"settings"_q).toString().toUtf8();
	if (!result.ayuSettings.isEmpty()) {
		// Only a JSON object can be the settings file.
		const auto settings = QJsonDocument::fromJson(result.ayuSettings);
		if (!settings.isObject()) {
			result.ayuSettings = QByteArray();
		}
	}
	result.engine = root.value(u"plugin_engine"_q).toObject();
	for (const auto value : root.value(u"plugins"_q).toArray()) {
		const auto object = value.toObject();
		auto entry = PluginEntry{
			.id = object.value(u"id"_q).toString(),
			.name = object.value(u"name"_q).toString(),
			.version = object.value(u"version"_q).toString(),
			.enabled = object.value(u"enabled"_q).toBool(true),
			.package = QByteArray::fromBase64(
				object.value(u"package"_q).toString().toLatin1()),
			.settings = object.value(u"settings"_q).toString().toUtf8(),
		};
		if (!entry.settings.isEmpty()
			&& !QJsonDocument::fromJson(entry.settings).isObject()) {
			entry.settings = QByteArray();
		}
		if (!entry.package.isEmpty()) {
			result.plugins.push_back(std::move(entry));
		}
	}
	return result;
}

// Puts every package into its own .flua and reads it the usual way: the
// id, the name and the version shown come from the package, not from
// what the backup says about it.
void PreparePackages(Contents &contents) {
	const auto folder = BackupsPath() + u"restore/"_q;
	QDir(folder).removeRecursively();
	QDir().mkpath(folder);
	auto index = 0;
	for (auto &entry : contents.plugins) {
		entry.path = folder + QString::number(++index) + u".flua"_q;
		if (!WriteWhole(entry.path, entry.package)) {
			entry.error = Translated(
				"could not write the package",
				"не удалось записать пакет");
			continue;
		}
		const auto package = Plugins::Flua::ReadPackageFile(entry.path);
		if (!package.error.isEmpty()) {
			entry.error = package.error;
			continue;
		}
		entry.id = package.manifest.id;
		entry.name = package.manifest.displayName();
		entry.version = package.manifest.version;
		entry.package = QByteArray(); // the file on disk is enough now
	}
}

void ShowRestartBox(not_null<Window::SessionController*> controller) {
	controller->show(Ui::MakeConfirmBox({
		.text = Translated(
			"Settings are restored. Restart fuckgram so that all of "
			"them take effect?",
			"Настройки восстановлены. Перезапустить fuckgram, чтобы "
			"все они вступили в силу?"),
		.confirmed = [] { Core::Restart(); },
		.confirmText = Translated("Restart", "Перезапустить"),
	}));
}

// A plugin that was off in the backup is turned off again once the
// install box has put it in place.
void TurnOffAfterInstall(
		not_null<Window::SessionController*> controller,
		not_null<Plugins::Flua::Host*> host,
		std::vector<std::pair<QString, WeakPlugin>> list) {
	const auto pending = std::make_shared<
		std::vector<std::pair<QString, WeakPlugin>>>(std::move(list));
	const auto weak = base::make_weak(host.get());
	const auto lifetime
		= controller->lifetime().make_state<rpl::lifetime>();
	host->changes() | rpl::on_next([=] {
		const auto strong = weak.get();
		if (!strong || pending->empty()) {
			return;
		}
		auto ready = std::vector<QString>();
		for (auto i = begin(*pending); i != end(*pending);) {
			const auto now = strong->plugin(i->first);
			// The old object is gone or was never there: this one is
			// the freshly installed package.
			const auto old = i->second.get();
			if (now && (!old || old != now)) {
				ready.push_back(i->first);
				i = pending->erase(i);
			} else {
				++i;
			}
		}
		for (const auto &id : ready) {
			strong->setPluginEnabled(id, false);
		}
	}, *lifetime);
}

void Apply(
		not_null<Window::SessionController*> controller,
		std::shared_ptr<Contents> contents,
		bool settings,
		bool pluginSettings,
		std::vector<int> chosen) {
	using Host = Plugins::Flua::Host;
	const auto host = Plugins::Flua::CurrentHost();

	auto restart = false;
	if (settings && !contents->ayuSettings.isEmpty()) {
		if (WriteWhole(AyuSettingsPath(), contents->ayuSettings)) {
			// Read it in now, so a save before the restart keeps it.
			AyuSettings::load();
			restart = true;
		} else {
			controller->showToast(Translated(
				"Could not write the settings file.",
				"Не удалось записать файл настроек."));
		}
	}
	if (settings && host && !contents->engine.isEmpty()) {
		auto engine = host->engine();
		const auto read = [&](const QString &key, bool &value) {
			const auto stored = contents->engine.value(key);
			if (stored.isBool()) {
				value = stored.toBool();
			}
		};
		read(u"enabled"_q, engine.enabled);
		read(u"dev_mode"_q, engine.devMode);
		read(u"compact"_q, engine.compact);
		host->setEngine(engine);
	}

	auto turnOff = std::vector<std::pair<QString, WeakPlugin>>();
	for (const auto index : chosen) {
		if (!host || index < 0 || index >= int(contents->plugins.size())) {
			continue;
		}
		const auto &entry = contents->plugins[index];
		const auto installed = host->plugin(entry.id);
		const auto devFolder = installed
			&& QFileInfo(installed->origin()).isDir();
		const auto same = installed
			&& !devFolder
			&& (installed->manifest().version == entry.version);
		if (pluginSettings && !entry.settings.isEmpty() && !devFolder) {
			if (same) {
				// Running already: through the plugin, so it sees them.
				const auto object = QJsonDocument::fromJson(
					entry.settings).object();
				for (auto i = object.begin(); i != object.end(); ++i) {
					installed->setSetting(i.key(), i.value());
				}
			} else {
				// Read by the plugin when the install box loads it.
				WriteWhole(PluginSettingsPath(entry.id), entry.settings);
			}
		}
		if (same) {
			host->setPluginEnabled(entry.id, entry.enabled);
			continue;
		}
		if (!entry.enabled) {
			turnOff.emplace_back(
				entry.id,
				(installed ? base::make_weak(installed) : WeakPlugin()));
		}
		// The usual install box: permissions, the analyzer verdict and
		// the "Unknown sources" rule all stay as for any other file.
		const auto trusted = Plugins::Flua::IsSignedCatalogFile(entry.path);
		host->offerInstall(
			entry.path,
			(trusted
				? Host::InstallSource::VerifiedChannel
				: Host::InstallSource::File));
	}
	if (host && !turnOff.empty()) {
		TurnOffAfterInstall(controller, host, std::move(turnOff));
	}
	if (restart) {
		ShowRestartBox(controller);
	}
}

void ShowRestoreBox(
		not_null<Window::SessionController*> controller,
		std::shared_ptr<Contents> contents) {
	const auto host = Plugins::Flua::CurrentHost();
	const auto unknownSources = host && host->engine().unknownSources;
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Translated(
			"Restore from backup",
			"Восстановить из копии")));
		box->setWidth(st::boxWideWidth);

		const auto checkMargins = style::margins(
			st::boxRowPadding.left(),
			st::boxLittleSkip,
			st::boxRowPadding.right(),
			0);

		auto about = Translated("Backup", "Копия");
		if (contents->created.isValid()) {
			about += u" "_q + QLocale().toString(
				contents->created,
				QLocale::ShortFormat);
		}
		if (!contents->app.isEmpty()) {
			about += u", fuckgram "_q + contents->app;
		}
		box->addRow(object_ptr<Ui::FlatLabel>(box, about, st::boxLabel));

		auto settings = (Ui::Checkbox*)nullptr;
		if (!contents->ayuSettings.isEmpty() || !contents->engine.isEmpty()) {
			settings = box->addRow(
				object_ptr<Ui::Checkbox>(
					box,
					Translated("fuckgram settings", "Настройки fuckgram"),
					true,
					st::defaultBoxCheckbox),
				checkMargins);
		}

		auto checks = std::vector<std::pair<int, Ui::Checkbox*>>();
		auto withSettings = false;
		auto invalid = QStringList();
		for (auto i = 0; i != int(contents->plugins.size()); ++i) {
			const auto &entry = contents->plugins[i];
			if (!entry.error.isEmpty()) {
				invalid.push_back(
					(entry.name.isEmpty() ? entry.id : entry.name)
					+ u": "_q
					+ entry.error);
				continue;
			}
			auto text = entry.name;
			if (!entry.version.isEmpty()) {
				text += u' ';
				text += entry.version;
			}
			if (!entry.enabled) {
				text += Translated(" (off)", " (выключен)");
			}
			withSettings = withSettings || !entry.settings.isEmpty();
			checks.emplace_back(i, box->addRow(
				object_ptr<Ui::Checkbox>(
					box,
					text,
					true,
					st::defaultBoxCheckbox),
				checkMargins));
		}

		auto pluginSettings = (Ui::Checkbox*)nullptr;
		if (withSettings) {
			box->addSkip(st::boxLittleSkip);
			pluginSettings = box->addRow(
				object_ptr<Ui::Checkbox>(
					box,
					Translated(
						"Settings of these plugins",
						"Настройки этих плагинов"),
					true,
					st::defaultBoxCheckbox),
				checkMargins);
		}

		auto notes = QStringList();
		if (!checks.empty()) {
			notes.push_back(Translated(
				"Each plugin opens the usual install window: check what "
				"it is allowed to do before installing.",
				"Для каждого плагина откроется обычное окно установки: "
				"проверьте его разрешения, прежде чем устанавливать."));
			if (!unknownSources) {
				notes.push_back(Translated(
					"Plugins that are not in the signed catalog install "
					"only with Settings > Plugins > Plugin engine > "
					"Unknown sources.",
					"Плагины не из подписанного каталога ставятся только "
					"с включёнными Настройки > Плагины > Движок плагинов "
					"> Неизвестные источники."));
			}
		}
		if (!invalid.isEmpty()) {
			notes.push_back(Translated(
				"Cannot be restored:",
				"Не восстановить:") + u'\n' + invalid.join(u'\n'));
		}
		if (!notes.isEmpty()) {
			box->addSkip(st::boxMediumSkip);
			box->addRow(object_ptr<Ui::FlatLabel>(
				box,
				notes.join(u"\n\n"_q),
				st::boxLabel));
		}

		box->addButton(rpl::single(Translated("Restore", "Восстановить")), [=] {
			const auto takeSettings = settings && settings->checked();
			const auto takePluginSettings = pluginSettings
				&& pluginSettings->checked();
			auto chosen = std::vector<int>();
			for (const auto &[index, check] : checks) {
				if (check->checked()) {
					chosen.push_back(index);
				}
			}
			box->closeBox();
			Apply(
				controller,
				contents,
				takeSettings,
				takePluginSettings,
				std::move(chosen));
		});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void OfferRestoreData(
		not_null<Window::SessionController*> controller,
		const QByteArray &data) {
	auto parsed = Parse(data);
	if (!parsed) {
		controller->showToast(Translated(
			"This is not a fuckgram backup.",
			"Это не резервная копия fuckgram."));
		return;
	}
	PreparePackages(*parsed);
	ShowRestoreBox(
		controller,
		std::make_shared<Contents>(std::move(*parsed)));
}

void SendBackup(
		not_null<Window::SessionController*> controller,
		bool withPluginSettings) {
	const auto contents = Collect(withPluginSettings);
	const auto date = QDate::currentDate().toString(u"yyyy-MM-dd"_q);
	const auto path = BackupsPath()
		+ u"fuckgram-backup-"_q
		+ date
		+ u".fgbackup"_q;
	if (!WriteWhole(path, Serialize(contents))) {
		controller->showToast(Translated(
			"Could not write the backup file.",
			"Не удалось записать файл копии."));
		return;
	}
	const auto session = &controller->session();
	auto list = Storage::PrepareMediaList(
		QStringList{ path },
		st::sendMediaPreviewSize,
		session->premium());
	if (list.error != Ui::PreparedList::Error::None || list.files.empty()) {
		LOG(("Fuckgram Backup: could not prepare %1").arg(path));
		controller->showToast(Translated(
			"Could not send the backup.",
			"Не удалось отправить копию."));
		return;
	}
	const auto count = int(contents.plugins.size());
	list.files.front().caption = TextWithTags{
		Translated("fuckgram backup", "Резервная копия fuckgram")
			+ u" · "_q
			+ date
			+ u" · "_q
			+ Translated("plugins: ", "плагинов: ")
			+ QString::number(count),
	};
	const auto history = session->data().history(session->user()->id);
	auto action = Api::SendAction(history);
	{
		// Plugins do not get to change or stop this message.
		const auto bypass = Plugins::BypassScope();
		session->api().sendFiles(
			std::move(list),
			SendMediaType::File,
			nullptr,
			action);
	}
	auto text = Translated(
		"Backup sent to Saved Messages.",
		"Копия отправлена в Избранное.");
	if (!contents.skipped.empty()) {
		auto names = QStringList();
		for (const auto &name : contents.skipped) {
			names.push_back(name);
		}
		text += u' ';
		text += Translated(
			"Not included (over 20 MB in all or unreadable): ",
			"Не вошли (больше 20 МБ вместе или не читаются): ")
			+ names.join(u", "_q);
	}
	controller->showToast(text);
}

} // namespace

bool IsBackupFile(const QString &path) {
	return path.endsWith(u".fgbackup"_q, Qt::CaseInsensitive);
}

void OfferRestore(
		not_null<Window::SessionController*> controller,
		const QString &path) {
	auto file = QFile(path);
	if (file.size() > kMaxBackupFile) {
		controller->showToast(Translated(
			"The backup file is too large.",
			"Файл копии слишком большой."));
		return;
	} else if (!file.open(QIODevice::ReadOnly)) {
		controller->showToast(Translated(
			"Could not open the backup file.",
			"Не удалось открыть файл копии."));
		return;
	}
	OfferRestoreData(controller, file.readAll());
}

} // namespace Fuckgram::Backup

void FuckgramBackupNow(not_null<Window::SessionController*> controller) {
	using Plugins::Flua::Translated;

	const auto host = Plugins::Flua::CurrentHost();
	const auto count = host ? int(host->pluginViews().size()) : 0;
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Translated(
			"Back up to Saved Messages",
			"Копия в Избранное")));
		box->setWidth(st::boxWideWidth);
		box->addRow(object_ptr<Ui::FlatLabel>(
			box,
			Translated(
				"fuckgram settings and installed plugins (",
				"Настройки fuckgram и установленные плагины (")
				+ QString::number(count)
				+ Translated(
					") go into one file in your Saved Messages. Open it "
					"on another computer to restore.\n\nSessions, keys, "
					"messages and the deleted messages database are "
					"never included.",
					") попадут в один файл в Избранном. Откройте его на "
					"другом компьютере, чтобы восстановить.\n\nСеансы, "
					"ключи, переписка и база удалённых сообщений в копию "
					"не попадают."),
			st::boxLabel));
		auto withSettings = (Ui::Checkbox*)nullptr;
		if (count > 0) {
			box->addSkip(st::boxMediumSkip);
			withSettings = box->addRow(object_ptr<Ui::Checkbox>(
				box,
				Translated(
					"Include plugin settings",
					"Добавить настройки плагинов"),
				true,
				st::defaultBoxCheckbox));
			box->addSkip(st::boxLittleSkip);
			box->addRow(object_ptr<Ui::FlatLabel>(
				box,
				Translated(
					"Plugin settings can hold tokens or passwords you "
					"typed into plugins. Anyone who gets the file can "
					"read them.",
					"В настройках плагинов могут быть токены или пароли, "
					"которые вы в них вводили. Их сможет прочитать любой, "
					"у кого окажется файл."),
				st::boxDividerLabel));
		}
		box->addButton(rpl::single(Translated("Back up", "Сохранить")), [=] {
			const auto with = withSettings && withSettings->checked();
			box->closeBox();
			Fuckgram::Backup::SendBackup(controller, with);
		});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void FuckgramRestoreFromFile(
		not_null<Window::SessionController*> controller) {
	using Plugins::Flua::Translated;

	const auto weak = base::make_weak(controller.get());
	FileDialog::GetOpenPath(
		Core::App().getFileDialogParent(),
		Translated("Restore from backup", "Восстановить из копии"),
		Translated("fuckgram backup", "Копия fuckgram")
			+ u" (*.fgbackup);;"_q
			+ FileDialog::AllFilesFilter(),
		[=](FileDialog::OpenResult &&result) {
			const auto strong = weak.get();
			if (!strong) {
				return;
			} else if (!result.paths.isEmpty()) {
				Fuckgram::Backup::OfferRestore(strong, result.paths.front());
			} else if (!result.remoteContent.isEmpty()) {
				Fuckgram::Backup::OfferRestoreData(
					strong,
					result.remoteContent);
			}
		});
}
