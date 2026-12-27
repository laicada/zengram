/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_bypass_check.h"

#include "base/timer.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "mtproto/connection_tcp.h"
#include "mtproto/facade.h"
#include "mtproto/mtproto_dc_options.h"
#include "mtproto/websocket_bypass.h"
#include "ui/layers/generic_box.h"
#include "ui/vertical_list.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "zengram/zengram_settings.h"
#include "zengram/zengram_version.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

namespace Zengram {
namespace {

using namespace MTP;

constexpr auto kDataCenters = 5;
constexpr auto kTimeout = crl::time(8000);
constexpr auto kMaxActive = 10;
constexpr auto kMaxActiveDirect = 2;

struct Probe {
	int dcId = 0;
	QString ip; // For a regular connection.
	int port = 0;
	std::optional<WebSocketRoute> route;
	QString label;

	details::ConnectionPointer connection;
	crl::time startedAt = 0;
	bool finished = false;
	int ping = 0; // Positive if the data center has answered.
	QString reason;
};

struct Report {
	QString verdict;
	QString servers;
	QString line;
};

class Checker final : public base::has_weak_ptr {
public:
	Checker(not_null<Main::Account*> account, Fn<void()> changed);

	void start();
	[[nodiscard]] int done() const;
	[[nodiscard]] int total() const;
	[[nodiscard]] Report report() const;

private:
	void fill();
	void startNext();
	void startProbe(not_null<Probe*> probe);
	void finish(not_null<Probe*> probe, int ping, const QString &reason);
	void checkTimeouts();

