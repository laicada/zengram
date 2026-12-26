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
	void tcpStalled(int dcId, int64_t now); // Connected, but then froze.

	// Lower is better.
	[[nodiscard]] int routeRank(
		const QString &id,
		int dcId,
		int64_t now) const;
	void routeWon(const QString &id, int dcId, int64_t now);
	void routeFailed(const QString &id, int dcId, int64_t now);
	void routeStalled(const QString &id, int dcId, int64_t now);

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
		int fails = 0;
	};
	struct Network {
		int64_t usedAt = 0;
		std::map<int, Tcp> tcp;
		std::map<QString, Route> routes;
	};

	void block(Tcp &tcp, int64_t now);
	[[nodiscard]] const Network *current() const;

	QString _key;
	std::map<QString, Network> _networks;

};

} // namespace MTP
