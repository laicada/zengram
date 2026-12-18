/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Main {
class SessionShow;
} // namespace Main

namespace Ui {
class InputField;
} // namespace Ui

namespace Zengram {

// Adds "Translate to..." to the field's context menu: the text is sent to
// the same translator as "Translate" on messages (Telegram's own, unless
// another one is chosen in the experimental settings) and replaced with
// the translation. Ctrl+Z brings the original back.
void InitFieldTranslate(
	std::shared_ptr<Main::SessionShow> show,
	not_null<Ui::InputField*> field);

} // namespace Zengram
