/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace MTP {

struct WebSocketRoute {
	QString address;
	int port = 443;
	QString host;
	QString path;
};

extern const char kOptionWebSocketBypass[];
extern const char kOptionWebSocketBypassDomains[];

[[nodiscard]] bool WebSocketBypassEnabled();
void SetWebSocketBypassEnabled(bool enabled);

[[nodiscard]] QString WebSocketBypassDomains();
void SetWebSocketBypassDomains(const QString &value);
[[nodiscard]] QStringList ParseWebSocketBypassDomains(const QString &value);

[[nodiscard]] bool WebSocketBypassPreferred();
void SetWebSocketBypassPreferred(bool preferred);

[[nodiscard]] std::vector<WebSocketRoute> WebSocketRoutes(
	int protocolDcId);

} // namespace MTP
