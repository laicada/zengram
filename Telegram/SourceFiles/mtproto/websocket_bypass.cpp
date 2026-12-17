/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/websocket_bypass.h"

#include "base/options.h"

#include <QtCore/QMutex>
#include <QtCore/QUrl>

#include <atomic>

namespace MTP {
namespace {

constexpr auto kTestModeDcIdShift = 10000;
constexpr auto kMaxDomains = 4;

const auto kDirectAddress = u"149.154.167.220"_q;
const auto kDirectDomain = u"web.telegram.org"_q;
const auto kPath = u"/apiws"_q;

base::options::toggle OptionWebSocketBypass({
	.id = kOptionWebSocketBypass,
	.name = "Bypass blocking through WebSocket",
	.description = "Connect through the WebSocket endpoints of Telegram Web"
		" when regular connections do not work.",
	.defaultValue = true,
});

base::options::option<QString> OptionWebSocketBypassDomains({
	.id = kOptionWebSocketBypassDomains,
	.name = "WebSocket bypass Cloudflare domains",
	.description = "Your own domains proxied through Cloudflare"
		" with kws1..kws5 records pointing to Telegram data centers.",
});

QMutex Mutex;
std::atomic<bool> Preferred = false;

} // namespace

const char kOptionWebSocketBypass[] = "zengram-websocket-bypass";
const char kOptionWebSocketBypassDomains[]
	= "zengram-websocket-bypass-domains";

bool WebSocketBypassEnabled() {
	QMutexLocker lock(&Mutex);
	return OptionWebSocketBypass.value();
}

void SetWebSocketBypassEnabled(bool enabled) {
	QMutexLocker lock(&Mutex);
	OptionWebSocketBypass.set(enabled);
}

QString WebSocketBypassDomains() {
	QMutexLocker lock(&Mutex);
	return OptionWebSocketBypassDomains.value();
}

void SetWebSocketBypassDomains(const QString &value) {
	const auto normalized = ParseWebSocketBypassDomains(value).join(u", "_q);
	QMutexLocker lock(&Mutex);
	OptionWebSocketBypassDomains.set(normalized);
}

QStringList ParseWebSocketBypassDomains(const QString &value) {
	auto result = QStringList();
	const auto parts = QString(value).replace(';', ' ').replace(',', ' ').split(
		' ',
		Qt::SkipEmptyParts);
	for (const auto &part : parts) {
		auto host = part.contains(u"://"_q)
			? QUrl(part).host()
			: part.section('/', 0, 0);
		host = host.trimmed().toLower();
		while (host.endsWith('.')) {
			host.chop(1);
		}
		if (host.startsWith(u"kws"_q)) {
			const auto dot = host.indexOf('.');
			if (dot > 0) {
				host = host.mid(dot + 1);
			}
		}
		if (host.contains('.')
			&& !result.contains(host)
			&& result.size() < kMaxDomains) {
			result.push_back(host);
		}
	}
	return result;
}

bool WebSocketBypassPreferred() {
	return Preferred.load();
}

void SetWebSocketBypassPreferred(bool preferred) {
	Preferred = preferred;
}

std::vector<WebSocketRoute> WebSocketRoutes(int protocolDcId) {
	const auto media = (protocolDcId < 0);
	const auto dcId = std::abs(protocolDcId);
	if (dcId > kTestModeDcIdShift || !WebSocketBypassEnabled()) {
		return {};
	}
	const auto webDcId = (dcId == 203) ? 2 : dcId;
	if (webDcId < 1 || webDcId > 5) {
		return {};
	}
	auto result = std::vector<WebSocketRoute>();
	if (webDcId == 2 || webDcId == 4) {
		const auto add = [&](const QString &prefix) {
			result.push_back({
				.address = kDirectAddress,
				.host = prefix + '.' + kDirectDomain,
				.path = kPath,
			});
		};
		const auto webPrefix = u"kws"_q + QString::number(webDcId);
		if (media) {
			add(webPrefix + u"-1"_q);
		}
		add(webPrefix);
	}
	const auto prefix = u"kws"_q + QString::number(dcId);
	for (const auto &domain : ParseWebSocketBypassDomains(
			WebSocketBypassDomains())) {
		const auto host = prefix + '.' + domain;
		result.push_back({ .address = host, .host = host, .path = kPath });
	}
	return result;
}

} // namespace MTP
