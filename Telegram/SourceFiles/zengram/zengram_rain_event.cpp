/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_rain_event.h"

#include "base/call_delayed.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "mainwindow.h"
#include "ui/layers/generic_box.h"
#include "window/themes/window_themes_embedded.h"
#include "window/window_controller.h"
#include "zengram/zengram_look.h"
#include "zengram/zengram_rain_paint.h"
#include "zengram/zengram_rune_theme.h"
#include "zengram/zengram_settings.h"
#include "zengram/zengram_theme_offer.h"
#include "zengram/zengram_version.h"

namespace Zengram {
namespace {

constexpr auto kDay = TimeId(24 * 60 * 60);

// THE DATE OF THE EVENT. Seconds since 1970 in UTC, for example what
// `date -d '2027-01-08 20:00 Europe/Kyiv' +%s` prints. No event while it is
// zero.
constexpr auto kEventStart = TimeId(1798452000); // 2026-12-28 13:00 Moscow.
constexpr auto kEventLength = 7 * kDay;

constexpr auto kOfferLimit = 14 * kDay;
constexpr auto kOfferDelay = crl::time(3000);

constexpr auto kFirstDrops = crl::time(6200); // Only single drops.
constexpr auto kOpening = crl::time(60 * 1000);
constexpr auto kEnding = crl::time(60 * 1000);
constexpr auto kShortOpening = crl::time(3000);
constexpr auto kSwitching = crl::time(1500);

constexpr auto kPreviewLength = TimeId(120);
constexpr auto kPreviewEnding = crl::time(12 * 1000);

constexpr auto kMaxCheckDelay = crl::time(30 * 1000);

struct Event {
	TimeId start = 0;
	TimeId till = 0;
	bool preview = false;
};

[[nodiscard]] float64 Part(crl::time passed, crl::time duration) {
	return std::clamp(passed / float64(duration), 0., 1.);
}

[[nodiscard]] float64 OpeningLevel(crl::time passed) {
	return Part(passed - kFirstDrops, kOpening - kFirstDrops);
}

class Schedule final {
public:
	Schedule();

	[[nodiscard]] const Event &event() const {
		return _event;
	}
	[[nodiscard]] rpl::producer<bool> goingValue() const {
		return _going.value();
	}
	[[nodiscard]] bool going() const {
		return _going.current();
	}
	[[nodiscard]] float64 level() const;
	[[nodiscard]] std::optional<crl::time> openingPassed() const;

	void shown();
	void preview();
	void endPreview();

private:
	void check();

