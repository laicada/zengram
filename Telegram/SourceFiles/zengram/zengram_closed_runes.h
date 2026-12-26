/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/object_ptr.h"

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Zengram {

// Text of the closed section. Its runes fade out one by one and light up
// as other ones. The place of each rune is fixed, so lines never jump.
// All of them change in a wave under the mouse, or on each event of waves:
// in that case the mouse goes through to the parent.
[[nodiscard]] object_ptr<Ui::RpWidget> MakeClosedRunes(
	QWidget *parent,
	const QString &text,
	const style::font &font,
	const style::color &color,
	rpl::producer<> waves = nullptr);

// The same for places that take only plain text: runes change at once.
[[nodiscard]] rpl::producer<QString> ClosedRunesValue(const QString &text);

} // namespace Zengram
