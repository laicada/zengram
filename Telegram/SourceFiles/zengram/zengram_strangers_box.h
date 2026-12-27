/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Window {
class SessionController;
} // namespace Window

namespace Zengram {

// Lightning rod: everyone who waits for "Let in" or "Block".
void ShowStrangersBox(not_null<Window::SessionController*> controller);

} // namespace Zengram
