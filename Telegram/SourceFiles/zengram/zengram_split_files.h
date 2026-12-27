/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "zengram/zengram_split_codec.h"

class HistoryItem;
struct MessageGroupId;

namespace Api {
struct SendAction;
} // namespace Api

namespace HistoryView {
class Element;
} // namespace HistoryView

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class PopupMenu;
class Show;
struct PreparedList;
} // namespace Ui

namespace Zengram {

// Files over the Telegram limit are sent as several messages, one for each
// part. The messages of one file form a group, like an album, so that they
// are selected, forwarded and deleted together, and look like one file.
// Files that are split already are always shown and joined, the option is
// only about sending.

void StartSplitFiles(not_null<Main::Session*> session);

// Takes the files over the limit out of the list and starts sending them.
void SendSplitFiles(Ui::PreparedList &list, const Api::SendAction &action);

// The group of a message with a part of a file, empty for all the others.
[[nodiscard]] MessageGroupId SplitGroupFor(not_null<HistoryItem*> item);
[[nodiscard]] bool IsSplitGroup(const MessageGroupId &groupId);
[[nodiscard]] bool IsSplitPart(not_null<const HistoryItem*> item);
[[nodiscard]] QString SplitFileName(not_null<const HistoryItem*> item);

// The parts may be sent hours apart, so only some of them may be on the
// screen. The file is shown at the first one that has a view.
void SplitViewCreated(not_null<const HistoryView::Element*> view);
void SplitViewRemoved(not_null<const HistoryView::Element*> view);
[[nodiscard]] bool SplitHasView(not_null<const HistoryItem*> item);

// A part that was sent by itself after the first one.
[[nodiscard]] bool IsSplitContinuation(not_null<const HistoryItem*> item);

struct SplitStatus {
	enum class State {
		Ready, // To be downloaded.
		Loading,
		LoadPaused,
		LoadWaiting, // For a part that is not sent yet.
		Joining,
		Saved,
		Sending,
		SendPaused,
	};
	State state = State::Ready;
	int64 done = 0;
	int64 total = 0;
	int part = 0; // That is being loaded or sent.
	int known = 0; // Zero when it is not known yet.
	int count = 0;

	[[nodiscard]] bool active() const {
		return (state == State::Loading)
			|| (state == State::Joining)
			|| (state == State::Sending);
	}
};
[[nodiscard]] SplitStatus ComputeSplitStatus(
	not_null<const HistoryItem*> item);

// The file is on the screen: finds out whether all its parts are here.
void SplitFileShown(not_null<const HistoryItem*> item);

void SplitFileClicked(not_null<HistoryItem*> item);

void AddSplitFileActions(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item);

} // namespace Zengram
