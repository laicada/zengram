/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_split_view.h"

#include "data/data_file_click_handler.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_cursor_state.h"
#include "history/view/history_view_element.h"
#include "ui/chat/chat_style.h"
#include "ui/chat/chat_theme.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/text/text_options.h"
#include "zengram/zengram_settings.h"
#include "zengram/zengram_split_files.h"

#include "styles/style_chat.h"

namespace HistoryView {
namespace {

using Status = Zengram::SplitStatus;
using State = Status::State;

class SplitClickHandler final : public FileClickHandler {
public:
	SplitClickHandler(
		not_null<Data::Session*> owner,
		FullMsgId context)
	: FileClickHandler(context)
	, _owner(owner) {
	}

protected:
	void onClickImpl() const override {
		if (const auto item = _owner->message(context())) {
			Zengram::SplitFileClicked(item);
		}
	}

private:
	const not_null<Data::Session*> _owner;

};

[[nodiscard]] QString ProgressText(int64 done, int64 total) {
	return Zengram::Tr("%1 of %2", "%1 из %2").arg(
		Ui::FormatSizeText(done),
		Ui::FormatSizeText(total));
}

[[nodiscard]] QString StatusText(const Status &status) {
	const auto total = Ui::FormatSizeText(status.total);
	const auto progress = ProgressText(status.done, status.total);
	switch (status.state) {
	case State::Ready:
		return (status.known && status.known < status.count)
			? (total + ", " + Zengram::Tr(
				"parts here: %1 of %2",
				"есть частей: %1 из %2"
			).arg(status.known).arg(status.count))
			: total;
	case State::Saved: return total;
	case State::Loading:
	case State::Sending: return progress;
	case State::LoadPaused:
	case State::SendPaused:
		return Zengram::Tr("Paused, ", "Пауза, ") + progress;
	case State::LoadWaiting:
		return Zengram::Tr(
			"Waiting for part %1 of %2",
			"Ждём часть %1 из %2").arg(status.part).arg(status.count);
	case State::Joining:
		return Zengram::Tr(
			"Joining, part %1 of %2",
			"Собираем, часть %1 из %2").arg(status.part).arg(status.count);
	}
	Unexpected("State in StatusText.");
}

// The width must not depend on the state.
[[nodiscard]] int MaxStatusWidth(const Status &status) {
	auto copy = status;
	copy.done = status.total;
	copy.part = copy.count;
	copy.known = std::max(copy.count - 1, 1);
	auto result = 0;
	for (const auto state : {
		State::Ready,
		State::LoadPaused,
		State::LoadWaiting,
		State::Joining,
	}) {
		copy.state = state;
		accumulate_max(result, st::normalFont->width(StatusText(copy)));
	}
	return result;
}

} // namespace

SplitFile::SplitFile(
	not_null<Element*> parent,
	not_null<HistoryItem*> realParent)
: File(parent, realParent)
, _name(st::semiboldTextStyle, Zengram::SplitFileName(realParent)) {
	const auto handler = std::make_shared<SplitClickHandler>(
		&realParent->history()->owner(),
		realParent->fullId());
	setLinks(
		FileClickHandlerPtr(handler),
		FileClickHandlerPtr(handler),
		FileClickHandlerPtr(handler));
}

Status SplitFile::status() const {
	return Zengram::ComputeSplitStatus(_realParent);
}

QMargins SplitFile::bubbleMargins() const {
	return st::msgPadding;
}

float64 SplitFile::dataProgress() const {
	const auto now = status();
	return (now.active() && now.total > 0)
		? (now.done / float64(now.total))
		: 0.;
}

bool SplitFile::dataFinished() const {
	return !status().active();
}

bool SplitFile::dataLoaded() const {
	return !status().active();
}

QSize SplitFile::countOptimalSize() {
	const auto &st = st::msgFileLayout;
	const auto left = st.padding.left() + st.thumbSize + st.thumbSkip;
	const auto text = std::max(
		_name.maxWidth() + st.padding.right(),
		(MaxStatusWidth(status())
			+ _parent->skipBlockWidth()
			+ st::msgPadding.right()));
	const auto maxWidth = std::clamp(
		left + text,
		st::msgFileMinWidth,
		st::msgMaxWidth);
	auto minHeight = st.padding.top() + st.thumbSize + st.padding.bottom();
	if (!isBubbleTop()) {
		minHeight -= st::msgFileTopMinus;
	}
	return { maxWidth, minHeight };
}

QSize SplitFile::countCurrentSize(int newWidth) {
	auto result = File::countCurrentSize(newWidth);
	if (isBubbleBottom() && result.width() < maxWidth()) {
		// Keep the status and the time apart.
		result.setHeight(result.height()
			+ st::msgDateFont->height
			- st::msgDateDelta.y());
	}
	return result;
}

void SplitFile::draw(QPainter &p, const PaintContext &context) const {
	if (width() < st::msgPadding.left() + st::msgPadding.right() + 1) {
		return;
	}
	Zengram::SplitFileShown(_realParent);

	const auto now = status();
	const auto active = now.active();
	if (active) {
		ensureAnimation();
		if (!_animation->radial.animating()) {
			_animation->radial.start(dataProgress());
		}
	}
	const auto radial = isRadialAnimation();

	const auto stm = context.messageStyle();
	const auto &st = st::msgFileLayout;
	const auto topMinus = isBubbleTop() ? 0 : st::msgFileTopMinus;
	const auto inner = style::rtlrect(
		st.padding.left(),
		st.padding.top() - topMinus,
		st.thumbSize,
		st.thumbSize,
		width());
	{
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(stm->msgFileBg);
		p.drawEllipse(inner);
	}

	const auto paintContent = [&](QPainter &q) {
		if (now.state == State::SendPaused) {
			// The same arrow, but up.
			const auto center = QRectF(inner).center();
			q.save();
			q.translate(center);
			q.scale(1., -1.);
			q.translate(-center);
			stm->historyFileDownload.paintInCenter(q, inner);
			q.restore();
		} else {
			const auto &icon = (now.state == State::Saved)
				? stm->historyFileDocument
				: (now.state == State::Ready
					|| now.state == State::LoadPaused)
				? stm->historyFileDownload
				: (now.state == State::LoadWaiting
					|| now.state == State::Joining)
				? stm->historyFileWaiting
				: stm->historyFileCancel;
			icon.paintInCenter(q, inner);
		}
		if (radial) {
			const auto line = st::msgFileRadialLine;
			_animation->radial.draw(
				q,
				inner.marginsRemoved({ line, line, line, line }),
				line,
				stm->historyFileRadialFg);
		}
	};
	if (!usesBubblePattern(context)) {
		paintContent(p);
	} else {
		Ui::PaintPatternBubblePart(
			p,
			context.viewport,
			context.bubblesPattern->pixmap,
			inner,
			paintContent,
			_iconCache);
	}

	const auto left = st.padding.left() + st.thumbSize + st.thumbSkip;
	const auto available = width() - left - st.padding.right();
	p.setPen(stm->historyFileNameFg);
	_name.draw(p, {
		.position = QPoint(left, st.nameTop - topMinus),
		.outerWidth = width(),
		.availableWidth = available,
		.elisionLines = 1,
		.elisionMiddle = true,
	});
	p.setFont(st::normalFont);
	p.setPen(stm->mediaFg);
	Ui::DrawTextLeft(
		p,
		left,
		st.statusTop - topMinus,
		width(),
		st::normalFont->elided(StatusText(now), available));
}

TextState SplitFile::textState(QPoint point, StateRequest request) const {
	auto result = TextState(_parent);
	if (QRect(0, 0, width(), height()).contains(point)) {
		result.link = _openl;
	}
	return result;
}

} // namespace HistoryView
