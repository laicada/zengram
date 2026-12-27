/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_theme_offer.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/themes/window_theme.h"
#include "window/themes/window_themes_embedded.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_rune_theme.h"
#include "zengram/zengram_settings.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

namespace Zengram {

void TurnThemeOn(Window::Theme::EmbeddedType type) {
	using namespace Window::Theme;
	const auto list = EmbeddedThemes();
	const auto i = ranges::find(list, type, &EmbeddedScheme::type);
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

bool CanOfferTheme(not_null<Window::Controller*> window) {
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

void ThemeOfferBox(not_null<Ui::GenericBox*> box, ThemeOffer offer) {
	box->setNoContentMargin(true);
	box->setWidth(st::boxWidth);

	const auto unit = RuneUnit();
	const auto container = box->verticalLayout();
	const auto picture = container->add(
		object_ptr<Ui::RpWidget>(container));
	picture->resize(0, int(96 * unit));
	picture->paintRequest() | rpl::on_next([=, paint = offer.picture] {
		auto p = QPainter(picture);
		paint(p, QRectF(picture->rect()).marginsRemoved(
			{ 0., 22. * unit, 0., 14. * unit }));
	}, picture->lifetime());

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
		offer.title,
		st::boxTitle,
		{ side, 0, side, int(8 * unit) });
	centered(
		offer.about,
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
		offer.accept,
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
	box->lifetime().add([=, done = offer.done] {
		const auto on = *accepted;
		crl::on_main([=] {
			if (!Core::Quitting()) {
				done(on);
			}
		});
	});
}

} // namespace Zengram
