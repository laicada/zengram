/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_rune_awakening.h"

#include "base/call_delayed.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "dialogs/dialogs_key.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "ui/effects/animations.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/themes/window_theme.h"
#include "window/themes/window_themes_embedded.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_look.h"
#include "zengram/zengram_rune_paint.h"
#include "zengram/zengram_rune_theme.h"
#include "zengram/zengram_settings.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

namespace Zengram {
namespace {

using RunePaint::Cell;

constexpr auto kFirstDelay = crl::time(2500);
constexpr auto kNextDelay = crl::time(3000);
constexpr auto kHold = crl::time(1500);
constexpr auto kSealDraw = crl::time(900);
constexpr auto kSealFade = crl::time(350);
constexpr auto kWaveSpeed = 620.; // px in a second.
constexpr auto kRuneFade = 460.;
constexpr auto kTail = crl::time(700);
constexpr auto kFlicker = 700;
constexpr auto kDefaultSeal = RunePaint::Seal{ .left = 4, .right = 7 };

// Counters and "typing" in the whole window.
void SetAftermath(bool active) {
	Look::SetRuneAftermath(active);
	Window::Theme::Background()->appliedEditedPalette();
}

void TurnRuneThemeOn() {
	using namespace Window::Theme;
	const auto list = EmbeddedThemes();
	const auto i = ranges::find(
		list,
		EmbeddedType::Runes,
		&EmbeddedScheme::type);
	if (i == end(list)) {
		return;
	}
	auto &settings = Core::App().settings();
	if (settings.systemDarkModeEnabled()
		&& !settings.systemDarkMode().value_or(true)) {
		// Following the system would refuse to change the mode.
		settings.setSystemDarkModeEnabled(false);
		Core::App().saveSettingsDelayed();
	}
	if (IsNightMode()) {
		ApplyDefaultWithPath(i->path);
	} else {
		ToggleNightMode(i->path);
	}
	KeepApplied();
}

void OfferBox(not_null<Ui::GenericBox*> box) {
	box->setNoContentMargin(true);
	box->setWidth(st::boxWidth);

	const auto unit = RuneUnit();
	const auto container = box->verticalLayout();
	const auto seal = container->add(object_ptr<Ui::RpWidget>(container));
	seal->resize(0, int(96 * unit));
	seal->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(seal);
		RunePaint::PaintSeal(
			p,
			QRectF(seal->rect()).marginsRemoved(
				{ 0., 22. * unit, 0., 14. * unit }),
			kDefaultSeal,
			RuneColor(),
			1.);
	}, seal->lifetime());

	const auto centered = [&](
			const QString &text,
			const style::FlatLabel &labelSt,
			style::margins margin) {
		container->add(
			object_ptr<Ui::FlatLabel>(container, text, labelSt),
			margin,
			style::al_top);
	};
	const auto side = st::boxRowPadding.left();
	centered(
		Tr("Not all the runes are gone", "Не все руны ушли"),
		st::boxTitle,
		{ side, 0, side, int(8 * unit) });
	centered(
		Tr(
			"In the rune theme they stay alive: they light up from messages, "
			"form the text and crumble.",
			"В рунной теме они остаются жить: загораются от сообщений, "
			"складываются в текст и рассыпаются."),
		st::boxLabel,
		{ side, 0, side, int(18 * unit) });

	const auto accepted = std::make_shared<bool>(false);
	const auto add = [&](
			const QString &text,
			const style::RoundButton &buttonSt,
			Fn<void()> callback) {
		const auto button = container->add(
			object_ptr<Ui::RoundButton>(
				container,
				rpl::single(text),
				buttonSt),
			{ side, 0, side, int(8 * unit) });
		button->setTextTransform(
			Ui::RoundButtonTextTransform::NoTransform);
		button->setClickedCallback(std::move(callback));
		return button;
	};
	const auto yes = add(
		Tr("Turn on the rune theme", "Включить рунную тему"),
		st::defaultActiveButton,
		[=] { *accepted = true; box->closeBox(); });
	add(
		Tr("Leave as it was", "Оставить как было"),
		st::defaultLightButton,
		[=] { box->closeBox(); });
	container->widthValue() | rpl::on_next([=](int width) {
		for (const auto child : container->children()) {
			if (const auto button = dynamic_cast<Ui::RoundButton*>(child)) {
				button->setFullWidth(width - 2 * side);
			}
		}
	}, container->lifetime());
	centered(
		Tr(
			"You can turn it on later in Zengram settings, Appearance.",
			"Включить можно и позже, во «Внешнем виде»."),
		st::boxDividerLabel,
		{ side, int(4 * unit), side, int(18 * unit) });

