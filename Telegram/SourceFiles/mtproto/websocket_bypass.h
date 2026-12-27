/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mtproto/websocket_bypass_memory.h"

namespace MTP {

struct WebSocketRoute {
	QString id; // Stable name, used to remember how the route works.
	QString address;
	int port = 443;
	QString host;
	QString path;
	bool tls = true;
	bool worker = false;
};

// In what order and when to start connections to one data center.
struct WebSocketPlan {
	struct Entry {
		WebSocketRoute route;
		crl::time delay = 0;
	};
	std::vector<Entry> entries;
	TcpVerdict tcp = TcpVerdict::Unknown;
	crl::time tcpDelay = 0;
};

extern const char kOptionWebSocketBypass[];
extern const char kOptionWebSocketBypassDomains[];

[[nodiscard]] bool WebSocketBypassEnabled();
void SetWebSocketBypassEnabled(bool enabled);

// The user's own domains, they are tried before the built-in one.
[[nodiscard]] QString WebSocketBypassDomains();
void SetWebSocketBypassDomains(const QString &value);
[[nodiscard]] QStringList ParseWebSocketBypassDomains(const QString &value);

// All routes to a data center, in the default order.
[[nodiscard]] std::vector<WebSocketRoute> WebSocketRoutes(
	int protocolDcId);

// The best of them, ordered by what worked in the current network. Those
// already tried in vain go last, when all were tried the list is cleared.
[[nodiscard]] WebSocketPlan PrepareWebSocketPlan(
	int protocolDcId,
	std::vector<QString> &triedRouteIds);

// Reports from connections. An empty route id means regular TCP.
void WebSocketBypassWon(
	int protocolDcId,
	const QString &routeId,
	crl::time ping,
	bool tcpWasSilent,
	const std::vector<QString> &failedRouteIds);
void WebSocketBypassStalled(
	int protocolDcId,
	const QString &routeId,
	crl::time connectedFor);
void WebSocketBypassNetworkChanged();

// Remembers the answer time of a live connection. Returns true if it is slow
// and there is another route that is faster or wasn't tried yet.
[[nodiscard]] bool WebSocketBypassPinged(
	int protocolDcId,
	const QString &routeId,
	crl::time ping);

// Pings and freezes of the routes used in this network, for the check.
[[nodiscard]] QString WebSocketBypassHistory(int dcId);

// Regular connections are blocked in this network, at least partly.
[[nodiscard]] bool WebSocketBypassNeeded();
[[nodiscard]] TcpVerdict WebSocketBypassTcpVerdict(int dcId);

// Counts open connections to the direct address: networks and the server
// itself drop new ones silently when there are about ten of them.
class DirectRouteUse final {
public:
	DirectRouteUse() = default;
	explicit DirectRouteUse(const WebSocketRoute &route);
	DirectRouteUse(const DirectRouteUse &other) = delete;
	DirectRouteUse &operator=(const DirectRouteUse &other) = delete;
	~DirectRouteUse();

private:
	bool _counted = false;

};

} // namespace MTP
