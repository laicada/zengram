/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_peers.h"

#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_peer.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "ui/layers/show.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "window/main_window.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_account.h"
#include "zengram/zengram_settings.h"

#include <QtWidgets/QApplication>

#include "styles/style_menu_icons.h"

namespace Zengram {
namespace {

const auto kOnlineAlerts = u"online_alerts"_q;

// Right after start many users arrive online at once: don't alert then.
constexpr auto kStartQuietPeriod = crl::time(15000);

void AlertOnline(not_null<UserData*> user) {
	const auto window = Core::App().activePrimaryWindow();
	if (!window) {
		return;
	}
	window->uiShow()->showToast(
		Tr("%1 is online", "%1 в сети").arg(user->name()));
	QApplication::alert(window->widget());
}

} // namespace

void StartSession(not_null<Main::Session*> session) {
	StartApp();

	struct State {
		base::flat_set<PeerId> online;
		crl::time started = 0;
	};
	const auto state = session->lifetime().make_state<State>();
	state->started = crl::now();

	session->changes().peerUpdates(
		Data::PeerUpdate::Flag::OnlineStatus
	) | rpl::on_next([=](const Data::PeerUpdate &update) {
		const auto user = update.peer->asUser();
		if (!user
			|| !PeerInList(session, kOnlineAlerts, user->id)) {
			return;
		}
		const auto now = base::unixtime::now();
		if (!user->lastseen().isOnline(now)) {
			state->online.remove(user->id);
		} else if (state->online.emplace(user->id).second
			&& (crl::now() - state->started >= kStartQuietPeriod)) {
			AlertOnline(user);
		}
	}, session->lifetime());
}

void FillPeerMenu(
		not_null<PeerData*> peer,
		not_null<Window::SessionController*> controller,
		const Ui::Menu::MenuCallback &addAction) {
	const auto user = peer->asUser();
	if (!user
		|| user->isSelf()
		|| user->isBot()
		|| user->isInaccessible()) {
		return;
	}
	const auto session = &user->session();
	const auto id = user->id;
	const auto on = PeerInList(session, kOnlineAlerts, id);
	addAction(
		(on
			? Tr("Don't alert when online", "Не уведомлять о входе в сеть")
			: Tr("Alert when online", "Уведомить, когда в сети")),
		[=] {
			SetPeerInList(session, kOnlineAlerts, id, !on);
			controller->showToast(on
				? Tr("Alerts are off.", "Уведомления о входе в сеть выключены.")
				: Tr(
					"You'll see an alert when they come online.",
					"Zengram сообщит, когда человек появится в сети."));
		},
		&st::menuIconProfile);
}

} // namespace Zengram
