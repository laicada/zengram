/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Zengram {

// Local client options. They are kept in tdata/zengram.json, apart from
// the upstream settings, so that merging upstream stays simple.
enum class Option {
	GhostRead,    // Don't send read receipts.
	GhostOnline,  // Always appear offline.
	GhostTyping,  // Don't send "typing..." and other send actions.
	GhostStories, // Don't mark stories as viewed.
	KeepDeleted,  // Keep messages that others delete.
	KeepEdits,    // Remember previous versions of edited messages.
	HideAds,      // Don't request sponsored messages.
	WindowOnTop,  // Keep the main window above other windows.
};

[[nodiscard]] bool Enabled(Option option);
void SetEnabled(Option option, bool enabled);
[[nodiscard]] rpl::producer<bool> EnabledValue(Option option);

// Zengram's own strings are not in the cloud language packs, so they are
// chosen here: Russian for a Russian interface, else English.
[[nodiscard]] QString Tr(const char *english, const char *russian);

// Starts app-wide helpers (usage counter, window on top). Safe to call more
// than once.
void StartApp();

// Seconds of active use today, updated every minute.
[[nodiscard]] rpl::producer<int> UsageTodayValue();
[[nodiscard]] QString FormatUsage(int seconds);

} // namespace Zengram
