/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;
class History;

namespace Data {
struct ItemNotification;
} // namespace Data

namespace Main {
class Session;
} // namespace Main

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

namespace Zengram {

// Lightning rod: chats of people you don't know are kept out of the chat
// list, without notifications and unread counters, until you let them in.
// Contacts, bots, service accounts and everyone you have ever written to are
// never taken away. All of it is only on this computer.
struct Stranger {
	PeerId peer = 0;
	MsgId lastId = 0; // The newest message we know of.
	MsgId seenId = 0; // The newest one when the list was opened.
	MsgId checkedId = 0; // There are no own messages up to this one.
	bool hasLink = false;
	bool forwarded = false;
	QString name; // To show before the chat is loaded.
};

// Also true for those who were blocked: they don't return to the chat list.
[[nodiscard]] bool IsStranger(not_null<const PeerData*> peer);

// Hidden by hand or a stranger.
[[nodiscard]] bool IsOffTheList(not_null<const PeerData*> peer);

// Everyone who waits for a decision, the newest first.
[[nodiscard]] std::vector<Stranger> Strangers(
	not_null<Main::Session*> session);
// With the blocked ones, for the search.
[[nodiscard]] std::vector<PeerId> AllStrangers(
	not_null<Main::Session*> session);
[[nodiscard]] rpl::producer<> StrangersChanges(
	not_null<Main::Session*> session);
[[nodiscard]] rpl::producer<int> StrangersCountValue(
	not_null<Main::Session*> session);

// Those who wrote after the list was opened.
[[nodiscard]] int UnseenStrangers(not_null<Main::Session*> session);
void MarkStrangersSeen(not_null<Main::Session*> session);

void LetStrangerIn(not_null<PeerData*> peer);
void BlockStranger(not_null<PeerData*> peer);
void UndoBlockStranger(not_null<PeerData*> peer);
[[nodiscard]] bool IsBlockedStranger(not_null<const PeerData*> peer);

void StartStrangers(not_null<Main::Session*> session);

// Called with fresh data of the chat from the server.
void CheckStranger(not_null<History*> history);

// True if the notification should not be shown now. When it is not known yet
// who writes, the notification is shown later if that is not a stranger.
[[nodiscard]] bool HoldStrangerNotification(
	const Data::ItemNotification &notification);

// "Let in" in the menu of a stranger's chat.
void AddLetInAction(
	not_null<History*> history,
	const Ui::Menu::MenuCallback &addAction);

} // namespace Zengram
