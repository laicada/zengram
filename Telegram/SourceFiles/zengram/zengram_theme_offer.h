/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Window {
class Controller;
} // namespace Window

namespace Window::Theme {
enum class EmbeddedType;
} // namespace Window::Theme

namespace Zengram {

void TurnThemeOn(Window::Theme::EmbeddedType type);

// Nothing is over the chats and the person looks at them.
[[nodiscard]] bool CanOfferTheme(not_null<Window::Controller*> window);

struct ThemeOffer {
	Fn<void(QPainter&, QRectF)> picture;
	QString title;
	QString about;
	QString accept;
	Fn<void(bool)> done; // Called however the box is closed.
};
void ThemeOfferBox(not_null<Ui::GenericBox*> box, ThemeOffer offer);

} // namespace Zengram
