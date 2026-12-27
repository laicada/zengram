/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QLineF>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPainter>

// Only the drawing of the rain, it knows nothing about chats.
namespace Zengram::RainPaint {

// Each chat has its own rain, it never changes for the same seed.
struct Weather {
	float64 slant = 0.12; // Shift to the left for each px down.
	float64 density = 1.;
	float64 length = 1.;
	float64 speed = 1.;
	float64 base = 0.5; // The usual strength and how far it goes from it.
	float64 range = 0.4;
	float64 phase = 0.;
};
[[nodiscard]] Weather WeatherFor(uint32 seed);

// From rare drops (almost 0.) to a downpour (1.), changes in minutes.
[[nodiscard]] float64 StrengthAt(const Weather &weather, float64 seconds);

// The top of a message, drops can break on it. The covered part is right
// under another message and gets no drops.
struct Edge {
	float64 left = 0.;
	float64 right = 0.;
	float64 top = 0.;
	float64 coveredLeft = 0.;
	float64 coveredRight = 0.;
};
[[nodiscard]] std::vector<Edge> EdgesOf(
	const std::vector<QRectF> &bubbles, // From the top to the bottom.
	float64 closer);

struct Frame {
	QSizeF size;
	Weather weather;
	float64 strength = 0.;
	float64 pace = 1.; // How fast the strength is reached, 1. in a second.
	std::vector<Edge> edges;
	float64 unit = 1.;
};

class Field final {
public:
	void advance(const Frame &frame, float64 seconds);
	void paint(QPainter &p, const QColor &color) const;

	void gust(float64 power);
	void strike();
	void addDrop(); // A single one, before the rain starts.
	void wash(QImage image, QRectF geometry);
	void clear();

	[[nodiscard]] float64 strength() const {
		return _strength;
	}
	[[nodiscard]] int washing() const {
		return int(_washes.size());
	}
	[[nodiscard]] bool empty() const;

private:
	static constexpr auto kDepths = 12;
	static constexpr auto kShifts = 4; // Parts of a pixel.

	struct Drop {
		float64 order = 0.; // Falls while it is less than the strength.
		float64 depth = 0.;
		QPointF tip;
		bool breaks = false;
	};
	struct Streak {
		QPointF tip;
		int depth = 0; // Of kDepths.
		float64 opacity = 0.;
	};
	// Every streak is one of these pictures, that is many times faster than
	// soft lines.
	struct Pictures {
		QImage image;
		std::array<QRect, kDepths> rects; // Of the first of kShifts.
		QPoint tip; // From the left bottom corner of a rect.
		QColor color;
		float64 slant = 0.;
		float64 length = 0.;
		float64 scale = 0.;
	};
	struct Splash {
		QPointF from;
		QPointF speed;
		float64 opacity = 0.;
		float64 lives = 0.;
		float64 passed = 0.;
	};
	struct Branch {
		QPolygonF points;
		float64 width = 1.;
		float64 opacity = 1.;
		float64 starts = 0.;
	};
	struct Bolt {
		std::vector<Branch> branches;
		float64 passed = 0.;
	};
	struct Gust {
		float64 power = 0.;
		float64 passed = 0.;
	};
	struct Column {
		float64 left = 0.;
		float64 delay = 0.;
		float64 speed = 1.;
		float64 streak = 0.;
	};
	struct Wash {
		QImage image;
		QRectF geometry;
		std::vector<Column> columns;
		float64 passed = 0.;
	};

	void resize(QSizeF size, float64 unit);
	void restart(Drop &drop);
	bool breakDrop(
		const Drop &drop,
		float64 wasY,
		const std::vector<Edge> &edges);
	void add(float64 opacity, QPointF from, QPointF to);
	void preparePictures(const QColor &color, float64 scale) const;
	void paintBolts(QPainter &p) const;
	void paintWashes(QPainter &p, const QColor &color) const;

	QSizeF _size;
	float64 _unit = 1.;
	Weather _weather;
	bool _started = false;
	float64 _strength = 0.;
	float64 _slant = 0.;
	float64 _length = 0.; // For all the streaks.
	std::vector<Drop> _drops;
	std::vector<Drop> _single;
	std::vector<Streak> _streaks;
	std::vector<Splash> _splashes;
	mutable Pictures _pictures;
	std::vector<Bolt> _bolts;
	std::vector<Gust> _gusts;
	std::vector<Wash> _washes;

	static constexpr auto kShades = 16;
	std::array<std::vector<QLineF>, kShades> _lines;

};

// Three drops fall in turn, instead of the dots of "typing".
void PaintTyping(
	QPainter &p,
	QRectF rect,
	const QColor &color,
	crl::time now);

// A slanted streak with a sharp top, a piece of a voice message.
void PaintStreak(
	QPainter &p,
	float64 left,
	float64 top,
	float64 height,
	float64 width,
	const QColor &color);

// New messages: first the outline, then the text. The progress is 0..1.
[[nodiscard]] float64 InkOpacity(float64 progress);
[[nodiscard]] QImage Layer(
	QSize size,
	int ratio,
	Fn<void(QPainter&)> paint);

// Goes along the edge of any painted shape.
void PaintOutline(
	QPainter &p,
	const QImage &shape,
	QPoint position,
	float64 progress,
	const QColor &color,
	float64 unit);

} // namespace Zengram::RainPaint