	box->setFocusCallback([=] { yes->setFocus(); });
	// However the box is closed, the last runes must not stay forever.
	box->lifetime().add([=] {
		const auto on = *accepted;
		crl::on_main([=] {
			if (Core::Quitting()) {
				return;
			}
			if (on) {
				TurnRuneThemeOn();
			}
			SetAftermath(false);
			if (on) {
				RuneLightEverywhere();
			}
		});
	});
}

class Awakening final : public Ui::AbstractButton {
public:
	Awakening(
		not_null<Ui::RpWidget*> body,
		RunePaint::Seal seal,
		Fn<void()> done)
	: AbstractButton(body)
	, _seal(seal)
	, _done(std::move(done))
	, _animation([=] { step(); }) {
		setAccessibleName(Tr(
			"Runes turn into the text",
			"Руны превращаются в текст"));
		setGeometry(body->rect());
		capture(body);
		setClickedCallback([=] { finish(); });
		body->sizeValue() | rpl::skip(1) | rpl::on_next([=] {
			// The picture does not fit anymore.
			crl::on_main(this, [=] { finish(); });
		}, lifetime());
		_started = crl::now();
		_animation.start();
		show();
		raise();
		setFocus();
	}

	~Awakening() {
		// The window is closed in the middle, nobody will offer the theme.
		if (!_finished && !Core::Quitting()) {
			SetAftermath(false);
		}
	}

protected:
	void keyPressEvent(QKeyEvent *e) override {
		if (e->key() == Qt::Key_Escape) {
			finish();
		} else {
			AbstractButton::keyPressEvent(e);
		}
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto now = crl::now();
		const auto elapsed = now - _started;
		const auto unit = RuneUnit();
		const auto speed = kWaveSpeed * unit;
		const auto radius = (elapsed > kHold)
			? ((elapsed - kHold) * speed / 1000.)
			: 0.;
		p.drawImage(0, 0, _without);
		if (radius > 0.) {
			auto circle = QPainterPath();
			circle.addEllipse(_center, radius, radius);
			p.save();
			p.setClipPath(circle);
			p.drawPixmap(0, 0, _usual);
			p.restore();
		}
		const auto color = RuneColor();
		for (auto i = 0, count = int(_cells.size()); i != count; ++i) {
			const auto &cell = _cells[i];
			const auto passed = (radius - _distances[i]) * 1000. / speed;
			if (cell.rune < 0 || passed >= kRuneFade) {
				continue;
			}
			const auto part = std::max(passed, 0.) / kRuneFade;
			const auto seed = RunePaint::Mix(uint32(i), 3);
			const auto period = kFlicker + int(seed % kFlicker) * 2;
			const auto number = (elapsed + seed % period) / period;
			RunePaint::Paint(p, {
				.rune = RunePaint::RuneFor(
					RunePaint::Mix(seed, uint32(number))),
				.center = cell.rect.center(),
				.height = cell.rect.height() * 0.58,
				.opacity = (passed <= 0.)
					? 0.62
					: (part < 0.35)
					? (0.62 + 0.38 * part / 0.35)
					: ((1. - part) / 0.65),
				.glow = (part < 0.35) ? (part / 0.35) : (1. - part) / 0.65,
			}, color);
		}
		if (radius > 0.) {
			paintRing(p, radius, color);
		}
		paintSeal(p, elapsed, color);
	}

private:
	void capture(not_null<Ui::RpWidget*> body) {
		Ui::SendPendingMoveResizeEvents(body);
		_usual = Ui::GrabWidget(body);
		const auto ratio = style::DevicePixelRatio();
		_without = QImage(
			size() * ratio,
			QImage::Format_ARGB32_Premultiplied);
		_without.setDevicePixelRatio(ratio);
		_without.fill(st::windowBg->c);
		_cells = RunePaint::ScanText([&](QPainter &p) {
			body->render(
				&p,
				QPoint(),
				body->rect(),
				QWidget::DrawChildren | QWidget::IgnoreMask);
		}, size(), &_without);
		_center = QPointF(width() / 2., height() / 2.);
		_distances.reserve(_cells.size());
		for (const auto &cell : _cells) {
			const auto shift = cell.rect.center() - _center;
			_distances.push_back(std::hypot(shift.x(), shift.y()));
		}
		_farthest = std::hypot(_center.x(), _center.y());
	}

	void paintRing(QPainter &p, float64 radius, const QColor &color) {
		const auto unit = RuneUnit();
		const auto inner = std::max(radius - 130. * unit, 0.);
		const auto outer = radius + 14. * unit;
		const auto left = std::max(1. - radius / _farthest, 0.);
		auto gradient = QRadialGradient(_center, outer);
		auto clear = color;
		clear.setAlpha(0);
		auto bright = color;
		bright.setAlphaF(0.17 * (0.35 + 0.65 * left));
		const auto from = inner / outer;
		gradient.setColorAt(0., clear);
		gradient.setColorAt(from, clear);
		gradient.setColorAt(from + (1. - from) * 0.88, bright);
		gradient.setColorAt(1., clear);
		p.fillRect(rect(), gradient);
	}

