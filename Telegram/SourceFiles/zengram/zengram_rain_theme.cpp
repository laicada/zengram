/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_rain_theme.h"

#include "base/random.h"
#include "base/unixtime.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "ui/chat/chat_style.h"
#include "ui/chat/chat_style_radius.h"
#include "ui/chat/chat_theme.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/widgets/fields/input_field.h"
#include "window/themes/window_theme.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_look.h"
#include "zengram/zengram_rain_event.h"
#include "zengram/zengram_rune_theme.h"
#include "zengram/zengram_settings.h"

#include "styles/style_chat.h"

namespace Zengram {
namespace {

constexpr auto kMinStep = crl::time(12); // Not more often on fast screens.
constexpr auto kIdle = crl::time(500);
constexpr auto kMaxStep = crl::time(100);
constexpr auto kCoveredBelow = 14.; // Nothing falls into smaller gaps.

constexpr auto kTypedHold = crl::time(1500);
constexpr auto kTypingAfterOpen = crl::time(300); // A draft is not typing.
constexpr auto kCalm = 0.65; // Only a little less rain while typing.
constexpr auto kUsualPace = 1.;
constexpr auto kCalmPace = 3.;
constexpr auto kVoicePace = 7.;

constexpr auto kBoltInterval = crl::time(7000);
constexpr auto kSureBoltInterval = crl::time(1500); // Mentions, replies.

constexpr auto kGustLength = 110.;
constexpr auto kMaxWashes = 4;

constexpr auto kAppears = crl::time(620);
constexpr auto kMaxAppearing = 40;

constexpr auto kSeenLevel = 0.3;
constexpr auto kDimNight = 0.3;
constexpr auto kDimDay = 0.12;

constexpr auto kFirstDrops = std::array{
	crl::time(700),
	crl::time(2100),
	crl::time(3000),
	crl::time(3700),
	crl::time(4300),
	crl::time(4700),
	crl::time(5100),
	crl::time(5400),
	crl::time(5800),
	crl::time(6200),
};

enum class Mode {
	None,
	Event,
	Theme,
};

[[nodiscard]] bool Allowed() {
	return !anim::Disabled()
		&& !PowerSaving::On(PowerSaving::kChatBackground);
}

[[nodiscard]] Mode ModeNow() {
	return !Allowed()
		? Mode::None
		: Look::RainTheme()
		? Mode::Theme
		: RainEventGoing()
		? Mode::Event
		: Mode::None;
}

// Both people in a one-to-one chat see the same rain.
[[nodiscard]] uint32 SeedFor(not_null<History*> history) {
	const auto peer = history->peer;
	const auto mix = [](uint64 a, uint64 b) {
		auto value = a * 0x9E3779B97F4A7C15ULL + b;
		value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
		return uint32((value ^ (value >> 31)) >> 16);
	};
	if (!peer->isUser()) {
		return mix(peer->id.value, 0);
	}
	const auto [from, till] = std::minmax({
		uint64(peerToUser(peer->id).bare),
		uint64(peer->session().userId().bare),
	});
	return mix(from, till);
}

[[nodiscard]] QColor StreakColor() {
	return Look::RainTheme()
		? st::windowActiveTextFg->c
		: Window::Theme::IsNightMode()
		? QColor(198, 206, 217)
		: QColor(62, 82, 102);
}

[[nodiscard]] bool RepliesToMe(not_null<const HistoryItem*> item) {
	const auto reply = item->Get<HistoryMessageReply>();
	const auto to = reply ? reply->resolvedMessage.get() : nullptr;
	return to && to->out();
}

struct Appearing {
	base::flat_map<not_null<const HistoryItem*>, crl::time> items;
	Ui::Animations::Basic animation;
	bool painting = false;
};

[[nodiscard]] Appearing &AppearingItems() {
	static const auto result = new Appearing(); // Outlives the widgets.
	return *result;
}

void UpdateAppearing() {
	auto &state = AppearingItems();
	const auto now = crl::now();
	for (auto i = begin(state.items); i != end(state.items);) {
		const auto item = i->first;
		item->history()->owner().requestItemRepaint(item);
		if (anim::Disabled() || now - i->second >= kAppears) {
			i = state.items.erase(i);
		} else {
			++i;
		}
	}
	if (state.items.empty()) {
		state.animation.stop();
	}
}

// Parts of a logical pixel would stay not repainted along the edges.
[[nodiscard]] bool CanSkipCovered(not_null<QWidget*> widget) {
	const auto ratio = widget->devicePixelRatioF();
	return (ratio == int(ratio));
}

[[nodiscard]] std::vector<not_null<Rain*>> &Instances() {
	static auto result = std::vector<not_null<Rain*>>();
	return result;
}

} // namespace

Rain::Rain(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	Delegate delegate)
: _parent(parent)
, _controller(controller)
, _delegate(std::move(delegate))
, _timer([=] { tick(); })
, _animation([=] { tick(); }) {
	Instances().push_back(this);
	rpl::merge(
		Look::RainThemeValue(),
		RainEventGoingValue()
	) | rpl::filter([](bool on) {
		return on;
	}) | rpl::on_next([=] {
		wake();
	}, _lifetime);
}

Rain::~Rain() {
	auto &list = Instances();
	list.erase(ranges::remove(list, not_null<Rain*>(this)), end(list));
}

void Rain::wake() {
	if (!_animation.animating()) {
		setIdle();
	}
}

void Rain::setIdle() {
	_ticked = 0;
	_animation.stop();
	if (!_timer.isActive()) {
		_timer.callEach(kIdle);
	}
}

void Rain::chatOpened() {
	_opened = crl::now();
	_typed = 0;
}

void Rain::watchTyping() {
	const auto field = _delegate.field();
	if (_typingIn == field) {
		return;
	}
	_typingIn = field;
	_typingLifetime.destroy();
	if (!field) {
		return;
	}
	field->changes() | rpl::on_next([=] {
		const auto now = crl::now();
		if (now - _opened < kTypingAfterOpen) {
			return;
		}
		_typed = (_typingIn && !_typingIn->empty()) ? now : 0;
	}, _typingLifetime);
}

void Rain::refreshChat() {
	const auto history = _delegate.history();
	if (_weatherFor != history && history) {
		_weatherFor = history;
		_weather = RainPaint::WeatherFor(SeedFor(history));
	}
}

void Rain::addFirstDrops() {
	const auto passed = RainOpeningPassed().value_or(0);
	const auto was = std::exchange(_openingPassed, passed);
	for (const auto moment : kFirstDrops) {
		if (moment > was
			&& moment <= passed
			&& passed - moment < 2 * kIdle) {
			_field.addDrop();
		}
	}
}

std::optional<float64> Rain::voiceStrength() const {
	if (!Look::RainEffect(Look::Rain::Listen)) {
		return {};
	}
	using namespace Media::Player;
	const auto state = instance()->getState(AudioMsgId::Type::Voice);
	if (state.state != State::Playing || state.length <= 0) {
		return {};
	}
	const auto document = state.id.audio();
	const auto voice = document ? document->voice() : nullptr;
	const auto item = document
		? document->session().data().message(state.id.contextId())
		: nullptr;
	if (!voice
		|| !item
		|| item->history() != _delegate.history()
		|| voice->waveform.isEmpty()
		|| voice->waveform[0] < 0
		|| voice->wavemax <= 0) {
		return {};
	}
	const auto size = int(voice->waveform.size());
	const auto index = std::clamp(
		int(state.position * size / state.length),
		0,
		size - 1);
	const auto loud = std::min(
		voice->waveform[index] / float64(voice->wavemax),
		1.);
	return (loud < 0.08) ? 0.025 : (0.3 + 0.75 * loud);
}

QRegion Rain::coveredBy(const std::vector<RainBubble> &bubbles) const {
	auto result = QRegion();
	if (CanSkipCovered(_parent) && AppearingItems().items.empty()) {
		for (const auto &bubble : bubbles) {
			result += bubble.cover;
		}
	}
	return result;
}

void Rain::tick() {
	const auto now = crl::now();
	const auto mode = ModeNow();
	const auto area = _parent->isVisible() ? _delegate.area() : QRect();
	if (area.isEmpty() || !_controller->widget()->isActive()) {
		setIdle();
		return;
	} else if (mode == Mode::None && _field.empty()) {
		if (!Look::RainTheme() && !RainEventGoing()) {
			_field.clear();
			_ticked = 0;
			_animation.stop();
			_timer.cancel();
		} else {
			setIdle(); // Animations can be turned on again.
		}
		return;
	} else if (_ticked && now - _ticked < kMinStep) {
		return;
	}
	_timer.cancel();
	if (!_animation.animating()) {
		_animation.start();
	}
	refreshChat();
	watchTyping();

	const auto theme = (mode == Mode::Theme);
	auto frame = RainPaint::Frame{
		.size = QSizeF(area.size()),
		.weather = _weather,
		.pace = kUsualPace,
		.unit = RuneUnit(),
	};
	auto fading = false;
	if (mode == Mode::Event) {
		RainEventShown();
	}
	if (mode != Mode::None) {
		addFirstDrops();
		const auto level = theme ? RainThemeLevel() : RainEventLevel();
		fading = !theme && (level < 1.); // The whole background changes.
		if (RainStrengthOn()) {
			frame.weather.density = 1.; // The same in all chats.
			frame.strength = level * RainStrength() / 100.;
		} else {
			frame.strength = level * RainPaint::StrengthAt(
				_weather,
				float64(base::unixtime::now()));
		}
		if (!theme && level > kSeenLevel) {
			RainEventWatched();
		}
	}
	if (theme) {
		if (const auto voice = voiceStrength()) {
			frame.strength = *voice;
			frame.pace = kVoicePace;
		} else if (Look::RainEffect(Look::Rain::Calm)
			&& _typed
			&& now - _typed < kTypedHold) {
			frame.strength *= kCalm;
			frame.pace = kCalmPace;
		}
	}
	const auto bubbles = _delegate.bubbles();
	if (!theme || Look::RainEffect(Look::Rain::Hits)) {
		auto rects = std::vector<QRectF>();
		rects.reserve(bubbles.size());
		for (const auto &bubble : bubbles) {
			rects.push_back(bubble.rect.translated(-area.topLeft()));
		}
		frame.edges = RainPaint::EdgesOf(
			rects,
			kCoveredBelow * frame.unit);
	}
	const auto passed = _ticked ? std::min(now - _ticked, kMaxStep) : kMinStep;
	_ticked = now;
	_field.advance(frame, passed / 1000.);
	const auto changed = area.united(std::exchange(_area, area));
	const auto covered = coveredBy(bubbles);
	if (fading) {
		_covered = covered;
		_parent->update();
	} else {
		// What is not covered anymore still has to be cleaned.
		const auto was = std::exchange(_covered, covered);
		_parent->update(QRegion(changed) - covered.intersected(was));
	}
}

bool Rain::strikes(not_null<const HistoryItem*> item) {
	if (!Look::RainEffect(Look::Rain::Bolt)) {
		return false;
	}
	const auto now = crl::now();
	const auto sure = item->mentionsMe() || RepliesToMe(item);
	const auto interval = sure ? kSureBoltInterval : kBoltInterval;
	if (_struck && now - _struck < interval) {
		return false;
	} else if (!sure
		&& base::RandomIndex(100) >= Look::Current().rainBoltChance) {
		return false;
	}
	_struck = now;
	return true;
}

void Rain::itemAdded(not_null<const HistoryItem*> item) {
	if (ModeNow() != Mode::Theme
		|| item->isService()
		|| !_ticked) { // Nobody would see it.
		return;
	} else if (item->out()) {
		if (Look::RainEffect(Look::Rain::Gust)) {
			const auto length = int(item->originalText().text.size());
			_field.gust(0.3 + 0.7 * std::min(1., length / kGustLength));
		}
	} else if (strikes(item)) {
		_field.strike();
	}
}

void Rain::paint(QPainter &p, QRect clip) const {
	const auto visible = _area.intersected(clip);
	if (visible.isEmpty() || _field.empty()) {
		return;
	}

	// Bubbles aren't repainted with the rain, so their rounded corners should
	// stay without it. They could have moved since the last step.
	const auto covered = coveredBy(_delegate.bubbles());
	p.save();
	p.setClipRegion(QRegion(visible) - covered, Qt::IntersectClip);
	p.translate(_area.topLeft());
	_field.paint(p, StreakColor());
	p.restore();
}

bool Raining() {
	return (ModeNow() == Mode::Theme) || (RainEventLevel() > 0.);
}

void PaintRainBackground(
		QPainter &p,
		not_null<Window::SessionController*> controller,
		not_null<Ui::ChatTheme*> theme,
		QRect clip) {
	if (ModeNow() != Mode::Event) {
		return;
	}
	const auto level = RainEventLevel();
	if (level <= 0.) {
		return;
	}
	const auto night = Window::Theme::IsNightMode();
	const auto own = (theme != controller->defaultChatTheme().get())
		|| Window::Theme::IsNonDefaultBackground()
		|| Look::RuneTheme() // Has its own picture on the background.
		|| Ui::ZenEffects();
	auto color = own
		? QColor(0, 0, 0)
		: night
		? anim::color(st::windowBg->c, QColor(0, 0, 0), 0.35)
		: anim::color(st::windowBg->c, QColor(93, 115, 134), 0.2);
	color.setAlphaF(level * (!own ? 1. : night ? kDimNight : kDimDay));
	p.fillRect(clip, color);
}

void StartRainMessages(not_null<Main::Session*> session) {
	session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		AppearingItems().items.remove(item);
	}, session->lifetime());

	session->lifetime().add([=] {
		auto &items = AppearingItems().items;
		for (auto i = begin(items); i != end(items);) {
			if (&i->first->history()->session() == session) {
				i = items.erase(i);
			} else {
				++i;
			}
		}
	});
}

