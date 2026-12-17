/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

namespace Window {
class SessionController;
} // namespace Window

namespace Zengram {

// Called once a session is created: starts per-account watchers.
void StartSession(not_null<Main::Session*> session);

// Adds Zengram items to a chat or profile menu.
void FillPeerMenu(
	not_null<PeerData*> peer,
	not_null<Window::SessionController*> controller,
	const Ui::Menu::MenuCallback &addAction);

} // namespace Zengram
