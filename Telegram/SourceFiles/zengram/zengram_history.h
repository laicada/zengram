/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class HistoryItem;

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

} // namespace Zengram
