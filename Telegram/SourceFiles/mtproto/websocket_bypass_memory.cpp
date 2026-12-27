/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/websocket_bypass_memory.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <algorithm>

namespace MTP {
namespace {

constexpr auto kMaxNetworks = 16;
constexpr auto kFirstBlock = int64_t(30 * 60);
constexpr auto kMaxBlock = int64_t(2 * 60 * 60);
constexpr auto kTcpWinLives = int64_t(24 * 60 * 60);
constexpr auto kRouteWinLives = int64_t(6 * 60 * 60);
constexpr auto kStallWindow = int64_t(3 * 60);
constexpr auto kStallsToBlock = 2;
constexpr auto kLossesToBlock = 2;
constexpr auto kFailsToRest = 2;
constexpr auto kFirstRest = int64_t(60);
constexpr auto kMaxRest = int64_t(30 * 60);
constexpr auto kFirstDistrust = int64_t(10 * 60);
constexpr auto kMaxDistrust = int64_t(2 * 60 * 60);
constexpr auto kStallsLive = int64_t(30 * 60); // After the distrust.
constexpr auto kStallsToDistrust = 2;
constexpr auto kSlowLives = int64_t(60 * 60);
constexpr auto kPingLives = int64_t(6 * 60 * 60);
constexpr auto kSlowPing = 600;
constexpr auto kPingStep = 150;
constexpr auto kMaxPing = 60 * 1000;

[[nodiscard]] QString RouteKey(const QString &id, int dcId) {
	return id + '/' + QString::number(dcId);
}

// A clock moved back must not keep records forever.
[[nodiscard]] bool Fresh(int64_t at, int64_t lives, int64_t now) {
	return at && (at <= now + 60) && (now - at < lives);
}

// All connections freeze when the network disappears, each in its own time.
// Only a freeze of a connection made after the last one is a new one.
[[nodiscard]] bool SameStall(int64_t stalledAt, int64_t usedAt, int64_t now) {
	return Fresh(stalledAt, kStallWindow, now) && (usedAt < stalledAt);
}

// A single freeze may be a sleep or a lost network, not the route itself.
[[nodiscard]] int64_t DistrustFor(int stalls) {
	return (stalls < kStallsToDistrust)
		? 0
		: std::min(
			kFirstDistrust << std::min(stalls - kStallsToDistrust, 4),
			kMaxDistrust);
}

[[nodiscard]] QJsonValue Time(int64_t value) {
	return QJsonValue(double(value));
}

[[nodiscard]] int64_t Time(const QJsonObject &from, const char *key) {
	return int64_t(from.value(QLatin1String(key)).toDouble());
}

} // namespace

void BypassMemory::setNetwork(const QString &key, int64_t now) {
	_key = key;
	_networks[key].usedAt = now;
	while (int(_networks.size()) > kMaxNetworks) {
		auto oldest = _networks.end();
		for (auto i = _networks.begin(); i != _networks.end(); ++i) {
			if (i->first != _key
				&& (oldest == _networks.end()
					|| i->second.usedAt < oldest->second.usedAt)) {
				oldest = i;
			}
		}
		_networks.erase(oldest);
	}
}

const BypassMemory::Network *BypassMemory::current() const {
	const auto i = _networks.find(_key);
	return (i != _networks.end()) ? &i->second : nullptr;
}

TcpVerdict BypassMemory::tcp(int dcId, int64_t now) const {
	const auto network = current();
	if (!network) {
		return TcpVerdict::Unknown;
	}
	const auto verdict = [&](const Tcp &tcp) {
		return (tcp.blockedTill > now
			&& tcp.blockedTill <= now + kMaxBlock)
			? TcpVerdict::Blocked
			: Fresh(tcp.wonAt, kTcpWinLives, now)
			? TcpVerdict::Works
			: TcpVerdict::Unknown;
	};
	const auto i = network->tcp.find(dcId);
	if (i != network->tcp.end()) {
		const auto own = verdict(i->second);
		if (own != TcpVerdict::Unknown) {
			return own;
		}
	}
	// Nothing is known about this data center: judge by the others.
	auto result = TcpVerdict::Unknown;
	for (const auto &[otherId, tcp] : network->tcp) {
		const auto other = verdict(tcp);
		if (other == TcpVerdict::Works) {
			return TcpVerdict::Unknown;
		} else if (other == TcpVerdict::Blocked) {
			result = other;
		}
	}
	return result;
}

bool BypassMemory::anyTcpBlocked(int64_t now) const {
	const auto network = current();
	return network && std::any_of(
		network->tcp.begin(),
		network->tcp.end(),
		[&](const auto &pair) {
			return (tcp(pair.first, now) == TcpVerdict::Blocked);
		});
}

void BypassMemory::block(Tcp &tcp, int64_t now) {
	auto duration = kFirstBlock;
	for (auto i = 0; i != tcp.level && duration < kMaxBlock; ++i) {
		duration *= 4;
	}
	tcp.level = std::min(tcp.level + 1, 4);
	tcp.blockedTill = now + std::min(duration, kMaxBlock);
}

void BypassMemory::tcpWon(int dcId, int64_t now) {
	auto &tcp = _networks[_key].tcp[dcId];
	if (tcp.blockedTill > now) {
		// It was the last resort and it did connect. If it froze before,
		// one more freeze is enough to stop trusting it again.
		tcp.blockedTill = 0;
		if (tcp.stalls) {
			tcp.stalls = kStallsToBlock - 1;
			tcp.stalledAt = now;
		}
	}
	tcp.losses = 0;
	tcp.level = std::max(tcp.level - 1, 0);
	tcp.wonAt = now;
}

void BypassMemory::tcpLost(int dcId, int64_t now) {
	auto &tcp = _networks[_key].tcp[dcId];
	if (tcp.blockedTill > now) {
		return;
	}
	// A single lost packet is enough for TCP to be late once.
	if (++tcp.losses >= kLossesToBlock) {
		tcp.losses = 0;
		block(tcp, now);
	}
}

void BypassMemory::tcpStalled(int dcId, int64_t now, int64_t usedAt) {
	auto &tcp = _networks[_key].tcp[dcId];
	if (SameStall(tcp.stalledAt, usedAt, now)) {
		return;
	} else if (!Fresh(tcp.stalledAt, kStallWindow, now)) {
		tcp.stalls = 0;
	}
	tcp.stalledAt = now;
	if (++tcp.stalls >= kStallsToBlock) {
		tcp.stalls = kStallsToBlock;
		if (tcp.blockedTill <= now) {
			block(tcp, now);
		}
	}
}

const BypassMemory::Route *BypassMemory::route(
		const QString &id,
		int dcId) const {
	const auto network = current();
	if (!network) {
		return nullptr;
	}
	const auto i = network->routes.find(RouteKey(id, dcId));
	return (i != network->routes.end()) ? &i->second : nullptr;
}

RouteState BypassMemory::routeState(
		const QString &id,
		int dcId,
		int64_t now) const {
	const auto route = this->route(id, dcId);
	if (!route) {
		return RouteState::Unknown;
	}
	if (route->fails >= kFailsToRest) {
		const auto shift = std::min(route->fails - kFailsToRest, 5);
		const auto rest = std::min(kFirstRest << shift, kMaxRest);
		if (Fresh(route->failedAt, rest, now)) {
			return RouteState::Resting;
		}
	}
	if (Fresh(route->stalledAt, DistrustFor(route->stalls), now)) {
		return RouteState::Stalled;
	} else if (routeSlow(id, dcId, now)) {
		return RouteState::Slow;
	}
	const auto usedAt = std::max(route->wonAt, route->pingedAt);
	return (!route->fails
		&& Fresh(usedAt, kRouteWinLives, now)
		&& routePing(id, dcId, now) <= kSlowPing)
		? RouteState::Good
		: RouteState::Unknown;
}

bool BypassMemory::routeSlow(
		const QString &id,
		int dcId,
		int64_t now) const {
	const auto route = this->route(id, dcId);
	return route
		&& route->previousPing
		&& Fresh(route->pingedAt, kSlowLives, now)
		&& routePing(id, dcId, now) > kSlowPing;
}

int BypassMemory::routeOrder(
		const QString &id,
		int dcId,
		int64_t now) const {
	// Close pings are the same, the default order decides then.
	return routePing(id, dcId, now) / kPingStep;
}

int BypassMemory::routePing(
		const QString &id,
		int dcId,
		int64_t now) const {
	const auto route = this->route(id, dcId);
	return (!route || !Fresh(route->pingedAt, kPingLives, now))
		? 0
		: route->previousPing // One late packet doesn't make a route slow.
		? std::min(route->ping, route->previousPing)
		: route->ping;
}

int BypassMemory::routeStalls(
		const QString &id,
		int dcId,
		int64_t now) const {
	const auto route = this->route(id, dcId);
	return (route
		&& Fresh(
			route->stalledAt,
			DistrustFor(route->stalls) + kStallsLive,
			now))
		? route->stalls
		: 0;
}

void BypassMemory::routePinged(
		const QString &id,
		int dcId,
		int64_t now,
		int ping) {
	if (ping <= 0) {
		return;
	}
	auto &route = _networks[_key].routes[RouteKey(id, dcId)];
	route.previousPing = Fresh(route.pingedAt, kSlowLives, now)
		? route.ping
		: 0;
	route.ping = std::min(ping, kMaxPing);
	route.pingedAt = now;
}

void BypassMemory::routeWon(
		const QString &id,
		int dcId,
		int64_t now,
		int ping) {
	routePinged(id, dcId, now, ping);
	auto &route = _networks[_key].routes[RouteKey(id, dcId)];
	route.wonAt = now;

	// A way that connects and then freezes stays suspicious for a while.
	if (!Fresh(route.stalledAt, kStallWindow, now)) {
		route.fails = 0;
	}
}

void BypassMemory::routeFailed(const QString &id, int dcId, int64_t now) {
	auto &route = _networks[_key].routes[RouteKey(id, dcId)];
	route.fails = std::min(route.fails + 1, 16);
	route.failedAt = now;
}

void BypassMemory::routeStalled(
		const QString &id,
		int dcId,
		int64_t now,
		int64_t usedAt) {
	auto &route = _networks[_key].routes[RouteKey(id, dcId)];
	if (!SameStall(route.stalledAt, usedAt, now)) {
		routeFailed(id, dcId, now);
		route.stalls = std::min(routeStalls(id, dcId, now) + 1, 16);
		route.stalledAt = now;
	}
}

QByteArray BypassMemory::serialize() const {
	auto networks = QJsonObject();
	for (const auto &[key, network] : _networks) {
		if (network.tcp.empty() && network.routes.empty()) {
			continue;
		}
		auto tcps = QJsonObject();
		for (const auto &[dcId, tcp] : network.tcp) {
			tcps.insert(QString::number(dcId), QJsonObject{
				{ QStringLiteral("won"), Time(tcp.wonAt) },
				{ QStringLiteral("blocked"), Time(tcp.blockedTill) },
				{ QStringLiteral("level"), tcp.level },
			});
		}
		auto routes = QJsonObject();
		for (const auto &[id, route] : network.routes) {
			routes.insert(id, QJsonObject{
				{ QStringLiteral("won"), Time(route.wonAt) },
				{ QStringLiteral("failed"), Time(route.failedAt) },
				{ QStringLiteral("fails"), route.fails },
				{ QStringLiteral("stalled"), Time(route.stalledAt) },
				{ QStringLiteral("stalls"), route.stalls },
				{ QStringLiteral("pinged"), Time(route.pingedAt) },
				{ QStringLiteral("ping"), route.ping },
				{ QStringLiteral("previous"), route.previousPing },
			});
		}
		networks.insert(key, QJsonObject{
			{ QStringLiteral("used"), Time(network.usedAt) },
			{ QStringLiteral("tcp"), tcps },
			{ QStringLiteral("routes"), routes },
		});
	}
	return QJsonDocument(networks).toJson(QJsonDocument::Compact);
}

void BypassMemory::deserialize(const QByteArray &data) {
	_networks.clear();
	const auto networks = QJsonDocument::fromJson(data).object();
	for (auto i = networks.begin(); i != networks.end(); ++i) {
		const auto from = i.value().toObject();
		auto &network = _networks[i.key()];
		network.usedAt = Time(from, "used");
		const auto tcps = from.value(QStringLiteral("tcp")).toObject();
		for (auto j = tcps.begin(); j != tcps.end(); ++j) {
			const auto fields = j.value().toObject();
			auto &tcp = network.tcp[j.key().toInt()];
			tcp.wonAt = Time(fields, "won");
			tcp.blockedTill = Time(fields, "blocked");
			tcp.level = std::clamp(
				fields.value(QStringLiteral("level")).toInt(),
				0,
				4);
		}
		const auto routes = from.value(QStringLiteral("routes")).toObject();
		for (auto j = routes.begin(); j != routes.end(); ++j) {
			const auto fields = j.value().toObject();
			auto &route = network.routes[j.key()];
			route.wonAt = Time(fields, "won");
			route.failedAt = Time(fields, "failed");
			route.stalledAt = Time(fields, "stalled");
			route.pingedAt = Time(fields, "pinged");
			const auto number = [&](const char *key, int max) {
				return std::clamp(
					fields.value(QLatin1String(key)).toInt(),
					0,
					max);
			};
			route.fails = number("fails", 16);
			route.stalls = number("stalls", 16);
			route.ping = number("ping", kMaxPing);
			route.previousPing = number("previous", kMaxPing);
		}
	}
}

} // namespace MTP
