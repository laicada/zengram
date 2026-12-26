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

// "Cleanup": dead chats, channels that are not read for a long time and
// downloaded files by chat. Removes everything that was checked at once.
void ShowCleanupBox(not_null<Window::SessionController*> controller);

} // namespace Zengram
