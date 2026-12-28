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

// Nothing about the rain is shown and it can't be turned on before the event.
[[nodiscard]] bool RainRevealed();

// A few days of rain in the chats of everyone, with any theme.
[[nodiscard]] bool RainEventGoing(); // Even if it is turned off here.
[[nodiscard]] rpl::producer<bool> RainEventGoingValue();

// 0. without the rain, 1. for the usual one.
[[nodiscard]] float64 RainEventLevel();

// The same for the rain theme, less than 1. only while it shows the opening.
[[nodiscard]] float64 RainThemeLevel();

// Time since the first drop if the rain started just now, not to be missed.
[[nodiscard]] std::optional<crl::time> RainOpeningPassed();

// The rain theme can show the opening too.
void ShowRainOpening();

// A chat is on the screen. The first drop falls when it happens for the first
// time during the event, so that nobody misses the beginning.
void RainEventShown();

// The event was on the screen, so the theme can be offered after it.
void RainEventWatched();

// Once after the event.
void ScheduleRainOffer(not_null<Window::Controller*> window);

// The whole event in a couple of minutes, only for test versions.
[[nodiscard]] bool RainPreviewAvailable();
void PreviewRainEvent();

} // namespace Zengram
