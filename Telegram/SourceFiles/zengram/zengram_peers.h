/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;
class History;
class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class PopupMenu;
} // namespace Ui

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

// Name history: called before a known user's name or username changes.
void RememberNameChange(
	not_null<PeerData*> peer,
	const QString &newName,
	const QString &newUsername);

// Quiet hours: notifications from these chats are silenced on schedule.
[[nodiscard]] bool IsQuietNow(not_null<PeerData*> peer);

// Local mute: messages from these people are hidden in groups, only here.
[[nodiscard]] bool IsSenderHidden(not_null<const HistoryItem*> item);
void AddHideSenderAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item);

// Silent chats: messages to them are sent without sound by default.
[[nodiscard]] bool IsSilentChat(not_null<PeerData*> peer);

// Local pins: chats kept on top of the list only on this computer,
// below the chats pinned on the server, without the server limit.
[[nodiscard]] bool IsLocallyPinned(
	not_null<Main::Session*> session,
	PeerId peer);
void AddLocalPinAction(
	not_null<History*> history,
	const Ui::Menu::MenuCallback &addAction);

} // namespace Zengram
