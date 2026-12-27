/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_rune_paint.h"

#include <QtGui/QFontMetricsF>
#include <QtGui/QPaintDevice>
#include <QtGui/QPaintEngine>

#include <cmath>

namespace Zengram::RunePaint {
namespace {

constexpr auto kPi = 3.14159265358979323846;
constexpr auto kGlyphHeight = 20.;
constexpr auto kGlyphWidth = 10.;
constexpr auto kSpriteMargin = 7.; // For the glow, in glyph units.
constexpr auto kMaxSprites = 1600;

// Each one is in a box of 10 x 20.
constexpr const char *kGlyphs[] = {
	"M2 0V20M2 8L8 2M2 13L8 7",
	"M2 20V0L8 6V20",
	"M2 0V20M2 5L8 10L2 15",
	"M2 0V20M2 0L8 6M2 7L8 13",
	"M2 20V0L8 5L2 10L8 20",
	"M7 4L2 10L7 16",
	"M1 3L9 17M9 3L1 17",
	"M2 20V0L8 5L2 10",
	"M2 0V20M8 0V20M2 7L8 13",
	"M5 0V20M2 7L8 13",
	"M5 0V20",
	"M5 2L1 7L5 12M5 8L9 13L5 18",
	"M5 0V20M5 0L9 5M5 20L1 15",
	"M2 0V20M2 0L5 5L8 1M2 20L5 15L8 19",
	"M5 0V20M5 9L1 2M5 9L9 2",
	"M8 0L2 6L8 13L2 20",
	"M5 0V20M1 5L5 0L9 5",
	"M2 0V20M2 0L8 5L2 10L8 15L2 20",
	"M1 20V0L5 6L9 0V20",
	"M1 20V0L9 8M9 20V0L1 8",
	"M3 20V0L8 6",
	"M5 4L9 10L5 16L1 10Z",
	"M1 3V17L9 3V17L1 3",
	"M1 20L8 8L5 3L2 8L9 20",
};
constexpr auto kGlyphCount = int(std::size(kGlyphs));

// A seal is two of these on a common stave, the second one is mirrored.
constexpr const char *kSealHalves[] = {
	"M0 7L6 1M0 13L7 6",
	"M0 0L6 6V20",
	"M0 4L6 9L0 14",
	"M0 0L6 5M0 6L6 11",
	"M0 0L6 5L0 10L6 20",
	"M0 9L6 3",
	"M0 0L6 4L0 8",
	"M0 8L6 0",
	"M0 0L6 5L0 10L6 15L0 20",
	"M0 7L6 12M0 13L6 18",
};
constexpr auto kSealHalfCount = int(std::size(kSealHalves));

constexpr auto kFieldStep = 58.;
constexpr auto kFieldShift = 18.;
constexpr auto kWaveSpeed = 430.; // px in a second.
constexpr auto kWaveLife = crl::time(2600);
constexpr auto kWaveFade = crl::time(1800);
constexpr auto kTilt = 0.075; // Radians in one step.
constexpr auto kManyCells = 400;
constexpr auto kJitter = 70.;
constexpr auto kRuneIn = 280.;
constexpr auto kRuneOut = 460.;
constexpr auto kRuneLead = 100.;
constexpr auto kTextIn = 120.;
constexpr auto kGravity = 330.;
constexpr auto kMaxBits = 260;

[[nodiscard]] float64 Part(uint32 seed) {
	return (seed % 10007) / 10007.;
}

[[nodiscard]] QPainterPath Parse(const char *data, bool mirrored = false) {
	auto result = QPainterPath();
	auto at = QPointF();
	const auto sign = mirrored ? -1. : 1.;
	const auto number = [&] {
		auto end = (char*)nullptr;
		const auto value = std::strtod(data, &end);
		data = end;
		return value;
	};
	while (*data) {
		const auto command = *data++;
		if (command == 'M' || command == 'L') {
			const auto x = number();
			const auto y = number();
			at = QPointF(sign * x, y);
			if (command == 'M') {
				result.moveTo(at);
			} else {
				result.lineTo(at);
			}
		} else if (command == 'V') {
			at.setY(number());
			result.lineTo(at);
		} else if (command == 'Z') {
			result.closeSubpath();
		}
	}
	return result;
}

[[nodiscard]] const QPainterPath &Glyph(int rune) {
	static const auto list = [] {
		auto result = std::vector<QPainterPath>();
		for (const auto data : kGlyphs) {
			result.push_back(Parse(data));
		}
		return result;
	}();
	return list[std::clamp(rune, 0, kGlyphCount - 1)];
}

void StrokeGlowing(
		QPainter &p,
		const QPainterPath &path,
		const QColor &color,
		float64 width,
		float64 scale,
		float64 glow) {
	auto pen = QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin);
	p.setBrush(Qt::NoBrush);
	if (glow > 0.) {
		auto soft = color;
		constexpr auto kSteps = 14;
		soft.setAlphaF(std::min(color.alphaF() * 0.026 * glow, 1.));
		pen.setColor(soft);
		pen.setJoinStyle(Qt::RoundJoin);
		for (auto i = kSteps; i != 0; --i) {
			const auto part = i / float64(kSteps);
			pen.setWidthF(width + 11. * scale * part * part);
			p.strokePath(path, pen);
		}
		pen.setColor(color);
		pen.setWidthF(width);
		pen.setJoinStyle(Qt::MiterJoin);
	}
	p.strokePath(path, pen);
}

struct SpriteKey {
	int rune = 0;
	int height = 0;
	QRgb color = 0;
	int tilt = 0;
	bool glow = false;

