/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Zengram {

// Hides the window, lets the user drag a rectangle on the screen and opens
// the send box for that peer with the picture of the chosen area.
void StartAreaScreenshot(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

} // namespace Zengram
