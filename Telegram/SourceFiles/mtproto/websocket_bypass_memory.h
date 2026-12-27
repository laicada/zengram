/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <cstdint>
#include <map>

namespace MTP {

enum class TcpVerdict {
	Unknown,
	Works,
	Blocked,
};

// In the order of preference.
enum class RouteState {
	Good,
	Unknown,
	Slow,
	Stalled, // Connects, but then freezes.
	Resting, // Doesn't connect.
};

// Remembers for each network which ways to connect work there. It only
// changes the order in which they are tried, no way is ever excluded.
// Not thread-safe. Times are in seconds since epoch.
class BypassMemory final {
public:
	void setNetwork(const QString &key, int64_t now);

	[[nodiscard]] TcpVerdict tcp(int dcId, int64_t now) const;
	[[nodiscard]] bool anyTcpBlocked(int64_t now) const;
	void tcpWon(int dcId, int64_t now);
	void tcpLost(int dcId, int64_t now); // Another way won, TCP was silent.

	// Connected at usedAt, but then froze.
	void tcpStalled(int dcId, int64_t now, int64_t usedAt);

	[[nodiscard]] RouteState routeState(
		const QString &id,
		int dcId,
		int64_t now) const;

	// Orders routes in the same state, lower is better.
	[[nodiscard]] int routeOrder(
		const QString &id,
		int dcId,
		int64_t now) const;
	[[nodiscard]] int routePing(
		const QString &id,
		int dcId,
		int64_t now) const;
	[[nodiscard]] bool routeSlow(
		const QString &id,
		int dcId,
		int64_t now) const;
	[[nodiscard]] int routeStalls(
		const QString &id,
		int dcId,
		int64_t now) const;

	// The ping is in milliseconds, zero if unknown.
	void routeWon(const QString &id, int dcId, int64_t now, int ping);
	void routePinged(const QString &id, int dcId, int64_t now, int ping);
	void routeFailed(const QString &id, int dcId, int64_t now);
	void routeStalled(
		const QString &id,
		int dcId,
		int64_t now,
		int64_t usedAt);

	[[nodiscard]] QByteArray serialize() const;
	void deserialize(const QByteArray &data);

private:
	struct Tcp {
		int64_t wonAt = 0;
		int64_t blockedTill = 0;
		int64_t stalledAt = 0;
		int stalls = 0;
		int losses = 0;
		int level = 0;
	};
	struct Route {
		int64_t wonAt = 0;
		int64_t failedAt = 0;
		int64_t stalledAt = 0;
		int64_t pingedAt = 0;
		int fails = 0;
		int stalls = 0;
		int ping = 0;
		int previousPing = 0;
	};
	struct Network {
		int64_t usedAt = 0;
		std::map<int, Tcp> tcp;
		std::map<QString, Route> routes;
	};

	void block(Tcp &tcp, int64_t now);
	[[nodiscard]] const Network *current() const;
	[[nodiscard]] const Route *route(const QString &id, int dcId) const;

	QString _key;
	std::map<QString, Network> _networks;

};

} // namespace MTP
