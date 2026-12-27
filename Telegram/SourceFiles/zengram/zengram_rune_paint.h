/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "crl/crl_time.h"

#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

// Everything the rune theme draws. Runes are strokes, not letters of a font,
// so they look the same on every system.
namespace Zengram::RunePaint {

[[nodiscard]] uint32 Mix(uint32 a, uint32 b);
[[nodiscard]] int RuneFor(uint32 seed);

struct Draw {
	int rune = 0;
	QPointF center;
	float64 height = 0.;
	float64 opacity = 1.;
	float64 glow = 0.;
	float64 angle = 0.; // Radians.
	int tilt = 0; // From -2 to 2, much faster than an angle.
};
void Paint(QPainter &p, const Draw &draw, const QColor &color);

// A character found while painting a text.
struct Cell {
	QRectF rect;
	int rune = -1; // Spaces and punctuation have no rune.
	float64 place = 0.; // From 0. for the first one to 1. for the last one.
	float64 jitter = 0.;
};

// Runs the painting without showing it and returns the characters. The other
// things that were painted go to the image, if there is one.
[[nodiscard]] std::vector<Cell> ScanText(
	Fn<void(QPainter&)> paint,
	QSize size,
	QImage *rest = nullptr);

// Text turns into runes, stays so for a while and becomes text again. Without
// the first part it is in runes from the beginning. All in milliseconds.
struct Turn {
	int toRunes = 0;
	int hold = 0;
	int lead = 0;
	int toText = 0;
};
[[nodiscard]] int TurnDuration(const Turn &turn);
[[nodiscard]] bool TurnShowsOld(const Turn &turn, int elapsed);
void PaintTurn(
	QPainter &p,
	const std::vector<Cell> &cells,
	const Turn &turn,
	int elapsed,
	const QColor &color,
	Fn<void(QPainter&)> text);

// Runes on the chat background. The place of each one depends only on its
// number, so all the widgets of the chat paint the same picture.
class Field final {
public:
	// From the center of any chat if the size is empty.
	void light(QSize fill, QPointF center, crl::time now);
	void breathe(bool idle, crl::time now);
	void clear();
	[[nodiscard]] bool fast(crl::time now) const;

	void paint(
		QPainter &p,
		QSize fill,
		const QRect &clip,
		const QColor &color,
		float64 light,
		float64 unit,
		crl::time now) const;

private:
	struct Wave {
		QSize fill;
		QPointF center;
		crl::time started = 0;
	};
	std::vector<Wave> _waves;
	float64 _breath = 0.;
	crl::time _breathed = 0;

};

// Runes that fall off a deleted message or fly to the message field.
struct Bit {
	int rune = 0;
	QPointF from;
	QPointF to;
	QPointF speed;
	float64 height = 0.;
	float64 turn = 0.;
	float64 arc = 0.;
	int delay = 0;
	int life = 0;
	bool flies = false;
};
[[nodiscard]] std::vector<Bit> CrumbleBits(
	const std::vector<Cell> &cells,
	float64 unit);
[[nodiscard]] std::vector<Bit> FlyingBits(
	const std::vector<Cell> &cells,
	const QRectF &to,
	float64 unit);
[[nodiscard]] int BitsDuration(const std::vector<Bit> &bits);
void PaintBits(
	QPainter &p,
	const std::vector<Bit> &bits,
	int elapsed,
	const QColor &color,
	float64 unit);

void PaintFrame(QPainter &p, const QRectF &rect, const QColor &color);
[[nodiscard]] float64 FrameExtraWidth(float64 height);

// "typing" in runes. Returns the width.
int PaintStatus(
	QPainter &p,
	QPointF leftCenter,
	float64 height,
	int count,
	const QColor &color,
	crl::time now);
[[nodiscard]] int StatusWidth(float64 height, int count);

struct Seal {
	int left = 0;
	int right = 0;
};
[[nodiscard]] Seal SealFor(uint64 one, uint64 other);
void PaintSeal(
	QPainter &p,
	const QRectF &rect,
	const Seal &seal,
	const QColor &color,
	float64 lit,
	float64 drawn = 1.);
void PaintSealRing(
	QPainter &p,
	QPointF center,
	float64 radius,
	const Seal &seal,
	const QColor &color,
	float64 turned);

} // namespace Zengram::RunePaint
