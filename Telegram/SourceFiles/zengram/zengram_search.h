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

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Zengram {

// Extra filters for the global message search (all chats).
enum class SearchType : uchar {
	All,
	Links,
	Files,
	Voice,
	Media,
	Music,
};

enum class SearchPeriod : uchar {
	Any,
	Day,
	Week,
	Month,
	Year,
};

struct SearchFilters {
	SearchType type = SearchType::All;
	SearchPeriod period = SearchPeriod::Any;
	PeerData *from = nullptr;

	friend inline bool operator==(
		const SearchFilters &,
		const SearchFilters &) = default;
};

// Filters in effect for this session: empty unless the option is on.
[[nodiscard]] SearchFilters CurrentSearchFilters(
	not_null<Main::Session*> session);
[[nodiscard]] bool SearchFiltersActive(not_null<Main::Session*> session);
[[nodiscard]] rpl::producer<> SearchFiltersChanges();
void ResetSearchFilters();

[[nodiscard]] MTPMessagesFilter SearchFilterMTP(SearchType type);
[[nodiscard]] TimeId SearchMinDate(SearchPeriod period);

// Short description, like "Voice · week · Alex", empty when not active.
[[nodiscard]] QString SearchFiltersLabel(not_null<Main::Session*> session);

void FillSearchFiltersMenu(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller);

} // namespace Zengram