	const base::weak_ptr<Main::Account> _account;
	const Fn<void()> _changed;
	std::vector<std::unique_ptr<Probe>> _probes;
	base::Timer _timer;
	int _mainDcId = 0;

};

[[nodiscard]] bool IsDirect(const Probe &probe) {
	return probe.route && probe.route->id.startsWith(u"direct"_q);
}

Checker::Checker(not_null<Main::Account*> account, Fn<void()> changed)
: _account(account)
, _changed(std::move(changed))
, _timer([=] { checkTimeouts(); }) {
}

void Checker::fill() {
	_probes.clear();
	const auto account = _account.get();
	if (!account) {
		return;
	}
	using Variants = DcOptions::Variants;
	_mainDcId = account->mtp().mainDcId();
	auto own = ParseWebSocketBypassDomains(WebSocketBypassDomains());
	for (auto dcId = 1; dcId <= kDataCenters; ++dcId) {
		const auto options = account->mtp().dcOptions().lookup(
			dcId,
			DcType::Regular,
			false);
		const auto &list = options.data[Variants::IPv4][Variants::Tcp];
		if (!list.empty()) {
			auto probe = std::make_unique<Probe>();
			probe->dcId = dcId;
			probe->ip = QString::fromStdString(list.front().ip);
			probe->port = list.front().port;
			probe->label = u"tcp"_q;
			_probes.push_back(std::move(probe));
		}
		for (const auto &route : WebSocketRoutes(dcId)) {
			auto probe = std::make_unique<Probe>();
			probe->dcId = dcId;
			probe->route = route;
			// The user's own domains are not named, only numbered.
			const auto index = own.indexOf(route.id.section(':', 1));
			probe->label = route.id.section(':', 0, 0)
				+ ((index >= 0) ? QString::number(index + 1) : QString());
			_probes.push_back(std::move(probe));
		}
	}
}

void Checker::start() {
	fill();
	_timer.callEach(crl::time(500));
	startNext();
}

int Checker::done() const {
	return int(ranges::count_if(_probes, [](const auto &probe) {
		return probe->finished;
	}));
}

int Checker::total() const {
	return int(_probes.size());
}

void Checker::startNext() {
	auto active = 0;
	auto direct = 0;
	for (const auto &probe : _probes) {
		if (probe->startedAt && !probe->finished) {
			++active;
			direct += IsDirect(*probe) ? 1 : 0;
		}
	}
	for (const auto &probe : _probes) {
		if (active >= kMaxActive) {
			break;
		} else if (probe->startedAt
			|| (IsDirect(*probe) && direct >= kMaxActiveDirect)) {
			continue;
		}
		++active;
		direct += IsDirect(*probe) ? 1 : 0;
		startProbe(probe.get());
	}
}

void Checker::startProbe(not_null<Probe*> probe) {
	const auto account = _account.get();
	probe->startedAt = crl::now();
	if (!account) {
		probe->finished = true;
		return;
	}
	using Connection = details::AbstractConnection;
	probe->connection = details::ConnectionPointer::New<
		details::TcpConnection>(
			&account->mtp(),
			QThread::currentThread(),
			ProxyData());
	const auto raw = static_cast<details::TcpConnection*>(
		probe->connection.get());
	raw->connect(raw, &Connection::connected, [=] {
		finish(probe, std::max(int(raw->pingTime()), 1), QString());
	});
	raw->connect(raw, &Connection::disconnected, [=] {
		const auto reason = raw->failReason();
		finish(probe, 0, reason.isEmpty() ? u"closed"_q : reason);
	});
	raw->connect(raw, &Connection::error, [=](int code) {
		const auto reason = raw->failReason();
		finish(probe, 0, (code != Connection::kErrorCodeOther)
			? QString::number(code)
			: reason.isEmpty()
			? u"error"_q
			: reason);
	});
	if (probe->route) {
		raw->setWebSocketRoute(*probe->route);
		raw->connectToServer(
			probe->route->address,
			probe->route->port,
			{},
			probe->dcId);
	} else {
		raw->connectToServer(probe->ip, probe->port, {}, probe->dcId);
	}
}

void Checker::finish(
		not_null<Probe*> probe,
		int ping,
		const QString &reason) {
	if (probe->finished) {
		return;
	}
	probe->finished = true;
	probe->ping = ping;
	probe->reason = reason;

	// We may be inside of a signal of this connection.
	crl::on_main(this, [=] {
		probe->connection.reset();
		if (done() == total()) {
			_timer.cancel();
		} else {
			startNext();
		}
		_changed();
	});
}

void Checker::checkTimeouts() {
	const auto now = crl::now();
	for (const auto &probe : _probes) {
		if (probe->startedAt
			&& !probe->finished
			&& now - probe->startedAt >= kTimeout) {
			finish(probe.get(), 0, u"silent"_q);
		}
	}
}

Report Checker::report() const {
	auto result = Report();
	auto lines = QStringList();
	auto parts = QStringList();
	auto unavailable = QStringList();
	auto direct = 0;
	for (auto dcId = 1; dcId <= kDataCenters; ++dcId) {
		auto best = (const Probe*)nullptr;
		auto details = QStringList();
		const auto blocked = (WebSocketBypassTcpVerdict(dcId)
			== TcpVerdict::Blocked);
		for (const auto &probe : _probes) {
			if (probe->dcId != dcId) {
				continue;
			}
			details.push_back(probe->label + '=' + (probe->ping
				? QString::number(probe->ping)
				: probe->reason));
			const auto tcp = !probe->route;
			if (probe->ping && tcp && !blocked) {
				++direct;
			}
			if (probe->ping
				&& (!best || (best->route && probe->ping < best->ping))) {
				best = probe.get();
			}
		}
		parts.push_back(u"DC%1%2 %3"_q.arg(
			QString::number(dcId),
			blocked ? u"(blocked)"_q : QString(),
			details.join(' ')));

		auto name = Tr("Server %1", "Сервер %1").arg(dcId);
		if (dcId == _mainDcId) {
			name += Tr(" (your account)", " (ваш аккаунт)");
		}
		if (!best) {
			unavailable.push_back(QString::number(dcId));
			lines.push_back(name + Tr(": no connection", ": нет связи"));
			continue;
		}
		const auto id = best->route ? best->route->id : QString();
		lines.push_back(name + u": "_q + (id.isEmpty()
			? Tr("directly", "напрямую")
			: (id.startsWith(u"direct"_q) || id == u"relay"_q)
			? Tr("through Telegram Web", "через Telegram Web")
			: id.startsWith(u"worker:"_q)
			? Tr("through a Worker", "через Worker")
			: Tr("through %1", "через %1").arg(id.section(':', 1)))
			+ Tr(", %1 ms", ", %1 мс").arg(best->ping));
	}
	const auto &proxy = Core::App().settings().proxy();
	const auto enabled = WebSocketBypassEnabled();
	result.verdict = (unavailable.size() == kDataCenters)
		? Tr(
			"Nothing works. Check the internet connection. If it is fine, "
			"only a VPN or your own proxy will help here.",
			"Ни один путь не работает. Проверьте интернет. Если он есть, "
			"здесь поможет только VPN или свой прокси.")
		: !unavailable.isEmpty()
		? Tr(
			"Not all servers are available: %1. Some photos, stickers and "
			"channels may not load.",
			"Доступны не все серверы, нет связи с %1. Часть фото, стикеров "
			"и каналов может не грузиться.").arg(unavailable.join(u", "_q))
		: (direct == kDataCenters)
		? Tr(
			"All servers answer directly, the bypass is not needed.",
			"Все серверы отвечают напрямую, обход не нужен.")
		: Tr(
			"The bypass works for all servers.",
			"Обход работает для всех серверов.");
	if (proxy.isEnabled()) {
		result.verdict += ' ' + Tr(
			"A proxy is on now, so the bypass is not used.",
			"Сейчас включён прокси, поэтому обход не используется.");
	} else if (!enabled && direct < kDataCenters) {
		result.verdict += ' ' + Tr(
			"The bypass is off now, turn it on.",
			"Сейчас обход выключен, включите его.");
	}
	result.servers = lines.join('\n');
	result.line = u"Zengram %1, bypass %2, proxy %3, main DC%4 | %5"_q.arg(
		QString::fromLatin1(ZengramVersionStr),
		enabled ? u"on"_q : u"off"_q,
		proxy.isEnabled() ? u"on"_q : u"off"_q,
		QString::number(_mainDcId),
		parts.join(u" | "_q));
	const auto history = WebSocketBypassHistory(_mainDcId);
	if (!history.isEmpty()) {
		result.line += u" | used: "_q + history;
	}
	if (Enabled(Option::UndoSend)) {
		result.line += u" | undo send on"_q;
	}
	if (Enabled(Option::GhostSchedule)) {
		result.line += u" | ghost schedule on"_q;
	}
	return result;
}

} // namespace

void BypassCheckBox(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Account*> account) {
	box->setTitle(rpl::single(Tr("Bypass check", "Проверка обхода")));
	box->setWidth(st::boxWideWidth);

	struct State {
		rpl::variable<QString> verdict;
		rpl::variable<QString> servers;
		std::unique_ptr<Checker> checker;
		bool ready = false;
	};
	const auto state = box->lifetime().make_state<State>();
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		state->verdict.value(),
		st::boxLabel));
	Ui::AddSkip(box->verticalLayout());
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		state->servers.value(),
		st::boxLabel));
	Ui::AddSkip(box->verticalLayout());
	Ui::AddDividerText(box->verticalLayout(), rpl::single(Tr(
		"The copied result has no phone number, name or IP address.",
		"В скопированном результате нет номера, имени и IP-адреса.")));

	const auto update = [=] {
		const auto &checker = *state->checker;
		if (checker.done() < checker.total()) {
			state->verdict = Tr(
				"Checking: %1 of %2. It takes up to half a minute.",
				"Проверяю: %1 из %2. Это займёт до полминуты.").arg(
					QString::number(checker.done()),
					QString::number(checker.total()));
			return;
		}
		const auto report = checker.report();
		state->ready = true;
		state->verdict = report.verdict;
		state->servers = report.servers;
	};
	const auto start = [=] {
		state->ready = false;
		state->servers = QString();
		state->checker = std::make_unique<Checker>(account, update);
		state->checker->start();
		update();
	};
	start();

	box->addButton(rpl::single(Tr("Copy result", "Скопировать")), [=] {
		if (state->ready) {
			QGuiApplication::clipboard()->setText(
				state->checker->report().line);
			box->showToast(Tr("Copied.", "Скопировано."));
		}
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	box->addLeftButton(rpl::single(Tr("Repeat", "Повторить")), [=] {
		if (state->ready) {
			start();
		}
	});
}

} // namespace Zengram
