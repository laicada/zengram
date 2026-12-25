/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_screenshot.h"

#include "base/call_delayed.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_settings.h"

#include <QtCore/QMimeData>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtWidgets/QWidget>

namespace Zengram {
namespace {

constexpr auto kHideDelay = crl::time(350);
constexpr auto kMinimalSide = 4;

class AreaPicker final : public QWidget {
public:
	AreaPicker(
		QImage shot,
		QRect geometry,
		float64 ratio,
		Fn<void(QImage)> done);

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	[[nodiscard]] QRect selected() const;
	void finish(QImage result);

	QImage _shot;
	float64 _ratio = 1.;
	Fn<void(QImage)> _done;
	QPoint _from;
	QPoint _till;
	bool _dragging = false;
	bool _finished = false;

};

AreaPicker::AreaPicker(
	QImage shot,
	QRect geometry,
	float64 ratio,
	Fn<void(QImage)> done)
: QWidget(nullptr)
, _shot(std::move(shot))
, _ratio(ratio)
, _done(std::move(done)) {
	setWindowFlags(Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint
		| Qt::Tool);
	setAttribute(Qt::WA_DeleteOnClose);
	setCursor(Qt::CrossCursor);
	setMouseTracking(true);
	setGeometry(geometry);
}

QRect AreaPicker::selected() const {
	return QRect(_from, _till).normalized();
}

void AreaPicker::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.drawImage(rect(), _shot);
	const auto area = selected();
	auto shade = QRegion(rect());
	if (_dragging) {
		shade -= QRegion(area);
	}
	p.setClipRegion(shade);
	p.fillRect(rect(), QColor(0, 0, 0, 110));
	p.setClipping(false);
	if (_dragging) {
		p.setPen(QPen(QColor(255, 255, 255), 1));
		p.setBrush(Qt::NoBrush);
		p.drawRect(area.adjusted(0, 0, -1, -1));
	}
}

void AreaPicker::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::RightButton) {
		finish(QImage());
		return;
	} else if (e->button() != Qt::LeftButton) {
		return;
	}
	_dragging = true;
	_from = _till = e->pos();
	update();
}

void AreaPicker::mouseMoveEvent(QMouseEvent *e) {
	if (_dragging) {
		_till = e->pos();
		update();
	}
}

void AreaPicker::mouseReleaseEvent(QMouseEvent *e) {
	if (!_dragging || e->button() != Qt::LeftButton) {
		return;
	}
	_till = e->pos();
	const auto area = selected();
	if (area.width() < kMinimalSide || area.height() < kMinimalSide) {
		_dragging = false;
		update();
		return;
	}
	const auto source = QRect(
		int(area.x() * _ratio),
		int(area.y() * _ratio),
		int(area.width() * _ratio),
		int(area.height() * _ratio));
	finish(_shot.copy(source));
}

void AreaPicker::keyPressEvent(QKeyEvent *e) {
	if (e->key() == Qt::Key_Escape) {
		finish(QImage());
	}
}

void AreaPicker::finish(QImage result) {
	if (_finished) {
		return;
	}
	_finished = true;
	hide();
	if (const auto done = base::take(_done)) {
		done(std::move(result));
	}
	close();
}

struct Shot {
	QImage image;
	QRect geometry;
	float64 ratio = 1.;
};

[[nodiscard]] Shot GrabScreens() {
	auto result = Shot();
	const auto screens = QGuiApplication::screens();
	for (const auto screen : screens) {
		result.geometry = result.geometry.united(screen->geometry());
		result.ratio = std::max(result.ratio, screen->devicePixelRatio());
	}
	if (result.geometry.isEmpty()) {
		return {};
	}
	result.image = QImage(
		result.geometry.size() * result.ratio,
		QImage::Format_ARGB32_Premultiplied);
	result.image.fill(Qt::black);
	auto p = QPainter(&result.image);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	for (const auto screen : screens) {
		const auto geometry = screen->geometry();
		const auto target = QRect(
			(geometry.topLeft() - result.geometry.topLeft()) * result.ratio,
			geometry.size() * result.ratio);
		p.drawPixmap(target, screen->grabWindow(0));
	}
	return result;
}

} // namespace

void StartAreaScreenshot(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto weak = base::make_weak(controller);
	const auto window = controller->widget();
	const auto wasMaximized = window->isMaximized();
	window->showMinimized();

	const auto restore = [=] {
		if (const auto strong = weak.get()) {
			const auto widget = strong->widget();
			if (wasMaximized) {
				widget->showMaximized();
			} else {
				widget->showNormal();
			}
			widget->activateWindow();
		}
	};
	base::call_delayed(kHideDelay, [=] {
		if (!weak) {
			return;
		}
		auto shot = GrabScreens();
		if (shot.image.isNull()) {
			restore();
			return;
		}
		const auto picker = new AreaPicker(
			std::move(shot.image),
			shot.geometry,
			shot.ratio,
			[=](QImage image) {
				restore();
				const auto strong = weak.get();
				if (!strong || image.isNull()) {
					return;
				}
				const auto history = peer->owner().history(peer);
				auto data = std::make_unique<QMimeData>();
				data->setImageData(image);
				strong->content()->filesOrForwardDrop(history, data.get());
			});
		picker->show();
		picker->raise();
		picker->activateWindow();
		picker->setFocus();
	});
}

} // namespace Zengram
