/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class HistoryItem;

namespace ChatHelpers {
class Show;
} // namespace ChatHelpers

namespace Ui {
class PopupMenu;
class Show;
} // namespace Ui

namespace Zengram {

// Called when the server says that a message was deleted. Returns true when
// the message is kept (and marked as deleted) instead of being destroyed.
[[nodiscard]] bool KeepDeletedMessage(not_null<HistoryItem*> item);
[[nodiscard]] bool IsDeletedKept(not_null<const HistoryItem*> item);

// Called before an edition replaces the text of a message.
void RememberEdit(
	not_null<HistoryItem*> item,
	const TextWithEntities &newText);
[[nodiscard]] bool HasEditHistory(not_null<const HistoryItem*> item);

void AddEditHistoryAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	std::shared_ptr<Ui::Show> show);

// "ID: 123" in the message menu, copies the id, when ids are shown.
void AddMessageIdAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item);

// "Remind": forwards the message to Saved Messages as a scheduled message,
// so Telegram itself notifies at the chosen time, on every device.
void AddRemindAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item,
	std::shared_ptr<ChatHelpers::Show> show);

} // namespace Zengram
