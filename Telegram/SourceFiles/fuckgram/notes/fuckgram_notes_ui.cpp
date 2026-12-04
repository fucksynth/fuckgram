/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#include "fuckgram/notes/fuckgram_notes_ui.h"

#include "fuckgram/notes/fuckgram_notes.h"
#include "data/data_peer.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"

namespace Fuckgram::Notes {
namespace {

// How much of the note goes to the chat header.
constexpr auto kStatusPreviewLength = 80;

// Separates the note from the status: " · 📝 ".
[[nodiscard]] QString StatusMarker() {
	return QString::fromUtf8(" \xC2\xB7 \xF0\x9F\x93\x9D ");
}

void EditNoteBox(
		not_null<Ui::GenericBox*> box,
		not_null<PeerData*> peer) {
	EnsureTranslations();

	const auto current = Text(peer);
	box->setTitle(current.isEmpty() ? tr::fg_note_add() : tr::fg_note_edit());
	box->setWidth(st::boxWideWidth);

	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::fg_note_about(tr::now, lt_name, peer->name()),
		st::boxLabel));

	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::newGroupDescription,
		Ui::InputField::Mode::MultiLine,
		tr::fg_note_placeholder(),
		current));
	field->setSubmitSettings(Ui::InputField::SubmitSettings::CtrlEnter);
	Ui::AddLengthLimitLabel(field, kMaxLength);

	box->setFocusCallback([=] {
		field->setFocusFast();
		field->setCursorPosition(int(field->getLastText().size()));
	});

	const auto save = [=] {
		const auto text = field->getLastText();
		if (text.size() > kMaxLength) {
			field->showError();
			return;
		}
		Set(peer, text);
		box->closeBox();
	};
	field->submits() | rpl::on_next(save, field->lifetime());
	field->cancelled() | rpl::on_next([=] {
		box->closeBox();
	}, field->lifetime());

	box->addButton(tr::lng_settings_save(), save);
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	if (!current.isEmpty()) {
		box->addLeftButton(tr::fg_note_delete(), [=] {
			Remove(peer);
			box->closeBox();
		}, st::attentionBoxButton);
	}
}

} // namespace

void EnsureTranslations() {
	if (!Lang::GetInstance().id().startsWith(u"ru"_q)) {
		return;
	}
	const auto set = [](const char *key, const char *value) {
		Lang::GetInstance().resetValue(QByteArray(key));
		Lang::GetInstance().applyValue(QByteArray(key), QByteArray(value));
	};
	set("fg_note_label", "Личная заметка");
	set("fg_note_add", "Добавить заметку");
	set("fg_note_edit", "Изменить заметку");
	set("fg_note_delete", "Удалить заметку");
	set("fg_note_delete_sure", "Удалить заметку? Её нельзя будет вернуть.");
	set("fg_note_placeholder", "Заметка");
	set("fg_note_about", "{name}: эту заметку видите только вы. Она хранится на этом компьютере и никуда не отправляется.");
}

void ShowEditBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	controller->show(Box(EditNoteBox, peer));
}

void ShowDeleteBox(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	EnsureTranslations();
	controller->show(Ui::MakeConfirmBox({
		.text = tr::fg_note_delete_sure(),
		.confirmed = [=](Fn<void()> close) {
			Remove(peer);
			close();
		},
		.confirmText = tr::lng_box_delete(),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void FillPeerMenu(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer,
		const Ui::Menu::MenuCallback &addAction) {
	EnsureTranslations();
	const auto text = Has(peer)
		? tr::fg_note_edit(tr::now)
		: tr::fg_note_add(tr::now);
	addAction(text, [=] {
		ShowEditBox(controller, peer);
	}, &st::menuIconEdit);
}

QString DecorateStatus(not_null<PeerData*> peer, QString status) {
	const auto marker = StatusMarker();
	const auto icon = marker.mid(3); // "📝 ", used when there is no status.
	const auto already = status.indexOf(marker);
	if (already >= 0) {
		status = status.left(already);
	} else if (status.startsWith(icon)) {
		status = QString();
	}
	const auto text = Text(peer);
	if (text.isEmpty()) {
		return status;
	}
	auto line = text.section(QChar('\n'), 0, 0).trimmed();
	if (line.isEmpty()) {
		line = text.simplified();
	}
	if (line.size() > kStatusPreviewLength) {
		line = line.left(kStatusPreviewLength).trimmed()
			+ QString::fromUtf8("\xE2\x80\xA6");
	} else if (text.trimmed().contains(QChar('\n'))) {
		line += QString::fromUtf8(" \xE2\x80\xA6");
	}
	return status.isEmpty() ? (icon + line) : (status + marker + line);
}

rpl::producer<QString> LabelValue() {
	EnsureTranslations();
	return tr::fg_note_label();
}

} // namespace Fuckgram::Notes

void FuckgramEditNote(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	Fuckgram::Notes::ShowEditBox(controller, peer);
}