void RainMessageAppears(not_null<HistoryItem*> item) {
	auto &state = AppearingItems();
	if (!Look::RainEffect(Look::Rain::Born)
		|| anim::Disabled()
		|| item->isService()
		|| item->isScheduled()
		|| int(state.items.size()) >= kMaxAppearing) {
		return;
	}
	state.items[item] = crl::now();
	if (!state.animation.animating()) {
		state.animation.init(UpdateAppearing);
		state.animation.start();
	}
}

bool PaintRainMessage(
		QPainter &p,
		not_null<const HistoryView::Element*> view,
		const Ui::ChatPaintContext &context,
		Fn<void(QPainter&, const Ui::ChatPaintContext&)> paint) {
	auto &state = AppearingItems();
	if (state.items.empty() || state.painting) {
		return false;
	}
	const auto i = state.items.find(view->data());
	if (i == end(state.items)) {
		return false;
	}
	const auto progress = (crl::now() - i->second) / float64(kAppears);
	const auto visible = QRect(0, 0, view->width(), view->height()).intersected(
		context.clip);
	if (progress >= 1. || visible.isEmpty()) {
		return false;
	}
	const auto bubble = view->bubbleGeometry();
	const auto unit = RuneUnit();
	const auto ratio = style::DevicePixelRatio();
	const auto border = int(std::ceil(8 * unit));
	const auto around = bubble.marginsAdded(
		{ border, border, border, border }).intersected(context.clip);
	const auto shape = (view->unwrapped()
		|| view->bubbleless()
		|| around.isEmpty())
		? QImage()
		: RainPaint::Layer(around.size(), ratio, [&](QPainter &q) {
			q.translate(-around.topLeft());
			view->paintBubbleShape(q, context);
		});
	if (!shape.isNull() && view->drawBubble() && !context.bubblesPattern) {
		p.drawImage(around.topLeft(), shape);
	}
	if (const auto ink = RainPaint::InkOpacity(progress); ink > 0.) {
		state.painting = true;
		const auto guard = gsl::finally([&] { state.painting = false; });
		const auto layer = RainPaint::Layer(
			visible.size(),
			ratio,
			[&](QPainter &q) {
				q.translate(-visible.topLeft());
				paint(q, context);
			});
		const auto was = p.opacity();
		p.setOpacity(was * ink);
		p.drawImage(visible.topLeft(), layer);
		p.setOpacity(was);
	}
	if (!shape.isNull()) {
		RainPaint::PaintOutline(
			p,
			shape,
			around.topLeft(),
			progress,
			RuneColor(),
			unit);
	}
	return true;
}

