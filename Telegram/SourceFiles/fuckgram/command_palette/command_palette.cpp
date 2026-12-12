/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/command_palette/command_palette.h"

#include "fuckgram/command_palette/command_palette_box.h"
#include "ayu/ayu_settings.h"
#include "ayu/ui/settings/settings_main.h"
#include "base/weak_qptr.h"
#include "boxes/contacts_box.h"
#include "calls/calls_box_controller.h"
#include "core/application.h"
#include "core/shortcuts.h"
#include "data/data_folder.h"
#include "data/data_peer.h"
#include "data/data_user.h"
#include "dialogs/dialogs_key.h"
#include "fuckgram/backup/fuckgram_backup.h"
#include "fuckgram/notes/fuckgram_notes_ui.h"
#include "fuckgram/saved_search/saved_search_box.h"
#include "history/history.h"
#include "info/downloads/info_downloads_widget.h"
#include "info/info_memento.h"
#include "menu/menu_mark_as_read.h"
#include "plugins/runtime/flua_runtime.h"
#include "data/data_session.h"
#include "dialogs/dialogs_main_list.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/mtproto_dc_options.h"
#include "plugins/plugins_hooks.h"
#include "plugins/ui/plugins_catalog.h"
#include "storage/storage_domain.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/box_content.h"
#include "ui/widgets/fields/input_field.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_ayu_icons.h"
#include "styles/style_menu_icons.h"

#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>

