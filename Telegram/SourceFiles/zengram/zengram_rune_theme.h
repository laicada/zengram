/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/widgets/buttons.h"

class History;
class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class InputField;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Zengram::RunePaint {
struct Cell;
} // namespace Zengram::RunePaint

// Everything here works only in the rune theme, each effect has its own
// switch in the theme editor.
namespace Zengram {

void StartRuneTheme(not_null<Main::Session*> session);

[[nodiscard]] QColor RuneColor();
[[nodiscard]] float64 RuneUnit();

// The chat background.
[[nodiscard]] bool RuneFieldAnimated();
// Once for a frame. Returns true if the background has to be repainted.
[[nodiscard]] bool RuneFieldTick();
void PaintRuneField(QPainter &p, QSize fill, QRect clip);
// The center is in the coordinates of the widget with the background.
void RuneLight(
	not_null<Window::SessionController*> controller,
	not_null<QWidget*> widget,
	QPointF center);

// In all the chats that are shown.
void RuneLightEverywhere();

// Texts of messages.
void RuneMessageAppears(not_null<HistoryItem*> item, bool watched);
void RuneMessageEdited(not_null<HistoryItem*> item, const QString &newText);
void RuneMessageKept(not_null<HistoryItem*> item); // Deleted by the other side.
void RuneChatOpened(not_null<History*> history);
[[nodiscard]] bool RuneMessageTurns(not_null<const HistoryItem*> item);

// Returns false if the text should be painted as usual. The second argument
// of the callback is true when the whole text is needed, not only its part
// on the screen.
[[nodiscard]] bool PaintRuneMessage(
	QPainter &p,
	not_null<const HistoryItem*> item,
	QRect text,
	Fn<void(QPainter&, bool)> paint);

// Deleted messages.
[[nodiscard]] bool RuneCrumbles();
// Takes only messages with a text.
[[nodiscard]] bool RuneCrumble(
	not_null<QWidget*> window,
	not_null<const HistoryItem*> item,
	QRect geometry,
	Fn<void(QPainter&)> paint);

// Undone messages: the runes fly to the message field and become its text.
[[nodiscard]] bool RuneFlies(not_null<const HistoryItem*> item);
void RuneFlightStarts(not_null<HistoryItem*> item);
void RuneFlightEnds();
void SetupRuneFlights(
	not_null<QWidget*> widget,
	Fn<History*()> history,
	Fn<Ui::InputField*()> field,
	Fn<void(TextWithTags)> setText);

// Each typed letter is a rune for a moment.
void SetupRuneTyping(
	not_null<Ui::InputField*> field,
	const style::color &bg);

[[nodiscard]] bool RuneSealShown(PeerData *peer);
class RuneSealButton final : public Ui::RippleButton {
public:
	RuneSealButton(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	void setPeer(PeerData *peer);

protected:
	void paintEvent(QPaintEvent *e) override;
	QImage prepareRippleMask() const override;
	QPoint prepareRippleStartPosition() const override;

private:
	void showLarge();

	const not_null<Window::SessionController*> _controller;
	PeerData *_peer = nullptr;
	bool _closed = false;
	Ui::Animations::Simple _closing;
	rpl::lifetime _peerLifetime;

};

} // namespace Zengram