bool RainOnlyAround(
		const QRegion &painted,
		not_null<const HistoryView::Element*> view,
		int top,
		const Ui::ChatPaintContext &context) {
	if (painted.rectCount() < 2
		|| !Raining()
		|| context.selected()
		|| context.highlight.opacity > 0.
		|| context.gestureHorizontal.visualTranslationFor(
			view->data()->id.bare)) {
		return false;
	}
	const auto cover = view->bubbleCover().translated(0, top);
	return !cover.isEmpty() && !painted.intersects(cover);
}

bool RainWashes() {
	return Look::RainEffect(Look::Rain::Wash) && Allowed();
}

bool RainWash(
		not_null<QWidget*> window,
		not_null<const HistoryItem*> item,
		QRect geometry,
		QRect bubble,
		Fn<void(QPainter&)> paint) {
	if (!RainWashes() || item->isService()) {
		return false;
	}
	const auto &list = Instances();
	const auto i = ranges::find_if(list, [&](not_null<Rain*> rain) {
		return rain->_ticked
			&& rain->_parent->isVisible()
			&& (rain->_parent->window() == window)
			&& (rain->_delegate.history() == item->history())
			&& (rain->_field.washing() < kMaxWashes);
	});
	const auto part = bubble.intersected(QRect(QPoint(), geometry.size()));
	if (i == end(list) || part.isEmpty()) {
		return false;
	}
	const auto rain = *i;
	const auto ratio = style::DevicePixelRatio();
	auto image = QImage(
		part.size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	{
		auto p = QPainter(&image);
		p.translate(-part.topLeft());
		paint(p);
	}
	const auto position = rain->_parent->mapFrom(
		window,
		geometry.topLeft() + part.topLeft());
	rain->_field.wash(
		std::move(image),
		QRectF(position - rain->_area.topLeft(), part.size()));
	return true;
}

} // namespace Zengram