namespace Fuckgram::CommandPalette {
namespace {

using Controller = not_null<Window::SessionController*>;

[[nodiscard]] std::vector<Command> &Registry() {
	static auto result = std::vector<Command>();
	return result;
}

[[nodiscard]] base::weak_qptr<Ui::BoxContent> &Opened() {
	static auto result = base::weak_qptr<Ui::BoxContent>();
	return result;
}

[[nodiscard]] QStringList Words(std::initializer_list<const char*> list) {
	auto result = QStringList();
	result.reserve(int(list.size()));
	for (const auto word : list) {
		result.push_back(QString::fromUtf8(word));
	}
	return result;
}

void ShowState(Controller controller, const QString &title, bool on) {
	controller->showToast(title
		+ u": "_q
		+ (on
			? tr::fg_command_palette_on(tr::now)
			: tr::fg_command_palette_off(tr::now)));
}

void RegisterBuiltIns() {
	Register({
		.id = u"app.settings"_q,
		.title = [] { return tr::lng_menu_settings(tr::now); },
		.keywords = Words({
			"settings", "preferences", "options",
			"настройки", "параметры" }),
		.icon = &st::menuIconSettings,
		.callback = [](Controller controller) {
			controller->showSettings();
		},
	});
	Register({
		.id = u"app.fuckgram_settings"_q,
		.title = [] { return tr::fg_command_palette_fuckgram(tr::now); },
		.keywords = Words({
			"fuckgram", "ayugram", "ayu", "settings",
			"настройки", "факкграм", "аюграм" }),
		.icon = &st::menuIconCustomize,
		.callback = [](Controller controller) {
			controller->showSettings(Settings::AyuMain::Id());
		},
	});
	Register({
		.id = u"app.plugins"_q,
		.title = [] { return tr::fg_plugins(tr::now); },
		.keywords = Words({
			"plugins", "lua", "extensions", "addons",
			"плагины", "расширения", "дополнения" }),
		.icon = &st::menuIconBotCommands,
		.callback = [](Controller controller) {
			Plugins::OpenPluginManager(controller);
		},
		.available = [](Controller) {
			return Plugins::HasPluginManager();
		},
	});
	Register({
		.id = u"app.plugin_catalog"_q,
		.title = [] { return tr::fg_command_palette_catalog(tr::now); },
		.keywords = Words({
			"catalog", "plugins", "store", "install",
			"каталог", "плагины", "магазин", "установить" }),
		.icon = &st::menuIconBotCommands,
		.callback = [](Controller controller) {
			controller->showSettings(Settings::PluginsCatalogId());
		},
		.available = [](Controller) {
			return Plugins::HasPluginManager();
		},
	});
	Register({
		.id = u"ayu.ghost_mode"_q,
		.title = [] { return tr::ayu_GhostModeToggle(tr::now); },
		.keywords = Words({
			"ghost", "invisible", "offline", "hidden",
			"призрак", "невидимка", "режим призрака", "оффлайн" }),
		.icon = &st::ayuGhostIcon,
		.callback = [](Controller controller) {
			auto &ghost = AyuSettings::ghost(&controller->session());
			const auto now = !ghost.isGhostModeActive();
			ghost.setGhostModeEnabled(now);
			ShowState(controller, tr::ayu_GhostModeToggle(tr::now), now);
		},
		.toggled = [](Controller controller) {
			return AyuSettings::ghost(
				&controller->session()).isGhostModeActive();
		},
	});
	Register({
		.id = u"ayu.streamer_mode"_q,
		.title = [] { return tr::ayu_StreamerModeToggle(tr::now); },
		.keywords = Words({
			"streamer", "stream", "hide", "screen",
			"стример", "трансляция", "стрим", "скрыть" }),
		.icon = &st::ayuStreamerModeMenuIcon,
		.callback = [](Controller controller) {
			auto &settings = AyuSettings::getInstance();
			const auto now = !settings.streamerMode();
			settings.setStreamerMode(now);
			ShowState(controller, tr::ayu_StreamerModeToggle(tr::now), now);
		},
		.toggled = [](Controller) {
			return AyuSettings::getInstance().streamerMode();
		},
	});
	Register({
		.id = u"app.saved_messages"_q,
		.title = [] { return tr::lng_saved_messages(tr::now); },
		.keywords = Words({
			"saved", "favorites", "bookmarks", "notes",
			"избранное", "сохранённые", "сохраненные", "закладки" }),
		.icon = &st::menuIconSavedMessages,
		.callback = [](Controller controller) {
			controller->showPeerHistory(controller->session().user()->id);
		},
	});
	Register({
		.id = u"chat.jump_to_date"_q,
		.title = [] {
			return Plugins::Flua::Translated(
				"Jump to date",
				"Перейти к дате");
		},
		.keywords = Words({
			"date", "calendar", "jump", "day", "go to",
			"дата", "календарь", "перейти", "день", "число" }),
		.icon = &st::menuIconSchedule,
		.callback = [](Controller controller) {
			if (const auto history = controller->activeChatCurrent().history()) {
				controller->showCalendar({
					.chat = Dialogs::Key(history),
					.date = QDate::currentDate(),
				});
			}
		},
		.available = [](Controller controller) {
			return controller->activeChatCurrent().history() != nullptr;
		},
	});
	Register({
		.id = u"chat.mark_read"_q,
		.title = [] { return tr::lng_context_mark_read(tr::now); },
		.keywords = Words({
			"read", "mark", "unread",
			"прочитать", "прочитано", "непрочитанные", "отметить" }),
		.icon = &st::menuIconMarkRead,
		.callback = [](Controller controller) {
			if (const auto thread = controller->activeChatCurrent().thread()) {
				MarkAsReadMenu::MarkAsReadThread(thread);
			}
		},
		.available = [](Controller controller) {
			const auto thread = controller->activeChatCurrent().thread();
			return thread && MarkAsReadMenu::IsUnreadThread(thread);
		},
	});
	Register({
		.id = u"app.mark_all_read"_q,
		.title = [] { return tr::lng_context_mark_read_all(tr::now); },
		.keywords = Words({
			"read all", "mark all", "unread",
			"прочитать все", "прочитать всё", "отметить все", "непрочитанные" }),
		.icon = &st::menuIconMarkRead,
		.callback = [](Controller controller) {
			// Many chats at once: asked first, as the chat list menu does
			// for a lot of messages.
			const auto session = &controller->session();
			controller->show(Ui::MakeConfirmBox({
				.text = Plugins::Flua::Translated(
					"Mark all chats as read?",
					"Отметить все чаты прочитанными?"),
				.confirmed = [=](Fn<void()> close) {
					MarkAsReadMenu::MarkAsReadChatList(
						session->data().chatsList());
					close();
				},
				.confirmText = tr::lng_context_mark_read_all(tr::now),
			}));
		},
	});
	Register({
		.id = u"app.folder_tabs_left"_q,
		.title = [] { return tr::lng_filters_vertical(tr::now); },
		.keywords = Words({
			"folders", "tabs", "top", "left", "sidebar",
			"папки", "вкладки", "сверху", "слева", "панель" }),
		.icon = &st::menuIconShowInFolder,
		.callback = [](Controller controller) {
			auto &settings = Core::App().settings();
			const auto now = settings.chatFiltersHorizontal();
			settings.setChatFiltersHorizontal(!now);
			Core::App().saveSettingsDelayed();
			ShowState(controller, tr::lng_filters_vertical(tr::now), now);
		},
		.toggled = [](Controller) {
			return !Core::App().settings().chatFiltersHorizontal();
		},
	});
	Register({
		.id = u"app.downloads"_q,
		.title = [] { return tr::lng_downloads_section(tr::now); },
		.keywords = Words({
			"downloads", "downloaded", "files", "recent files",
			"загрузки", "скачанные", "файлы", "последние файлы" }),
		.icon = &st::menuIconDownload,
		.callback = [](Controller controller) {
			controller->showSection(
				Info::Downloads::Make(controller->session().user()));
		},
	});
	Register({
		.id = u"fuckgram.saved_search"_q,
		.title = [] { return tr::fg_saved_search(tr::now); },
		.keywords = Words({
			"deleted", "edited", "history", "search", "ayu",
			"удалённые", "удаленные", "изменённые", "история", "поиск" }),
		.icon = &st::menuIconSearch,
		.callback = [](Controller controller) {
			FuckgramShowSavedSearch(controller);
		},
	});
	Register({
		.id = u"fuckgram.note"_q,
		.title = [] {
			return Plugins::Flua::Translated(
				"Note on this chat",
				"Заметка к этому чату");
		},
		.keywords = Words({
			"note", "notes", "memo", "заметка", "заметки" }),
		.icon = &st::menuIconEdit,
		.callback = [](Controller controller) {
			if (const auto peer = controller->activeChatCurrent().peer()) {
				FuckgramEditNote(controller, peer);
			}
		},
		.available = [](Controller controller) {
			return controller->activeChatCurrent().peer() != nullptr;
		},
	});
	Register({
		.id = u"fuckgram.backup"_q,
		.title = [] {
			return Plugins::Flua::Translated(
				"Back up to Saved Messages",
				"Резервная копия в Избранное");
		},
		.keywords = Words({
			"backup", "export", "copy", "settings",
			"копия", "резервная", "бэкап", "настройки" }),
		.icon = &st::menuIconExport,
		.callback = [](Controller controller) {
			FuckgramBackupNow(controller);
		},
	});
	Register({
		.id = u"fuckgram.restore"_q,
		.title = [] {
			return Plugins::Flua::Translated(
				"Restore from a backup file",
				"Восстановить из резервной копии");
		},
		.keywords = Words({
			"restore", "import", "backup",
			"восстановить", "импорт", "копия" }),
		.icon = &st::menuIconRestore,
		.callback = [](Controller controller) {
			FuckgramRestoreFromFile(controller);
		},
	});
	Register({
		.id = u"app.archive"_q,
		.title = [] { return tr::lng_archived_name(tr::now); },
		.keywords = Words({ "archive", "archived", "архив" }),
		.icon = &st::menuIconArchive,
		.callback = [](Controller controller) {
			const auto folder = controller->session().data().folderLoaded(
				Data::Folder::kId);
			if (folder) {
				controller->openFolder(folder);
				controller->window().hideSettingsAndLayer();
			}
		},
		.available = [](Controller controller) {
			const auto folder = controller->session().data().folderLoaded(
				Data::Folder::kId);
			return folder && !folder->chatsList()->empty();
		},
	});
	Register({
		.id = u"app.night_mode"_q,
		.title = [] { return tr::lng_menu_night_mode(tr::now); },
		.keywords = Words({
			"night", "dark", "theme", "light",
			"ночной", "тёмная", "темная", "тема", "светлая" }),
		.icon = &st::menuIconNightMode,
		.callback = [](Controller controller) {
			if (Window::Theme::Background()->editingTheme()) {
				controller->show(Ui::MakeInformBox(
					tr::lng_theme_editor_cant_change_theme()));
				return;
			}
			Window::Theme::ToggleNightModeWithConfirmation(
				&controller->window(),
				[] {
					Window::Theme::ToggleNightMode();
					Window::Theme::KeepApplied();
				});
		},
		.toggled = [](Controller) {
			return Window::Theme::IsNightMode();
		},
	});
	Register({
		.id = u"app.lock"_q,
		.title = [] { return tr::lng_shortcuts_lock(tr::now); },
		.keywords = Words({
			"lock", "passcode", "password",
			"блокировка", "заблокировать", "код-пароль", "пароль" }),
		.icon = &st::menuIconLock,
		.callback = [](Controller) {
			Core::App().maybeLockByPasscode();
		},
		.available = [](Controller) {
			return !Core::App().passcodeLocked()
				&& Core::App().domain().local().hasLocalPasscode();
		},
	});
	Register({
		.id = u"app.add_account"_q,
		.title = [] { return tr::lng_menu_add_account(tr::now); },
		.keywords = Words({
			"account", "login", "sign in", "add",
			"аккаунт", "добавить", "войти" }),
		.icon = &st::menuIconAddAccount,
		.callback = [](Controller controller) {
			Core::App().setActivePrimaryWindow(&controller->window());
			Core::App().domain().addActivated(MTP::Environment{});
		},
		.available = [](Controller) {
			const auto &domain = Core::App().domain();
			return int(domain.accounts().size()) < domain.maxAccounts();
		},
	});
	Register({
		.id = u"app.contacts"_q,
		.title = [] { return tr::lng_menu_contacts(tr::now); },
		.keywords = Words({ "contacts", "people", "контакты", "люди" }),
		.icon = &st::menuIconUserShow,
		.callback = [](Controller controller) {
			controller->show(PrepareContactsBox(controller));
		},
	});
	Register({
		.id = u"app.calls"_q,
		.title = [] { return tr::lng_menu_calls(tr::now); },
		.keywords = Words({ "calls", "phone", "звонки", "вызовы" }),
		.icon = &st::menuIconPhone,
		.callback = [](Controller controller) {
			::Calls::ShowCallsBox(controller);
		},
	});
	Register({
		.id = u"app.new_group"_q,
		.title = [] { return tr::lng_create_group_title(tr::now); },
		.keywords = Words({
			"new group", "create", "group",
			"создать группу", "новая группа", "группа" }),
		.icon = &st::menuIconGroups,
		.callback = [](Controller controller) {
			controller->showNewGroup();
		},
	});
	Register({
		.id = u"app.new_channel"_q,
		.title = [] { return tr::lng_create_channel_title(tr::now); },
		.keywords = Words({
			"new channel", "create", "channel",
			"создать канал", "новый канал", "канал" }),
		.icon = &st::menuIconChannel,
		.callback = [](Controller controller) {
			controller->showNewChannel();
		},
	});
}

[[nodiscard]] bool ToggleInActiveWindow() {
	if (Core::App().passcodeLocked()) {
		return false;
	}
	const auto window = Core::App().activeWindow();
	const auto controller = window ? window->sessionController() : nullptr;
	if (!controller) {
		return false;
	}
	Toggle(controller);
	return true;
}

[[nodiscard]] bool IsEditLinkKey(not_null<QKeyEvent*> e) {
	// The same check the text field does for its formatting keys.
	const auto searchKey = (e->modifiers() | e->key())
		& ~(Qt::KeypadModifier | Qt::GroupSwitchModifier);
	const auto events = QKeySequence(searchKey);
	return Ui::kEditLinkSequence.matches(events) == QKeySequence::ExactMatch;
}

// The text field that has the focus: its inner text edit is focused.
[[nodiscard]] Ui::InputField *FocusedField() {
	const auto focus = QApplication::focusWidget();
	if (!focus) {
		return nullptr;
	} else if (const auto field = dynamic_cast<Ui::InputField*>(focus)) {
		return field;
	}
	const auto parent = focus->parentWidget();
	return parent ? dynamic_cast<Ui::InputField*>(parent) : nullptr;
}

} // namespace

void Register(Command command) {
	auto &list = Registry();
	const auto i = command.id.isEmpty()
		? end(list)
		: ranges::find(list, command.id, &Command::id);
	if (i != end(list)) {
		*i = std::move(command);
	} else {
		list.push_back(std::move(command));
	}
}

void Unregister(const QString &id) {
	auto &list = Registry();
	list.erase(
		ranges::remove(list, id, &Command::id),
		end(list));
}

const std::vector<Command> &Commands() {
	return Registry();
}

void Start(rpl::lifetime &lifetime) {
	static auto started = false;
	if (std::exchange(started, true)) {
		return;
	}
	EnsureTranslations();
	RegisterBuiltIns();

	Shortcuts::Requests(
	) | rpl::on_next([](not_null<Shortcuts::Request*> request) {
		using Command = Shortcuts::Command;
		request->check(Command::CommandPalette) && request->handle([] {
			return ToggleInActiveWindow();
		});
	}, lifetime);
}

void Toggle(not_null<Window::SessionController*> controller) {
	if (const auto box = Opened().get()) {
		Opened() = base::weak_qptr<Ui::BoxContent>();
		box->closeBox();
		return;
	}
	EnsureTranslations();
	Opened() = controller->show(MakeBox(controller));
}

void FilterShortcutOverride(not_null<QKeyEvent*> e) {
	if (IsEditLinkKey(e) && FocusedField()) {
		// The field gets a plain key press, FilterKeyPress() decides.
		// Without this its own Ctrl+K and the palette shortcut would be
		// ambiguous and Qt would alternate between them.
		e->accept();
	}
}

bool FilterKeyPress(not_null<QKeyEvent*> e) {
	if (!IsEditLinkKey(e)) {
		return false;
	}
	const auto field = FocusedField();
	if (!field) {
		return false;
	} else if (!field->markdownEnabledState().disabled()
		&& (field->textCursor().hasSelection()
			|| field->hasCurrentMarkdownLink())) {
		return false; // Ctrl+K makes a link of the selection.
	}
	using Command = Shortcuts::Command;
	if (!Shortcuts::MatchesCommand(e, Command::CommandPalette)) {
		return false;
	} else if (e->isAutoRepeat()) {
		return true; // Holding the keys should not blink the palette.
	}
	return Shortcuts::Launch(Command::CommandPalette);
}

void EnsureTranslations() {
	if (!Lang::GetInstance().id().startsWith(u"ru"_q)) {
		return;
	}
	const auto set = [](const char *key, const char *value) {
		Lang::GetInstance().resetValue(QByteArray(key));
		Lang::GetInstance().applyValue(QByteArray(key), QByteArray(value));
	};
	set("fg_command_palette", "Быстрые действия");
	set("fg_command_palette_placeholder", "Действия и чаты");
	set("fg_command_palette_empty", "Ничего не найдено");
	set("fg_command_palette_fuckgram", "Настройки fuckgram");
	set("fg_command_palette_catalog", "Каталог плагинов");
	set("fg_command_palette_switch_account", "Переключиться на {name}");
	set("fg_command_palette_account", "Аккаунт");
	set("fg_command_palette_chat", "Чат");
	set("fg_command_palette_plugin", "Плагин: {name}");
	set("fg_command_palette_on", "вкл.");
	set("fg_command_palette_off", "выкл.");
	set("fg_command_palette_hint", "↑↓ выбрать    ↵ открыть    Esc закрыть");
	set("fg_command_palette_group_actions", "Действия");
	set("fg_command_palette_group_plugins", "Плагины");
	set("fg_command_palette_group_accounts", "Аккаунты");
	set("fg_command_palette_group_chats", "Чаты");
}

} // namespace Fuckgram::CommandPalette
