/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Window {
class Controller;
} // namespace Window

namespace Zengram {

// The whole window is in runes, then the light turns them into the text. The
// last runes stay until the answer: to turn on the rune theme or not. Shown
// once to everyone, in any theme.
void ScheduleRuneAwakening(not_null<Window::Controller*> window);
void ShowRuneAwakening(not_null<Window::Controller*> window);

} // namespace Zengram
