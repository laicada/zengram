/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_translate.h"

#include "boxes/translate_box.h"
#include "main/session/session_show.h"
#include "lang/translate_provider.h"
#include "ui/boxes/choose_language_box.h"
#include "ui/text/text_entity.h"
#include "ui/widgets/fields/input_field.h"
#include "zengram/zengram_settings.h"

#include <QtWidgets/QMenu>

namespace Zengram {
namespace {

[[nodiscard]] LanguageId SavedTarget() {
	const auto code = TranslateTo();
	return code.isEmpty() ? LanguageId() : LanguageId::FromName(code);
}

void Translate(
		std::shared_ptr<Main::SessionShow> show,
		QPointer<Ui::InputField> field,
		LanguageId to) {
	if (!field) {
		return;
	}
	const auto original = field->getTextWithTags();
	if (original.text.trimmed().isEmpty()) {
		return;
	}
	auto provider = std::shared_ptr<Ui::TranslateProvider>(
		Ui::CreateTranslateProvider(&show->session()));
	const auto raw = provider.get();
	raw->request(Ui::TranslateProviderRequest{
		.text = TextWithEntities{
			original.text,
			TextUtilities::ConvertTextTagsToEntities(original.tags),
		},
	}, to, [=, keep = provider](Ui::TranslateProviderResult result) {
		if (!field) {
			return;
		} else if (!result.text || result.text->text.isEmpty()) {
			show->showToast(Tr(
				"Could not translate the text.",
				"Не получилось перевести текст."));
			return;
		} else if (field->getTextWithTags().text != original.text) {
			// The text was changed while we waited, keep the user's edit.
			return;
		}
		const auto &text = *result.text;
		field->setTextWithTags({
			text.text,
			TextUtilities::ConvertEntitiesToTextTags(text.entities),
		}, Ui::InputField::HistoryAction::NewEntry);
		field->setFocus();
		auto cursor = field->textCursor();
		cursor.movePosition(QTextCursor::End);
		field->setTextCursor(cursor);
	});
}

} // namespace

void InitFieldTranslate(
		std::shared_ptr<Main::SessionShow> show,
		not_null<Ui::InputField*> field) {
	const auto weak = QPointer<Ui::InputField>(field.get());
	field->addContextMenuHook([=](Ui::InputField::ContextMenuRequest request) {
		if (!Enabled(Option::TranslateOwn)
			|| !weak
			|| weak->getLastText().trimmed().isEmpty()) {
			return;
		}
		const auto menu = request.menu;
		menu->addSeparator();
		const auto saved = SavedTarget();
		if (saved.known()) {
			menu->addAction(
				Tr("Translate to ", "Перевести на: ")
					+ Ui::LanguageName(saved),
				[=] { Translate(show, weak, saved); });
		}
		menu->addAction(
			Tr("Translate to another language...", "Перевести на другой язык…"),
			[=] {
				show->showBox(Ui::ChooseTranslateToBox(
					saved.known() ? saved : LanguageId{ QLocale::English },
					[=](LanguageId id) {
						SetTranslateTo(id.twoLetterCode());
						Translate(show, weak, id);
					}));
			});
	});
}

} // namespace Zengram