	void paintSeal(QPainter &p, crl::time elapsed, const QColor &color) {
		const auto opacity = (elapsed < kHold)
			? 1.
			: (1. - (elapsed - kHold) / float64(kSealFade));
		if (opacity <= 0.) {
			return;
		}
		const auto drawn = std::clamp(elapsed / float64(kSealDraw), 0., 1.);
		const auto size = std::min({
			240. * RuneUnit(),
			width() * 0.6,
			height() * 0.6,
		});
		auto back = QRadialGradient(_center, size * 0.75);
		auto bg = st::windowBg->c;
		bg.setAlphaF(0.92);
		back.setColorAt(0., bg);
		back.setColorAt(0.7, bg);
		bg.setAlpha(0);
		back.setColorAt(1., bg);
		p.setOpacity(opacity);
		p.fillRect(rect(), back);
		RunePaint::PaintSealRing(
			p,
			_center,
			size * 0.44,
			_seal,
			color,
			(1. - anim::easeOutCubic(1., drawn)) * 0.6);
		RunePaint::PaintSeal(
			p,
			QRectF(
				_center.x() - size * 0.2,
				_center.y() - size * 0.3,
				size * 0.4,
				size * 0.6),
			_seal,
			color,
			1.,
			drawn);
		p.setOpacity(1.);
	}

	void step() {
		const auto duration = kHold
			+ crl::time(_farthest * 1000. / (kWaveSpeed * RuneUnit()))
			+ kTail;
		if (crl::now() - _started >= duration) {
			finish();
		} else {
			update();
		}
	}

	void finish() {
		if (_finished) {
			return;
		}
		_finished = true;
		_animation.stop();
		hide();
		deleteLater();
		if (const auto done = _done) {
			done();
		}
	}

	const RunePaint::Seal _seal;
	const Fn<void()> _done;
	Ui::Animations::Basic _animation;
	QPixmap _usual;
	QImage _without; // The same picture without any text.
	std::vector<Cell> _cells;
	std::vector<float64> _distances;
	QPointF _center;
	float64 _farthest = 1.;
	crl::time _started = 0;
	bool _finished = false;

};

[[nodiscard]] bool CanShow(not_null<Window::Controller*> window) {
	const auto controller = window->sessionController();
	const auto widget = window->widget();
	return controller
		&& !window->locked()
		&& !Core::App().passcodeLocked()
		&& !window->isLayerShown()
		&& widget->isActive()
		&& !widget->isMinimized()
		&& !controller->session().data().chatsList()->empty();
}

[[nodiscard]] RunePaint::Seal SealFor(
		not_null<Window::SessionController*> controller) {
	const auto peer = controller->activeChatCurrent().peer();
	return (peer && peer->isUser() && !peer->isSelf())
		? RunePaint::SealFor(
			peerToUser(peer->id).bare,
			controller->session().userId().bare)
		: kDefaultSeal;
}

void Wait(not_null<Window::Controller*> window, crl::time delay) {
	base::call_delayed(delay, window->widget(), [=] {
		if (AwakeningShown()) {
			return;
		} else if (!CanShow(window)) {
			Wait(window, kNextDelay);
			return;
		}
		SetAwakeningShown();
		ShowRuneAwakening(window);
	});
}

} // namespace

void ScheduleRuneAwakening(not_null<Window::Controller*> window) {
	static auto waiting = QPointer<QWidget>();
	if (AwakeningShown()
		|| !window->isPrimary()
		|| waiting == window->widget().get()) {
		return;
	}
	waiting = window->widget().get();
	Wait(window, kFirstDelay);
}

void ShowRuneAwakening(not_null<Window::Controller*> window) {
	const auto controller = window->sessionController();
	if (!controller) {
		return;
	}
	const auto already = Look::RuneTheme();
	const auto offer = crl::guard(window->widget(), [=] {
		if (already) {
			RuneLightEverywhere();
		} else if (Core::App().passcodeLocked()) {
			SetAftermath(false);
			Core::App().passcodeLockChanges(
			) | rpl::filter([](bool locked) {
				return !locked;
			}) | rpl::take(1) | rpl::on_next([=] {
				crl::on_main(window->widget(), [=] {
					if (window->sessionController()) {
						window->show(Box(OfferBox));
					}
				});
			}, window->widget()->lifetime());
		} else if (window->sessionController()) {
			window->show(Box(OfferBox));
		} else {
			SetAftermath(false);
		}
	});
	if (!already) {
		SetAftermath(true);
	}
	if (anim::Disabled()) {
		offer();
		return;
	}
	Ui::CreateChild<Awakening>(
		window->widget()->bodyWidget(),
		SealFor(controller),
		offer);
}

} // namespace Zengram
