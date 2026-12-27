/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_rain_paint.h"

#include "base/random.h"

#include <cmath>

namespace Zengram::RainPaint {
namespace {

constexpr auto kMargin = 60.;
constexpr auto kAreaPerDrop = 720.;
constexpr auto kMaxDrops = 1800;
constexpr auto kMaxSplashes = 90;
constexpr auto kThinBelow = 2.1;
constexpr auto kMaxOpacity = 0.62;
constexpr auto kBreakShare = 0.55;
constexpr auto kBreakNear = 0.3;
constexpr auto kGustRise = 0.22;
constexpr auto kGustFade = 0.55;
constexpr auto kGustLives = 3.5;
constexpr auto kMaxGust = 1.15;
constexpr auto kBoltLives = 2.5;
constexpr auto kBoltGrows = 0.07;
constexpr auto kWashLives = 1.7;
constexpr auto kWashColumn = 3.;

[[nodiscard]] float64 Random(float64 from = 0., float64 till = 1.) {
	return from + (till - from) * (base::RandomValue<uint32>() / 4294967296.);
}

[[nodiscard]] float64 Seeded(uint32 seed, uint32 salt) {
	auto value = seed * 0x9E3779B1U + salt * 0x85EBCA77U;
	value = (value ^ (value >> 15)) * 0x2C1B3C6DU;
	value = (value ^ (value >> 12)) * 0x297A2D39U;
	return (value ^ (value >> 15)) / 4294967296.;
}

[[nodiscard]] QColor WithOpacity(QColor color, float64 opacity) {
	color.setAlphaF(std::clamp(color.alphaF() * opacity, 0., 1.));
	return color;
}

[[nodiscard]] float64 Ease(float64 pace, float64 seconds) {
	return 1. - std::exp(-pace * seconds);
}

[[nodiscard]] float64 GustNow(float64 passed) {
	return (passed < kGustRise)
		? (passed / kGustRise)
		: std::exp(-(passed - kGustRise) / kGustFade);
}

// A bright moment, a short dip, then it fades.
[[nodiscard]] float64 BoltNow(float64 passed) {
	return (passed < 0.05)
		? (passed / 0.05)
		: (passed < 0.13)
		? (1. - (passed - 0.05) * 5.)
		: (passed < 0.2)
		? (0.6 + (passed - 0.13) * 4.)
		: (0.88 * std::exp(-(passed - 0.2) / 0.42));
}

[[nodiscard]] QPolygonF Jagged(QPointF from, QPointF till, float64 shift) {
	auto result = QPolygonF();
	result << from << till;
	for (auto i = 0; i != 6; ++i) {
		auto next = QPolygonF();
		next.reserve(result.size() * 2);
		next << result[0];
		for (auto j = 1; j < int(result.size()); ++j) {
			next << ((result[j - 1] + result[j]) / 2.
				+ QPointF(
					Random(-shift, shift),
					Random(-shift, shift) * 0.35));
			next << result[j];
		}
		result = std::move(next);
		shift *= 0.52;
	}
	return result;
}

} // namespace

Weather WeatherFor(uint32 seed) {
	const auto value = [&](uint32 salt, float64 from, float64 till) {
		return from + (till - from) * Seeded(seed, salt);
	};
	return {
		.slant = value(1, -0.3, 0.34),
		.density = value(2, 0.6, 1.25),
		.length = value(3, 0.6, 1.6),
		.speed = value(4, 0.75, 1.25),
		.base = value(5, 0.3, 0.65),
		.range = value(6, 0.25, 0.45),
		.phase = value(7, 0., 2. * M_PI),
	};
}

float64 StrengthAt(const Weather &weather, float64 seconds) {
	const auto wave = 0.65 * std::sin(seconds / 80. + weather.phase)
		+ 0.35 * std::sin(seconds / 33. + weather.phase * 2.3);
	return std::clamp(weather.base + weather.range * wave, 0.04, 1.);
}

std::vector<Edge> EdgesOf(
		const std::vector<QRectF> &bubbles,
		float64 closer) {
	auto result = std::vector<Edge>();
	result.reserve(bubbles.size());
	for (auto i = 0; i != int(bubbles.size()); ++i) {
		const auto &bubble = bubbles[i];
		auto edge = Edge{
			.left = bubble.left(),
			.right = bubble.right(),
			.top = bubble.top(),
		};
		if (i > 0 && bubble.top() - bubbles[i - 1].bottom() < closer) {
			edge.coveredLeft = bubbles[i - 1].left();
			edge.coveredRight = bubbles[i - 1].right();
		}
		result.push_back(edge);
	}
	return result;
}

void Field::resize(QSizeF size, float64 unit) {
	if (_size == size && _unit == unit) {
		return;
	}
	const auto was = _size;
	_size = size;
	_unit = unit;
	const auto count = std::clamp(
		int(size.width() * size.height() / (kAreaPerDrop * unit * unit)),
		0,
		kMaxDrops);
	const auto wasCount = int(_drops.size());
	_drops.resize(count);
	const auto margin = kMargin * unit;
	for (auto i = 0; i != count; ++i) {
		auto &drop = _drops[i];
		drop.order = (i + 0.5) / count;
		if (i >= wasCount || was.isEmpty()) {
			restart(drop);
			drop.tip.setY(Random(-margin, size.height() + margin));
		}
	}
	// The order goes along with the index, so new drops are spread evenly.
}

void Field::restart(Drop &drop) {
	const auto margin = kMargin * _unit;
	drop.depth = Random();
	drop.breaks = (Random() < kBreakShare);
	drop.tip = QPointF(
		Random(-margin, _size.width() + margin),
		-Random(0., 90. * _unit));
}

void Field::clear() {
	*this = Field();
}

bool Field::empty() const {
	return (_strength < 0.002)
		&& _single.empty()
		&& _splashes.empty()
		&& _bolts.empty()
		&& _washes.empty();
}

void Field::gust(float64 power) {
	_gusts.push_back({ .power = power });
}

void Field::strike() {
	if (_size.isEmpty()) {
		return;
	}
	const auto width = _size.width();
	const auto height = _size.height();
	const auto left = width * Random(0.12, 0.88);
	const auto main = Jagged(
		QPointF(left, -6. * _unit),
		QPointF(
			left + width * Random(-0.16, 0.16),
			height * Random(0.42, 0.66)),
		std::min(46. * _unit, width * 0.07));
	auto bolt = Bolt();
	bolt.branches.push_back({ .points = main, .width = 1.25 });
	const auto count = 2 + int(Random(0., 3.));
	for (auto i = 0; i != count; ++i) {
		const auto index = int(Random(0.15, 0.75) * main.size());
		const auto from = main[index];
		const auto side = (Random() < 0.5) ? -1. : 1.;
		const auto length = height * Random(0.1, 0.24);
		bolt.branches.push_back({
			.points = Jagged(
				from,
				from + QPointF(
					side * length * Random(0.5, 1.),
					length * Random(0.6, 1.)),
				length * 0.13),
			.width = 0.8,
			.opacity = 0.55,
			.starts = index / float64(main.size()),
		});
	}
	_bolts.push_back(std::move(bolt));
}

void Field::addDrop() {
	auto drop = Drop{ .depth = 0.92, .breaks = true };
	const auto margin = std::min(40. * _unit, _size.width() / 4.);
	drop.tip = QPointF(
		Random(margin, _size.width() - margin),
		-10. * _unit);
	_single.push_back(drop);
}

void Field::wash(QImage image, QRectF geometry) {
	auto columns = std::vector<Column>();
	const auto width = kWashColumn * _unit;
	auto delay = 0.1;
	for (auto left = 0.; left < geometry.width(); left += width) {
		delay = std::clamp(delay + Random(-0.05, 0.05), 0., 0.24);
		columns.push_back({
			.left = left,
			.delay = delay + Random(0., 0.07),
			.speed = Random(0.75, 1.35),
			.streak = (Random() < 0.3) ? Random(10., 26.) : 0.,
		});
	}
	_washes.push_back({
		.image = std::move(image),
		.geometry = geometry,
		.columns = std::move(columns),
	});
}

bool Field::breakDrop(
		const Drop &drop,
		float64 wasY,
		const std::vector<Edge> &edges) {
	const auto x = drop.tip.x();
	const auto inset = 5. * _unit;
	for (const auto &edge : edges) {
		if (edge.top < 0.
			|| wasY >= edge.top
			|| drop.tip.y() < edge.top
			|| x < edge.left + inset
			|| x > edge.right - inset
			|| (edge.coveredRight > edge.coveredLeft
				&& x > edge.coveredLeft
				&& x < edge.coveredRight)) {
			continue;
		}
		const auto count = (drop.depth > 0.7) ? 3 : 2;
		for (auto i = 0; i != count; ++i) {
			if (int(_splashes.size()) >= kMaxSplashes) {
				break;
			}
			_splashes.push_back({
				.from = QPointF(x, edge.top - _unit),
				.speed = QPointF(
					Random(-34., 34.) - _slant * 30.,
					-Random(26., 58.)) * _unit,
				.opacity = 0.45 + drop.depth * 0.5,
				.lives = Random(0.22, 0.38),
			});
		}
		return true;
	}
	return false;
}

void Field::add(float64 opacity, QPointF from, QPointF to) {
	if (opacity > 0.012) {
		const auto shade = std::min(
			int(opacity / kMaxOpacity * kShades),
			kShades - 1);
		_lines[shade].emplace_back(from, to);
	}
}

void Field::advance(const Frame &frame, float64 seconds) {
	resize(frame.size, frame.unit);
	for (auto &lines : _lines) {
		lines.clear();
	}
	if (_size.isEmpty()) {
		return;
	}
	const auto &weather = frame.weather;
	if (!_started) {
		_started = true;
		_weather = weather;
	}
	const auto change = Ease(1.8, seconds);
	const auto follow = [&](float64 Weather::*field) {
		_weather.*field += (weather.*field - _weather.*field) * change;
	};
	follow(&Weather::slant);
	follow(&Weather::density);
	follow(&Weather::length);
	follow(&Weather::speed);
	_strength += (frame.strength - _strength) * Ease(frame.pace, seconds);

	auto gust = 0.;
	for (auto &entry : _gusts) {
		entry.passed += seconds;
		gust += entry.power * GustNow(entry.passed);
	}
	gust = std::min(gust, kMaxGust);
	_gusts.erase(ranges::remove_if(_gusts, [](const Gust &entry) {
		return entry.passed >= kGustLives;
	}), end(_gusts));
	_slant = _weather.slant + gust;

	const auto margin = kMargin * _unit;
	const auto span = _size.width() + 2 * margin;
	const auto fast = _weather.speed
		* (0.8 + 0.55 * _strength)
		* (1. + gust * 0.35)
		* _unit;
	const auto strength = std::pow(_strength, 1.05) * _weather.density;
	const auto process = [&](Drop &drop, bool single) {
		const auto shown = single
			? 1.
			: std::clamp((strength - drop.order) * 50., 0., 1.);
		const auto path = (105. + drop.depth * 250.) * fast * seconds;
		const auto wasY = drop.tip.y();
		drop.tip += QPointF(-_slant * path, path);
		if (!single) {
			if (drop.tip.x() < -margin) {
				drop.tip.rx() += span;
			} else if (drop.tip.x() > _size.width() + margin) {
				drop.tip.rx() -= span;
			}
		}
		const auto length = (9. + drop.depth * drop.depth * 30.)
			* _weather.length
			* (0.75 + 0.4 * _strength)
			* _unit;
		if (drop.tip.y() - length > _size.height()) {
			return false;
		} else if (shown > 0.3
			&& drop.breaks
			&& drop.depth > kBreakNear
			&& breakDrop(drop, wasY, frame.edges)) {
			return false;
		} else if (shown > 0.) {
			const auto opacity = single
				? 0.55
				: (0.065 + std::pow(drop.depth, 1.6) * 0.33) * shown;
			const auto tail = QPointF(_slant * length, -length);
			const auto middle = drop.tip + tail / 2.;
			add(opacity * 0.45, drop.tip + tail, middle);
			add(opacity, middle, drop.tip);
		}
		return true;
	};
	for (auto &drop : _drops) {
		if (!process(drop, false)) {
			restart(drop);
		}
	}
	_single.erase(ranges::remove_if(_single, [&](Drop &drop) {
		return !process(drop, true);
	}), end(_single));

	for (auto &splash : _splashes) {
		splash.passed += seconds;
		const auto t = splash.passed;
		const auto fall = 150. * _unit;
		const auto from = QPointF(
			splash.from.x() + splash.speed.x() * t,
			std::min(
				splash.from.y(),
				splash.from.y() + splash.speed.y() * t + fall * t * t));
		const auto speed = splash.speed + QPointF(0., 2. * fall * t);
		add(
			splash.opacity * (1. - t / splash.lives),
			from,
			from + speed * 0.035);
	}
	_splashes.erase(ranges::remove_if(_splashes, [](const Splash &splash) {
		return splash.passed >= splash.lives;
	}), end(_splashes));

	for (auto &bolt : _bolts) {
		bolt.passed += seconds;
	}
	_bolts.erase(ranges::remove_if(_bolts, [](const Bolt &bolt) {
		return bolt.passed >= kBoltLives;
	}), end(_bolts));

	for (auto &wash : _washes) {
		wash.passed += seconds;
	}
	_washes.erase(ranges::remove_if(_washes, [](const Wash &wash) {
		return wash.passed >= kWashLives;
	}), end(_washes));
}

void Field::paint(QPainter &p, const QColor &color) const {
	if (_size.isEmpty()) {
		return;
	}
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setBrush(Qt::NoBrush);
	paintBolts(p);

	// Qt draws lines not wider than one real pixel many times faster, so
	// thin lines on large scales become brighter instead of wider.
	const auto ratio = p.device()->devicePixelRatioF();
	auto scaled = std::vector<QLineF>();
	p.scale(1. / ratio, 1. / ratio);
	for (auto i = 0; i != kShades; ++i) {
		const auto &lines = _lines[i];
		if (lines.empty()) {
			continue;
		}
		const auto part = (i + 0.6) / kShades;
		const auto width = (0.75 + part * 0.75) * _unit * ratio;
		const auto thin = (width < kThinBelow);
		p.setPen(QPen(
			WithOpacity(
				color,
				part * kMaxOpacity * ((thin && width > 1.) ? width : 1.)),
			thin ? std::min(width, 1.) : width,
			Qt::SolidLine,
			Qt::FlatCap));
		scaled.clear();
		scaled.reserve(lines.size());
		for (const auto &line : lines) {
			scaled.emplace_back(line.p1() * ratio, line.p2() * ratio);
		}
		p.drawLines(scaled.data(), int(scaled.size()));
	}
	p.scale(ratio, ratio);
	paintWashes(p, color);
	p.restore();
}

void Field::paintBolts(QPainter &p) const {
	for (const auto &bolt : _bolts) {
		const auto light = std::min(BoltNow(bolt.passed), 1.);
		const auto grown = std::min(bolt.passed / kBoltGrows, 1.);
		if (light < 0.004) {
			continue;
		}
		for (const auto &branch : bolt.branches) {
			const auto part = std::clamp(
				(grown - branch.starts) / (1. - branch.starts),
				0.,
				1.);
			const auto count = int(std::ceil(branch.points.size() * part));
			if (count < 2) {
				continue;
			}
			const auto opacity = branch.opacity * light;
			const auto draw = [&](QColor color, float64 width) {
				p.setPen(QPen(
					color,
					width * _unit,
					Qt::SolidLine,
					Qt::RoundCap,
					Qt::RoundJoin));
				p.drawPolyline(branch.points.constData(), count);
			};
			draw(
				WithOpacity(QColor(190, 206, 230), opacity * 0.16),
				branch.width * 3.5);
			draw(
				WithOpacity(QColor(226, 233, 243), opacity * 0.95),
				branch.width);
		}
	}
}

void Field::paintWashes(QPainter &p, const QColor &color) const {
	for (const auto &wash : _washes) {
		const auto ratio = wash.image.devicePixelRatio();
		const auto width = kWashColumn * _unit;
		const auto &geometry = wash.geometry;
		for (const auto &column : wash.columns) {
			const auto part = std::max(
				(wash.passed - column.delay) * column.speed / 1.05,
				0.);
			if (part >= 1.) {
				continue;
			}
			const auto shift = std::pow(part, 1.8) * 230. * _unit;
			const auto left = geometry.left() + column.left - _slant * shift;
			const auto top = geometry.top() + shift;
			const auto height = geometry.height() * (1. + part * 1.1);
			p.setOpacity(std::pow(1. - part, 1.5));
			p.drawImage(
				QRectF(left, top, width * (1. - part * 0.6), height),
				wash.image,
				QRectF(
					column.left * ratio,
					0.,
					width * ratio,
					geometry.height() * ratio));
			if (column.streak > 0. && part > 0.03) {
				const auto length = column.streak * _unit;
				const auto bottom = QPointF(left, top + height);
				p.setOpacity(std::min(1., part * 6.) * (1. - part) * 0.75);
				p.setPen(QPen(color, 1.1 * _unit));
				p.drawLine(
					bottom + QPointF(_slant * length, -length),
					bottom + QPointF(0., 4. * _unit));
			}
		}
		p.setOpacity(1.);
	}
}

void PaintTyping(
		QPainter &p,
		QRectF rect,
		const QColor &color,
		crl::time now) {
	constexpr auto kPeriod = crl::time(1500);
	constexpr auto kDelay = crl::time(300);
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	const auto step = rect.width() / 3.;
	const auto unit = rect.height() / 18.;
	const auto length = 8. * unit;
	const auto bottom = rect.bottom() - 2. * unit;
	for (auto i = 0; i != 3; ++i) {
		const auto shifted = (now + kPeriod - i * kDelay) % kPeriod;
		const auto part = shifted / float64(kPeriod);
		const auto x = rect.left() + step * (i + 0.5);
		if (part < 0.48) {
			const auto fall = std::min(part / 0.45, 1.);
			const auto tip = rect.top() + length
				+ fall * fall * (bottom - rect.top() - length);
			auto gradient = QLinearGradient(0., tip - length, 0., tip);
			gradient.setColorAt(0., WithOpacity(color, 0.));
			gradient.setColorAt(
				1.,
				WithOpacity(color, std::min(part / 0.15, 1.)));
			p.setPen(Qt::NoPen);
			p.setBrush(gradient);
			const auto width = 1.7 * unit;
			p.drawRoundedRect(
				QRectF(x - width / 2., tip - length, width, length),
				width / 2.,
				width / 2.);
		} else if (part < 0.8) {
			const auto spread = (part - 0.48) / 0.32;
			const auto width = (2.5 + 5.5 * spread) * unit;
			p.setPen(Qt::NoPen);
			p.setBrush(WithOpacity(color, 0.8 * (1. - spread)));
			p.drawEllipse(QPointF(x, bottom), width / 2., unit);
		}
	}
	p.restore();
}

void PaintStreak(
		QPainter &p,
		float64 left,
		float64 top,
		float64 height,
		float64 width,
		const QColor &color) {
	const auto lean = height * 0.12;
	const QPointF points[] = {
		{ left + lean + width * 0.35, top },
		{ left + width, top + height },
		{ left, top + height },
	};
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawPolygon(points, 3);
}

float64 InkOpacity(float64 progress) {
	return std::clamp((progress - 0.3) / 0.55, 0., 1.);
}

void PaintOutline(
		QPainter &p,
		QRectF bubble,
		float64 radius,
		float64 progress,
		const QColor &color,
		float64 unit) {
	const auto light = (progress < 0.16)
		? (progress / 0.16)
		: (1. - (progress - 0.16) / 0.84);
	if (light <= 0.) {
		return;
	}
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setBrush(Qt::NoBrush);
	const auto draw = [&](float64 width, float64 opacity) {
		p.setPen(QPen(WithOpacity(color, opacity * light), width * unit));
		p.drawRoundedRect(bubble, radius, radius);
	};
	draw(6., 0.07);
	draw(3.5, 0.12);
	draw(1.4, 0.95);
	p.restore();
}

} // namespace Zengram::RainPaint
