/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "history/view/media/history_view_file.h"
#include "ui/text/text.h"

namespace Zengram {
struct SplitStatus;
} // namespace Zengram

namespace HistoryView {

// All the parts of a big file, shown as one file. See SplitGroupFor().
class SplitFile final : public File {
public:
	SplitFile(
		not_null<Element*> parent,
		not_null<HistoryItem*> realParent);

	void draw(QPainter &p, const PaintContext &context) const override;
	TextState textState(QPoint point, StateRequest request) const override;

	// The captions of the parts are only for other apps.
	HistoryItem *itemForText() const override {
		return nullptr;
	}

	bool dragItemByHandler(const ClickHandlerPtr &p) const override {
		return false;
	}

	bool needsBubble() const override {
		return true;
	}
	bool customInfoLayout() const override {
		return false;
	}
	bool allowsFastShare() const override {
		return true;
	}
	QMargins bubbleMargins() const override;

protected:
	float64 dataProgress() const override;
	bool dataFinished() const override;
	bool dataLoaded() const override;

private:
	QSize countOptimalSize() override;
	QSize countCurrentSize(int newWidth) override;

	[[nodiscard]] Zengram::SplitStatus status() const;

	Ui::Text::String _name;
	mutable QImage _iconCache;

};

} // namespace HistoryView
