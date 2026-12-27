/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/timer.h"
#include "ui/effects/animations.h"
#include "zengram/zengram_rain_paint.h"

class History;
class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace HistoryView {
class Element;
} // namespace HistoryView

namespace Ui {
class ChatTheme;
class InputField;
struct ChatPaintContext;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Zengram {

struct RainBubble {
	QRect rect;
	QRegion cover; // Nothing to repaint there, can be empty.
};

// The rain on the background of one chat: always in the rain theme, in any
// theme while the rain event goes.
class Rain final {
public:
	// All the rects are in the parent coordinates.
	struct Delegate {
		Fn<QRect()> area; // Of the messages. Empty while they are hidden.
		Fn<std::vector<RainBubble>()> bubbles; // From the top to the bottom.
		Fn<History*()> history;
		Fn<Ui::InputField*()> field;
	};

	Rain(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		Delegate delegate);
	~Rain();

	void chatOpened();
	void itemAdded(not_null<const HistoryItem*> item);
	void paint(QPainter &p, QRect clip) const;

private:
	friend bool RainWash(
		not_null<QWidget*> window,
		not_null<const HistoryItem*> item,
		QRect geometry,
		QRect bubble,
		Fn<void(QPainter&)> paint);

	void wake();
	void tick();
	void setIdle();
	[[nodiscard]] QRegion coveredBy(
		const std::vector<RainBubble> &bubbles) const;
	void watchTyping();
	void addFirstDrops();
	void refreshChat();
	[[nodiscard]] std::optional<float64> voiceStrength() const;
	[[nodiscard]] bool strikes(not_null<const HistoryItem*> item);

	const not_null<QWidget*> _parent;
	const not_null<Window::SessionController*> _controller;
	const Delegate _delegate;

	RainPaint::Field _field;
	RainPaint::Weather _weather;
	History *_weatherFor = nullptr;
	QRect _area;
	QRegion _covered;
	base::Timer _timer; // While there is nothing to show.
	Ui::Animations::Basic _animation;
	crl::time _ticked = 0;
	crl::time _opened = 0;
	crl::time _typed = 0;
	crl::time _struck = 0;
	crl::time _openingPassed = 0;
	QPointer<Ui::InputField> _typingIn;
	rpl::lifetime _typingLifetime;
	rpl::lifetime _lifetime;

};

// No snow at the same time.
[[nodiscard]] bool Raining();

// While the event goes: a plain background instead of the usual one, own
// wallpapers only become darker.
void PaintRainBackground(
	QPainter &p,
	not_null<Window::SessionController*> controller,
	not_null<Ui::ChatTheme*> theme,
	QRect clip);

// New messages: first the outline, then the text.
void StartRainMessages(not_null<Main::Session*> session);
void RainMessageAppears(not_null<HistoryItem*> item);

// Returns false if the message should be painted as usual.
[[nodiscard]] bool PaintRainMessage(
	QPainter &p,
	not_null<const HistoryView::Element*> view,
	const Ui::ChatPaintContext &context,
	Fn<void(QPainter&, const Ui::ChatPaintContext&)> paint);

// The rain repaints only the background around messages, so that it is smooth
// in chats where messages take long to paint. The top is of the view.
[[nodiscard]] bool RainOnlyAround(
	const QRegion &painted,
	not_null<const HistoryView::Element*> view,
	int top,
	const Ui::ChatPaintContext &context);

// Deleted messages are washed down behind the others. The geometry is in the
// window coordinates and the bubble is inside of it.
[[nodiscard]] bool RainWashes();
[[nodiscard]] bool RainWash(
	not_null<QWidget*> window,
	not_null<const HistoryItem*> item,
	QRect geometry,
	QRect bubble,
	Fn<void(QPainter&)> paint);

} // namespace Zengram