	friend inline auto operator<=>(
		const SpriteKey &,
		const SpriteKey &) = default;
};

[[nodiscard]] const QImage &Sprite(const SpriteKey &key) {
	static auto cache = std::map<SpriteKey, QImage>();
	const auto i = cache.find(key);
	if (i != end(cache)) {
		return i->second;
	} else if (cache.size() >= kMaxSprites) {
		cache.clear();
	}
	const auto scale = key.height / kGlyphHeight;
	auto result = QImage(
		int(std::ceil((kGlyphWidth + 2 * kSpriteMargin) * scale)),
		int(std::ceil((kGlyphHeight + 2 * kSpriteMargin) * scale)),
		QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHint(QPainter::Antialiasing);
	p.translate(result.width() / 2., result.height() / 2.);
	p.rotate(key.tilt * kTilt * 180. / kPi);
	p.scale(scale, scale);
	p.translate(-kGlyphWidth / 2., -kGlyphHeight / 2.);
	StrokeGlowing(
		p,
		Glyph(key.rune),
		QColor::fromRgb(key.color),
		std::max(1.7, 1.15 / scale),
		1.,
		key.glow ? 1. : 0.);
	p.end();
	return cache.emplace(key, std::move(result)).first->second;
}

class ScanEngine final : public QPaintEngine {
public:
	ScanEngine(std::vector<Cell> *cells, QImage *rest, float64 ratio)
	: QPaintEngine(QPaintEngine::AllFeatures)
	, _ratio(ratio)
	, _unscale(QTransform::fromScale(1. / ratio, 1. / ratio))
	, _cells(cells)
	, _rest(rest) {
	}

	bool begin(QPaintDevice *device) override {
		if (_rest) {
			_painter.begin(_rest);
		}
		setActive(true);
		return true;
	}
	bool end() override {
		if (_painter.isActive()) {
			_painter.end();
		}
		setActive(false);
		return true;
	}
	Type type() const override {
		return QPaintEngine::User;
	}

	void updateState(const QPaintEngineState &state) override {
		const auto flags = state.state();
		if (flags & DirtyTransform) {
			_transform = state.transform() * _unscale;
		}
		auto clipChanged = false;
		if (flags & DirtyClipEnabled) {
			clipChanged = (_clipped != state.isClipEnabled());
			_clipped = state.isClipEnabled();
		}
		if (flags & (DirtyClipPath | DirtyClipRegion)) {
			const auto path = (flags & DirtyClipPath)
				? state.clipPath()
				: [&] {
					auto result = QPainterPath();
					result.addRegion(state.clipRegion());
					return result;
				}();
			const auto mapped = _transform.map(path);
			const auto bounding = mapped.boundingRect();
			const auto operation = state.clipOperation();
			if (operation != Qt::IntersectClip || !_clipped) {
				_clips.clear();
				_clip = bounding;
			} else {
				_clip = _clip.intersected(bounding);
			}
			if (operation == Qt::NoClip) {
				_clipped = false;
			} else {
				_clips.push_back(mapped);
				_clipped = true;
			}
			clipChanged = true;
		}
		if (flags & DirtyOpacity) {
			_opacity = state.opacity();
		}
		if (_painter.isActive()) {
			forwardState(state, flags);
			if (clipChanged) {
				applyClip();
			}
		}
	}

	// Widgets limit their children by it, it changes without updateState().
	void checkSystemClip() {
		const auto clip = systemClip();
		if (_systemClip != clip) {
			_systemClip = clip;
			if (_painter.isActive()) {
				applyClip();
			}
		}
	}
	[[nodiscard]] bool systemClipped(const QRectF &rect) const {
		if (_systemClip.isEmpty()) {
			return false;
		}
		const auto center = rect.center() * _ratio;
		return !_systemClip.contains(center.toPoint());
	}

	void drawTextItem(const QPointF &point, const QTextItem &item) override {
		checkSystemClip();
		const auto text = item.text();
		if (text.isEmpty() || _opacity < 0.05) {
			return;
		}
		const auto metrics = QFontMetricsF(item.font());
		const auto full = metrics.horizontalAdvance(text);
		const auto factor = (full > 0.) ? (item.width() / full) : 1.;
		const auto rtl = (item.renderFlags() & QTextItem::RightToLeft);
		const auto top = point.y() - item.ascent();
		const auto height = item.ascent() + item.descent();
		const auto word = uint32(_cells->size());
		auto left = 0.;
		for (auto i = 0; i < text.size();) {
			const auto pair = text[i].isHighSurrogate()
				&& (i + 1 < text.size())
				&& text[i + 1].isLowSurrogate();
			const auto length = pair ? 2 : 1;
			const auto till = factor * metrics.horizontalAdvance(
				text,
				i + length);
			const auto code = pair
				? QChar::surrogateToUcs4(text[i], text[i + 1])
				: uint(text[i].unicode());
			const auto rect = _transform.mapRect(QRectF(
				point.x() + (rtl ? (item.width() - till) : left),
				top,
				till - left,
				height));
			if (rect.width() > 0.
				&& (!_clipped || _clip.intersects(rect))
				&& !systemClipped(rect)) {
				const auto seed = Mix(code, uint32(_cells->size()));
				_cells->push_back({
					.rect = rect,
					.rune = QChar::isLetterOrNumber(code)
						? RuneFor(seed)
						: -1,
					.place = float64(word),
					.jitter = Part(Mix(seed, 7)),
				});
			}
			left = till;
			i += length;
		}
	}

	void drawPixmap(
			const QRectF &rect,
			const QPixmap &pixmap,
			const QRectF &source) override {
		checkSystemClip();
		if (_painter.isActive()) {
			_painter.drawPixmap(rect, pixmap, source);
		}
	}
	void drawImage(
			const QRectF &rect,
			const QImage &image,
			const QRectF &source,
			Qt::ImageConversionFlags flags) override {
		checkSystemClip();
		if (_painter.isActive()) {
			_painter.drawImage(rect, image, source, flags);
		}
	}
	void drawTiledPixmap(
			const QRectF &rect,
			const QPixmap &pixmap,
			const QPointF &offset) override {
		checkSystemClip();
		if (_painter.isActive()) {
			_painter.drawTiledPixmap(rect, pixmap, offset);
		}
	}
	void drawPath(const QPainterPath &path) override {
		checkSystemClip();
		if (_painter.isActive()) {
			_painter.drawPath(path);
		}
	}
	void drawPolygon(
			const QPointF *points,
			int count,
			PolygonDrawMode mode) override {
		checkSystemClip();
		if (!_painter.isActive()) {
			return;
		} else if (mode == PolylineMode) {
			_painter.drawPolyline(points, count);
		} else {
			_painter.drawPolygon(
				points,
				count,
				(mode == WindingMode) ? Qt::WindingFill : Qt::OddEvenFill);
		}
	}

private:
	void applyClip() {
		_painter.setClipping(false);
		if (!_systemClip.isEmpty()) {
			_painter.setTransform(_unscale); // It is in physical pixels.
			_painter.setClipRegion(_systemClip);
		}
		if (_clipped) {
			_painter.setTransform(QTransform());
			for (const auto &path : _clips) {
				_painter.setClipPath(
					path,
					(_painter.hasClipping()
						? Qt::IntersectClip
						: Qt::ReplaceClip));
			}
		}
		_painter.setTransform(_transform);
	}
	void forwardState(const QPaintEngineState &state, DirtyFlags flags) {
		if (flags & DirtyTransform) {
			_painter.setTransform(_transform);
		}
		if (flags & DirtyPen) {
			_painter.setPen(state.pen());
		}
		if (flags & DirtyBrush) {
			_painter.setBrush(state.brush());
		}
		if (flags & DirtyBrushOrigin) {
			_painter.setBrushOrigin(state.brushOrigin());
		}
		if (flags & DirtyBackground) {
			_painter.setBackground(state.backgroundBrush());
		}
		if (flags & DirtyBackgroundMode) {
			_painter.setBackgroundMode(state.backgroundMode());
		}
		if (flags & DirtyHints) {
			_painter.setRenderHints(_painter.renderHints(), false);
			_painter.setRenderHints(state.renderHints(), true);
		}
		if (flags & DirtyCompositionMode) {
			_painter.setCompositionMode(state.compositionMode());
		}
		if (flags & DirtyOpacity) {
			_painter.setOpacity(state.opacity());
		}
	}

	std::vector<Cell> *_cells = nullptr;
	QImage *_rest = nullptr;
	QPainter _painter;
	const float64 _ratio = 1.;
	const QTransform _unscale; // Logical coordinates everywhere.
	QTransform _transform;
	QRectF _clip;
	QRegion _systemClip; // In physical pixels.
	std::vector<QPainterPath> _clips; // All of them are intersected.
	float64 _opacity = 1.;
	bool _clipped = false;

};

class ScanDevice final : public QPaintDevice {
public:
	ScanDevice(QSize size, std::vector<Cell> *cells, QImage *rest)
	: _size(size)
	, _ratio(rest ? rest->devicePixelRatio() : 1.)
	, _dpi(rest
		? rest->logicalDpiX()
		: QImage(1, 1, QImage::Format_ARGB32).logicalDpiX())
	, _engine(cells, rest, _ratio) {
	}

	QPaintEngine *paintEngine() const override {
		return &_engine;
	}

protected:
	int metric(PaintDeviceMetric metric) const override {
		switch (metric) {
		case PdmWidth: return _size.width();
		case PdmHeight: return _size.height();
		case PdmWidthMM: return int(_size.width() * 25.4 / _dpi);
		case PdmHeightMM: return int(_size.height() * 25.4 / _dpi);
		case PdmNumColors: return INT_MAX;
		case PdmDepth: return 32;
		case PdmDpiX:
		case PdmDpiY:
		case PdmPhysicalDpiX:
		case PdmPhysicalDpiY: return _dpi;
		case PdmDevicePixelRatio: return int(std::ceil(_ratio));
		case PdmDevicePixelRatioScaled:
			return int(_ratio * QPaintDevice::devicePixelRatioFScale());
		default: return QPaintDevice::metric(metric);
		}
	}

private:
	QSize _size;
	float64 _ratio = 1.;
	int _dpi = 96;
	mutable ScanEngine _engine;

};

[[nodiscard]] int CellDelay(
		const Cell &cell,
		int lead,
		int span) {
	return int(lead + span * cell.place + kJitter * cell.jitter);
}

[[nodiscard]] float64 CellRuneHeight(const Cell &cell) {
	return cell.rect.height() * 0.58;
}

[[nodiscard]] QPointF CellRuneCenter(const Cell &cell) {
	return cell.rect.center() + QPointF(0., cell.rect.height() * 0.04);
}

[[nodiscard]] float64 EaseInOut(float64 x) {
	return (x < 0.5)
		? (4. * x * x * x)
		: (1. - std::pow(-2. * x + 2., 3.) / 2.);
}

[[nodiscard]] QPainterPath SealPath(const Seal &seal) {
	auto result = QPainterPath();
	result.moveTo(0., -1.);
	result.lineTo(0., 21.);
	result.addPath(Parse(kSealHalves[seal.right % kSealHalfCount]));
	result.addPath(Parse(kSealHalves[seal.left % kSealHalfCount], true));
	return result;
}

} // namespace

uint32 Mix(uint32 a, uint32 b) {
	auto value = a * 0x9E3779B1U + b + 0x7F4A7C15U;
	value = (value ^ (value >> 16)) * 0x85EBCA6BU;
	value = (value ^ (value >> 13)) * 0xC2B2AE35U;
	return value ^ (value >> 16);
}

int RuneFor(uint32 seed) {
	return int(seed % kGlyphCount);
}

void Paint(QPainter &p, const Draw &draw, const QColor &color) {
	if (draw.opacity <= 0.004 || draw.height < 2.) {
		return;
	}
	const auto ratio = p.device()->devicePixelRatio();
	const auto height = std::max(int(std::round(draw.height * ratio)), 2);
	const auto was = p.opacity();
	const auto one = [&](bool glow, float64 opacity) {
		const auto &image = Sprite({
			.rune = draw.rune,
			.height = height,
			.color = color.rgb(),
			.tilt = draw.tilt,
			.glow = glow,
		});
		const auto size = QSizeF(image.size()) / ratio;
		p.setOpacity(was * std::min(opacity, 1.));
		if (draw.angle != 0.) {
			const auto transform = p.transform();
			const auto smooth = p.testRenderHint(
				QPainter::SmoothPixmapTransform);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			p.translate(draw.center);
			p.rotate(draw.angle * 180. / kPi);
			p.drawImage(
				QRectF(
					QPointF(-size.width() / 2., -size.height() / 2.),
					size),
				image);
			p.setTransform(transform);
			p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
		} else {
			// Whole pixels, otherwise thin strokes get blurred.
			const auto pixel = [&](float64 value) {
				return std::round(value * ratio) / ratio;
			};
			p.drawImage(
				QRectF(
					QPointF(
						pixel(draw.center.x() - size.width() / 2.),
						pixel(draw.center.y() - size.height() / 2.)),
					size),
				image);
		}
	};
	const auto glow = std::clamp(draw.glow, 0., 1.);
	if (glow > 0.01) {
		one(true, draw.opacity * glow);
	}
	if (glow < 0.99) {
		one(false, draw.opacity * (1. - glow));
	}
	p.setOpacity(was);
}

std::vector<Cell> ScanText(
		Fn<void(QPainter&)> paint,
		QSize size,
		QImage *rest) {
	auto result = std::vector<Cell>();
	{
		auto device = ScanDevice(size, &result, rest);
		auto p = QPainter(&device);
		paint(p);
	}
	const auto count = float64(std::max(int(result.size()) - 1, 1));
	const auto many = (result.size() > kManyCells);
	for (auto i = 0; i != int(result.size()); ++i) {
		auto &cell = result[i];
		const auto word = int(cell.place);
		if (many) {
			// Whole words, so that there are not too many parts to clip.
			cell.jitter = result[std::min(word, i)].jitter;
		}
		cell.place = (many ? word : i) / count;
	}
	return result;
}

int TurnDuration(const Turn &turn) {
	const auto first = turn.toRunes
		? (turn.toRunes + int(kJitter + kRuneIn) + turn.hold)
		: 0;
	return first + turn.lead + turn.toText + int(kJitter + kRuneOut);
}

bool TurnShowsOld(const Turn &turn, int elapsed) {
	return turn.toRunes && (elapsed < turn.toRunes + kJitter + kRuneIn);
}

void PaintTurn(
		QPainter &p,
		const std::vector<Cell> &cells,
		const Turn &turn,
		int elapsed,
		const QColor &color,
		Fn<void(QPainter&)> text) {
	const auto hiding = TurnShowsOld(turn, elapsed);
	if (turn.toRunes && !hiding) {
		elapsed -= turn.toRunes + int(kJitter + kRuneIn) + turn.hold;
	}
	const auto delay = [&](const Cell &cell) {
		return hiding
			? CellDelay(cell, 0, turn.toRunes)
			: CellDelay(cell, turn.lead, turn.toText);
	};
	auto covered = QRegion();
	auto bounds = QRectF();
	for (const auto &cell : cells) {
		const auto passed = elapsed - delay(cell);
		if ((passed >= kTextIn) == hiding) {
			covered += cell.rect.toAlignedRect();
		}
		bounds = bounds.united(cell.rect);
	}
	p.save();
	if (!covered.isEmpty()) {
		const auto add = int(std::ceil(bounds.height()) + 64);
		const auto all = p.hasClipping()
			? p.clipBoundingRect().toAlignedRect()
			: bounds.toAlignedRect().adjusted(-add, -add, add, add);
		p.setClipRegion(QRegion(all) - covered, Qt::IntersectClip);
	}
	text(p);
	p.restore();

	for (const auto &cell : cells) {
		if (cell.rune < 0) {
			continue;
		}
		const auto passed = float64(elapsed - delay(cell));
		auto opacity = 0.;
		auto glow = 0.;
		if (hiding) {
			const auto part = std::clamp(passed / kRuneIn, 0., 1.);
			opacity = (part < 0.6) ? (part / 0.6) : (1.25 - part * 0.35);
			opacity = std::min(opacity, 1.);
			glow = (part < 0.6) ? (part / 0.6) : ((1. - part) / 0.4);
		} else {
			const auto part = std::clamp(
				(passed + kRuneLead) / kRuneOut,
				0.,
				1.);
			opacity = (part < 0.35)
				? (0.62 + 0.38 * part / 0.35)
				: ((1. - part) / 0.65);
			glow = (part < 0.35) ? (part / 0.35) : ((1. - part) / 0.65);
		}
		Paint(p, {
			.rune = cell.rune,
			.center = CellRuneCenter(cell),
			.height = CellRuneHeight(cell),
			.opacity = opacity,
			.glow = glow,
		}, color);
	}
}

void Field::light(QSize fill, QPointF center, crl::time now) {
	_waves.erase(
		std::remove_if(begin(_waves), end(_waves), [&](const Wave &wave) {
			return (now - wave.started > kWaveLife + kWaveFade);
		}),
		end(_waves));
	if (_waves.size() < 4) {
		_waves.push_back({
			.fill = fill,
			.center = center,
			.started = now,
		});
	}
}

void Field::breathe(bool idle, crl::time now) {
	const auto passed = std::clamp((now - _breathed) / 1000., 0., 0.2);
	_breathed = now;
	const auto speed = idle ? 0.55 : 5.;
	_breath += ((idle ? 1. : 0.) - _breath) * (1. - std::exp(-passed * speed));
	if (!idle && _breath < 0.01) {
		_breath = 0.;
	}
}

void Field::clear() {
	_waves.clear();
	_breath = 0.;
}

bool Field::fast(crl::time now) const {
	if (_breath > 0.) {
		return true;
	}
	for (const auto &wave : _waves) {
		if (now - wave.started < kWaveLife + kWaveFade) {
			return true;
		}
	}
	return false;
}

void Field::paint(
		QPainter &p,
		QSize fill,
		const QRect &clip,
		const QColor &color,
		float64 light,
		float64 unit,
		crl::time now) const {
	const auto step = kFieldStep * unit;
	const auto seconds = (now % (1000LL * 3600 * 24)) / 1000.;
	const auto margin = step;
	const auto fromRow = std::max(
		int(std::floor((clip.top() - margin) / step)),
		0);
	const auto tillRow = int(std::ceil(
		(std::min(clip.bottom(), fill.height()) + margin) / step));
	const auto fromColumn = std::max(
		int(std::floor((clip.left() - margin) / step)),
		0);
	const auto tillColumn = int(std::ceil(
		(std::min(clip.right(), fill.width()) + margin) / step));
	const auto middle = QPointF(fill.width() / 2., fill.height() / 2.);
	for (auto row = fromRow; row < tillRow; ++row) {
		for (auto column = fromColumn; column < tillColumn; ++column) {
			const auto seed = Mix(uint32(row) * 4096U + uint32(column), 1);
			const auto part = [&](uint32 index) {
				return Part(Mix(seed, index));
			};
			const auto center = QPointF(
				(column + ((row % 2) ? 1. : 0.5)) * step
					+ ((part(2) - 0.5) * kFieldShift - 8.) * unit,
				(row + 0.5) * step + (part(3) - 0.5) * kFieldShift * unit);

			// Its own slow flash, once in 9 - 26 seconds.
			const auto period = 9. + part(4) * 17.;
			const auto phase = seconds / period + part(5);
			const auto number = std::floor(phase);
			const auto inside = phase - number;
			const auto flash = (inside < 0.3)
				? std::pow(std::sin(inside / 0.3 * kPi), 2.)
				: 0.;
			auto opacity = (0.05 + 0.2 * flash) * light;
			for (const auto &wave : _waves) {
				const auto anywhere = wave.fill.isEmpty();
				if (!anywhere && wave.fill != fill) {
					continue;
				}
				const auto shift = center
					- (anywhere ? middle : wave.center);
				const auto distance = std::hypot(shift.x(), shift.y());
				const auto reach = distance / (kWaveSpeed * unit);
				const auto after = (now - wave.started) / 1000. - reach;
				const auto life = kWaveLife / 1000.;
				if (after > 0. && reach < life) {
					opacity += 0.62
						* (1. - reach / life)
						* std::exp(-1.7 * after)
						* std::min(after / 0.12, 1.);
				}
			}
			if (_breath > 0.) {
				const auto shift = center - middle;
				const auto distance = std::hypot(shift.x(), shift.y());
				opacity += _breath * (0.27 + 0.2 * std::sin(
					seconds * 1.25 - distance / (150. * unit)));
			}
			Paint(p, {
				.rune = RuneFor(Mix(seed, uint32(int64(number)) + 11)),
				.center = center,
				.height = (12. + int(part(6) * 5.) * 2.) * unit,
				.opacity = std::min(opacity, 0.75),
				.glow = 1.,
				.tilt = int(part(7) * 5.) - 2,
			}, color);
		}
	}
}

std::vector<Bit> CrumbleBits(
		const std::vector<Cell> &cells,
		float64 unit) {
	auto result = std::vector<Bit>();
	const auto every = 1 + int(cells.size()) / kMaxBits;
	for (auto i = 0; i < int(cells.size()); i += every) {
		const auto &cell = cells[i];
		if (cell.rune < 0) {
			continue;
		}
		const auto seed = Mix(uint32(i), uint32(cell.rune) + 101);
		const auto part = [&](uint32 index) {
			return Part(Mix(seed, index));
		};
		result.push_back({
			.rune = cell.rune,
			.from = CellRuneCenter(cell),
			.speed = QPointF(
				(part(1) - 0.5) * 70.,
				-30. - part(2) * 50.) * unit,
			.height = CellRuneHeight(cell),
			.turn = (part(3) - 0.5) * 5.,
			.delay = int(part(4) * 220),
			.life = 850 + int(part(5) * 500),
		});
	}
	return result;
}

std::vector<Bit> FlyingBits(
		const std::vector<Cell> &cells,
		const QRectF &to,
		float64 unit) {
	auto result = std::vector<Bit>();
	const auto count = int(cells.size());
	const auto every = 1 + count / kMaxBits;
	auto full = 0.;
	for (const auto &cell : cells) {
		full += cell.rect.width();
	}
	const auto width = std::min(full, to.width());
	for (auto i = 0; i < count; i += every) {
		const auto &cell = cells[i];
		if (cell.rune < 0) {
			continue;
		}
		const auto seed = Mix(uint32(i), uint32(cell.rune) + 211);
		const auto place = (i + 0.5) / count;
		result.push_back({
			.rune = cell.rune,
			.from = CellRuneCenter(cell),
			.to = QPointF(to.left() + width * place, to.center().y()),
			.height = CellRuneHeight(cell),
			.turn = (Part(Mix(seed, 1)) - 0.5) * 2.4,
			.arc = (20. + Part(Mix(seed, 2)) * 34.) * unit,
			.delay = int(place * 160),
			.life = 620,
			.flies = true,
		});
	}
	return result;
}

int BitsDuration(const std::vector<Bit> &bits) {
	auto result = 0;
	for (const auto &bit : bits) {
		result = std::max(result, bit.delay + bit.life);
	}
	return result;
}

void PaintBits(
		QPainter &p,
		const std::vector<Bit> &bits,
		int elapsed,
		const QColor &color,
		float64 unit) {
	for (const auto &bit : bits) {
		const auto passed = elapsed - bit.delay;
		if (passed >= bit.life) {
			continue;
		}
		const auto part = std::max(passed, 0) / float64(bit.life);
		const auto seconds = std::max(passed, 0) / 1000.;
		auto center = bit.from;
		auto opacity = 0.95;
		auto angle = 0.;
		if (bit.flies) {
			const auto eased = EaseInOut(part);
			center += (bit.to - bit.from) * eased;
			center.setY(center.y() - std::sin(eased * kPi) * bit.arc);
			angle = std::sin(part * kPi) * bit.turn;
			opacity *= (part > 0.85) ? ((1. - part) / 0.15) : 1.;
		} else {
			center += bit.speed * seconds;
			center.setY(center.y() + kGravity * unit * seconds * seconds);
			angle = bit.turn * seconds;
			opacity *= 1. - part * part;
		}
		Paint(p, {
			.rune = bit.rune,
			.center = center,
			.height = bit.height,
			.opacity = opacity,
			.glow = 0.8,
			.angle = angle,
		}, color);
	}
}

float64 FrameExtraWidth(float64 height) {
	return height * 0.36;
}

void PaintFrame(QPainter &p, const QRectF &rect, const QColor &color) {
	const auto scale = rect.height() / 22.;
	const auto width = rect.width() / scale;
	const auto right = width - 1.;
	auto path = QPainterPath();
	const auto line = [&](std::initializer_list<QPointF> points) {
		path.moveTo(*points.begin());
		for (auto i = points.begin() + 1; i != points.end(); ++i) {
			path.lineTo(*i);
		}
	};
	line({ { 1., 5. }, { 5., 1. }, { width - 5., 1. }, { right, 5. } });
	line({ { 1., 17. }, { 5., 21. }, { width - 5., 21. }, { right, 17. } });
	line({ { 1., 5. }, { 5., 11. }, { 1., 17. } });
	line({ { right, 5. }, { width - 5., 11. }, { right, 17. } });
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.translate(rect.topLeft());
	p.scale(scale, scale);
	StrokeGlowing(p, path, color, std::max(1.3, 1. / scale), 0.7, 0.6);
	p.restore();
}

int StatusWidth(float64 height, int count) {
	return int(std::ceil(height * 0.86 * count));
}

int PaintStatus(
		QPainter &p,
		QPointF leftCenter,
		float64 height,
		int count,
		const QColor &color,
		crl::time now) {
	const auto step = height * 0.86;
	for (auto i = 0; i != count; ++i) {
		const auto shifted = now - i * 110 + 1200;
		const auto part = (shifted % 1200) / 1200.;
		const auto bright = (part < 0.25)
			? (part / 0.25)
			: (part < 0.6)
			? ((0.6 - part) / 0.35)
			: 0.;
		const auto number = uint32((now / 170 + i * 5) / count);
		Paint(p, {
			.rune = RuneFor(Mix(uint32(i) + 31, number)),
			.center = leftCenter + QPointF(step * (i + 0.5), 0.),
			.height = height,
			.opacity = 0.3 + 0.7 * bright,
			.glow = bright * 0.7,
		}, color);
	}
	return StatusWidth(height, count);
}

Seal SealFor(uint64 one, uint64 other) {
	const auto fold = [](uint64 value) {
		return Mix(uint32(value), uint32(value >> 32));
	};
	const auto a = fold(std::min(one, other));
	const auto b = fold(std::max(one, other));
	const auto left = int(Mix(a, b) % kSealHalfCount);
	const auto shift = 1 + int(Mix(b, a) % (kSealHalfCount - 1));
	return { .left = left, .right = (left + shift) % kSealHalfCount };
}

void PaintSeal(
		QPainter &p,
		const QRectF &rect,
		const Seal &seal,
		const QColor &color,
		float64 lit,
		float64 drawn) {
	const auto scale = std::min(rect.width() / 16., rect.height() / 24.);
	auto path = SealPath(seal);
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.translate(rect.center());
	p.scale(scale, scale);
	p.translate(0., -10.);
	if (drawn < 1.) {
		const auto height = 24. * drawn;
		p.setClipRect(
			QRectF(-16., 22. - height, 32., height + 8.),
			Qt::IntersectClip);
	}
	StrokeGlowing(p, path, color, std::max(1.3, 1.2 / scale), 0.6, lit);
	p.restore();
}

void PaintSealRing(
		QPainter &p,
		QPointF center,
		float64 radius,
		const Seal &seal,
		const QColor &color,
		float64 turned) {
	constexpr auto kCount = 28;
	for (auto i = 0; i != kCount; ++i) {
		const auto angle = 2. * kPi * i / kCount + turned;
		Paint(p, {
			.rune = (i * 7 + seal.left * 3 + seal.right) % kGlyphCount,
			.center = center + QPointF(
				std::sin(angle) * radius,
				-std::cos(angle) * radius),
			.height = radius * 0.13,
			.opacity = 0.65,
			.glow = 0.5,
			.angle = angle,
		}, color);
	}
}

} // namespace Zengram::RunePaint