	Event _event{ .start = kEventStart, .till = kEventStart + kEventLength };
	rpl::variable<bool> _going = false;
	crl::time _till = 0; // In crl::now(), like the others.
	std::optional<crl::time> _opened; // Waits for someone to look.
	bool _seenBefore = false; // Zengram was restarted during the event.
	bool _enabled = true;
	crl::time _switched = 0;
	base::Timer _timer;
	rpl::lifetime _lifetime;

};

Schedule::Schedule()
: _enabled(Enabled(Option::RainEvent))
, _timer([=] { check(); }) {
	EnabledValue(
		Option::RainEvent
	) | rpl::skip(1) | rpl::on_next([=](bool enabled) {
		_enabled = enabled;
		_switched = crl::now();
	}, _lifetime);
	check();
}

void Schedule::check() {
	if (!_event.start) {
		return;
	}
	const auto now = base::unixtime::now();
	if (now < _event.start) {
		_going = false;
	} else if (now < _event.till) {
		_till = crl::now() + (_event.till - now) * crl::time(1000);
		_going = true;
	} else {
		_going = false;
		return;
	}
	const auto next = (now < _event.start) ? _event.start : _event.till;
	_timer.callOnce(std::clamp(
		(next - now) * crl::time(1000),
		crl::time(1000),
		kMaxCheckDelay));
}

void Schedule::shown() {
	if (going() && _enabled && !_opened) {
		_opened = crl::now();
		_seenBefore = !_event.preview && (RainEventSeen() == _event.start);
	}
}

void Schedule::preview() {
	const auto now = base::unixtime::now();
	_going = false;
	_opened = std::nullopt;
	_event = Event{
		.start = now,
		.till = now + kPreviewLength,
		.preview = true,
	};
	check();
}

void Schedule::endPreview() {
	if (_event.preview) {
		_opened = std::nullopt;
		_event = Event{
			.start = kEventStart,
			.till = kEventStart + kEventLength,
		};
		check();
	}
}

float64 Schedule::level() const {
	if (!going() || !_opened) {
		return 0.;
	}
	const auto now = crl::now();
	const auto opening = _seenBefore
		? Part(now - *_opened, kShortOpening)
		: OpeningLevel(now - *_opened);
	const auto ending = Part(
		_till - now,
		_event.preview ? kPreviewEnding : kEnding);
	const auto switching = _switched
		? Part(now - _switched, kSwitching)
		: 1.;
	return std::min(opening, ending)
		* (_enabled ? switching : (1. - switching))
		* ((_enabled || _switched) ? 1. : 0.);
}

std::optional<crl::time> Schedule::openingPassed() const {
	if (!going() || !_enabled || !_opened || _seenBefore) {
		return std::nullopt;
	}
	const auto passed = crl::now() - *_opened;
	return (passed < kOpening)
		? std::make_optional(passed)
		: std::nullopt;
}

[[nodiscard]] Schedule &Current() {
	static const auto result = new Schedule(); // Outlives all the widgets.
	return *result;
}

[[nodiscard]] crl::time &ThemeOpening() {
	static auto result = crl::time(0);
	return result;
}

void OfferBox(not_null<Ui::GenericBox*> box) {
	ThemeOfferBox(box, {
		.picture = [](QPainter &p, QRectF rect) {
			const auto color = RuneColor();
			const auto unit = RuneUnit();
			p.setRenderHint(QPainter::Antialiasing);
			const std::array<std::array<float64, 3>, 7> streaks = {{
				{ -34., 0.30, 0.35 },
				{ -23., 0.02, 0.55 },
				{ -12., 0.38, 0.45 },
				{ 0., 0.10, 0.85 },
				{ 11., 0.45, 0.45 },
				{ 22., 0.08, 0.50 },
				{ 33., 0.34, 0.33 },
			}};
			for (const auto &[left, top, height] : streaks) {
				auto faded = color;
				faded.setAlphaF(0.25 + 0.75 * height);
				RainPaint::PaintStreak(
					p,
					rect.center().x() + left * unit,
					rect.top() + top * rect.height(),
					height * rect.height(),
					2.2 * unit,
					faded);
			}
		},
		.title = Tr("The rain is over", "Дождь прошёл"),
		.about = Tr(
			"You can keep it with the rain theme: it will rain in every chat "
			"and answer to what happens there.",
			"Его можно оставить вместе с темой дождя: он будет идти в каждом "
			"чате и отвечать на переписку."),
		.accept = Tr("Turn on the rain theme", "Включить тему дождя"),
		.done = [](bool on) {
			if (on) {
				TurnThemeOn(Window::Theme::EmbeddedType::Rain);
			}
		},
	});
}

[[nodiscard]] bool OfferNeeded() {
	const auto &event = Current().event();
	if (!event.start || Current().going()) {
		return false;
	} else if (event.preview) {
		return (RainEventOffered() != event.start);
	}
	const auto now = base::unixtime::now();
	return (now >= event.till)
		&& (now < event.till + kOfferLimit)
		&& (RainEventSeen() == event.start)
		&& (RainEventOffered() != event.start)
		&& Enabled(Option::RainEvent); // Turned off means no more rain.
}

void WaitForOffer(not_null<Window::Controller*> window) {
	base::call_delayed(kOfferDelay, window->widget(), [=] {
		if (!OfferNeeded()) {
			return;
		} else if (!CanOfferTheme(window)) {
			WaitForOffer(window);
			return;
		}
		SetRainEventOffered(Current().event().start);
		Current().endPreview();
		if (!Look::RainTheme()) {
			window->show(Box(OfferBox));
		}
	});
}

} // namespace

bool RainRevealed() {
	return RainPreviewAvailable()
		|| (base::unixtime::now() >= kEventStart);
}

bool RainEventGoing() {
	return Current().going();
}

rpl::producer<bool> RainEventGoingValue() {
	return Current().goingValue();
}

float64 RainEventLevel() {
	return Current().level();
}

float64 RainThemeLevel() {
	const auto passed = RainOpeningPassed();
	return passed ? OpeningLevel(*passed) : 1.;
}

std::optional<crl::time> RainOpeningPassed() {
	if (!Look::RainTheme()) {
		return Current().openingPassed();
	}
	const auto started = ThemeOpening();
	const auto passed = crl::now() - started;
	return (started && passed < kOpening)
		? std::make_optional(passed)
		: std::nullopt;
}

void ShowRainOpening() {
	ThemeOpening() = crl::now();
}

void RainEventShown() {
	Current().shown();
}

void RainEventWatched() {
	const auto &event = Current().event();
	if (!event.preview) {
		SetRainEventSeen(event.start);
	}
}

void ScheduleRainOffer(not_null<Window::Controller*> window) {
	static auto waiting = QPointer<QWidget>();
	const auto widget = window->widget();
	if (!window->isPrimary() || waiting == widget.get()) {
		return;
	}
	waiting = widget.get();
	RainEventGoingValue() | rpl::filter([](bool going) {
		return going;
	}) | rpl::on_next([] {
		Look::RefreshThemeMarks(); // The theme was hidden till now.
	}, widget->lifetime());
	RainEventGoingValue() | rpl::filter([](bool going) {
		return !going;
	}) | rpl::on_next([=] {
		if (OfferNeeded()) {
			WaitForOffer(window);
		}
	}, widget->lifetime());
}

bool RainPreviewAvailable() {
	return QString::fromLatin1(ZengramVersionStr).count('.') > 2;
}

void PreviewRainEvent() {
	Current().preview();
}

} // namespace Zengram
