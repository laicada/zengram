/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/websocket_bypass.h"

#include "base/call_delayed.h"
#include "base/options.h"
#include "settings.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QSaveFile>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkInterface>

#include <atomic>

namespace MTP {
namespace {

constexpr auto kTestModeDcIdShift = 10000;
constexpr auto kMaxDomains = 4;
constexpr auto kMaxRoutes = 6;
constexpr auto kTriedRank = 100;
constexpr auto kDirectCrowded = 5;
constexpr auto kNetworkKeyLives = crl::time(5000);
constexpr auto kSaveDelay = crl::time(2000);

// TCP starts first where it isn't known to be blocked.
constexpr auto kHeadStartUnknown = crl::time(700);
constexpr auto kHeadStartWorks = crl::time(2000);
constexpr auto kHeadStartBestMin = crl::time(400);
constexpr auto kHeadStartBestMax = crl::time(1200);
constexpr auto kHeadStartBestPings = 6; // Round trips to connect, and spare.
constexpr auto kNextRouteDelay = crl::time(300);
constexpr auto kTcpLastResortDelay = crl::time(3000);

const auto kDirectAddress = u"149.154.167.220"_q;
const auto kDirectDomain = u"web.telegram.org"_q;
const auto kPath = u"/apiws"_q;
const auto kDirectId = u"direct"_q;
const auto kDirectMediaId = u"direct-media"_q;

// Proxied through Cloudflare, see docs/bypass.md.
const auto kBuiltInDomains = std::array{
	u"zentrix.lol"_q,
	u"old-resonance-4f6a.laicadax.workers.dev"_q,
};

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
		" with kws1..kws5 records pointing to Telegram data centers,"
		" or addresses of your Cloudflare Workers.",
});

QMutex Mutex;
std::atomic<int> DirectConnections = 0;

struct Memory {
	QMutex mutex;
	BypassMemory data;
	QString networkKey;
	crl::time networkKeyAt = 0;
	bool loaded = false;
	bool saveScheduled = false;
};

[[nodiscard]] Memory &MemoryInstance() {
	static auto result = Memory();
	return result;
}

[[nodiscard]] QString MemoryPath() {
	return cWorkingDir() + u"tdata/zengram_bypass.json"_q;
}

[[nodiscard]] int64 Now() {
	return QDateTime::currentSecsSinceEpoch();
}

// Tells networks (home, mobile, with VPN) apart by adapters and subnets.
// Only a hash is stored.
[[nodiscard]] QString ComputeNetworkKey() {
	auto parts = QStringList();
	for (const auto &adapter : QNetworkInterface::allInterfaces()) {
		const auto flags = adapter.flags();
		if (!(flags & QNetworkInterface::IsUp)
			|| !(flags & QNetworkInterface::IsRunning)
			|| (flags & QNetworkInterface::IsLoopBack)) {
			continue;
		}
		for (const auto &entry : adapter.addressEntries()) {
			const auto ip = entry.ip();
			if (ip.protocol() != QAbstractSocket::IPv4Protocol
				|| ip.isLinkLocal()) {
				continue;
			}
			const auto length = std::clamp(entry.prefixLength(), 0, 32);
			const auto mask = length ? (~quint32(0) << (32 - length)) : 0;
			parts.push_back(adapter.name()
				+ '|'
				+ QHostAddress(ip.toIPv4Address() & mask).toString()
				+ '/'
				+ QString::number(length));
		}
	}
	parts.sort();
	return QString::fromLatin1(QCryptographicHash::hash(
		parts.join('\n').toUtf8(),
		QCryptographicHash::Sha256).toHex().left(16));
}

// Memory::mutex should be locked.
[[nodiscard]] BypassMemory &PrepareMemory(Memory &memory) {
	if (!memory.loaded) {
		memory.loaded = true;
		auto file = QFile(MemoryPath());
		if (file.open(QIODevice::ReadOnly)) {
			memory.data.deserialize(file.readAll());
		}
	}
	const auto now = crl::now();
	if (memory.networkKey.isEmpty()
		|| now - memory.networkKeyAt > kNetworkKeyLives) {
		memory.networkKey = ComputeNetworkKey();
		memory.networkKeyAt = now;
		memory.data.setNetwork(memory.networkKey, Now());
	}
	return memory.data;
}

void SaveMemory() {
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	memory.saveScheduled = false;
	const auto bytes = memory.data.serialize();
	lock.unlock();

	auto file = QSaveFile(MemoryPath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(bytes);
		file.commit();
	}
}

// Memory::mutex should be locked.
void ScheduleSave(Memory &memory) {
	if (!memory.saveScheduled) {
		memory.saveScheduled = true;
		crl::on_main([] {
			base::call_delayed(kSaveDelay, SaveMemory);
		});
	}
}

[[nodiscard]] bool IsWorker(const QString &domain) {
	return domain.endsWith(u".workers.dev"_q);
}

[[nodiscard]] QString DataCenterAddress(int dcId) {
	switch (dcId) {
	case 1: return u"149.154.175.50"_q;
	case 2: return u"149.154.167.51"_q;
	case 3: return u"149.154.175.100"_q;
	case 4: return u"149.154.167.91"_q;
	case 5: return u"149.154.171.5"_q;
	case 203: return u"91.105.192.100"_q;
	}
	return QString();
}

// Other addresses of Telegram Web. They are closed in many networks where
// the direct one works, but not in all of them.
[[nodiscard]] QString RelayAddress(int dcId) {
	switch (dcId) {
	case 1:
	case 3: return u"149.154.174.100"_q;
	case 2:
	case 4: return u"149.154.167.99"_q;
	case 5: return u"149.154.170.100"_q;
	}
	return QString();
}

[[nodiscard]] bool IsDirect(const QString &routeId) {
	return (routeId == kDirectId) || (routeId == kDirectMediaId);
}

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

std::vector<WebSocketRoute> WebSocketRoutes(int protocolDcId) {
	const auto media = (protocolDcId < 0);
	const auto dcId = std::abs(protocolDcId);
	if (dcId > kTestModeDcIdShift || DataCenterAddress(dcId).isEmpty()) {
		return {};
	}
	const auto webDcId = (dcId == 203) ? 2 : dcId;
	const auto webPrefix = u"kws"_q + QString::number(webDcId);
	const auto webHost = webPrefix + '.' + kDirectDomain;
	const auto webMediaHost = webPrefix + u"-1."_q + kDirectDomain;
	const auto hasDirect = (webDcId == 2) || (webDcId == 4);

	auto result = std::vector<WebSocketRoute>();
	if (hasDirect) {
		result.push_back({
			.id = media ? kDirectMediaId : kDirectId,
			.address = kDirectAddress,
			.host = media ? webMediaHost : webHost,
			.path = kPath,
		});
	}
	auto domains = ParseWebSocketBypassDomains(WebSocketBypassDomains());
	for (const auto &domain : kBuiltInDomains) {
		if (!domains.contains(domain)) {
			domains.push_back(domain);
		}
	}
	for (const auto &domain : domains) {
		if (IsWorker(domain)) {
			result.push_back({
				.id = u"worker:"_q + domain,
				.address = domain,
				.host = domain,
				.path = kPath + u"?dc=%1&media=%2&dst=%3"_q.arg(
					QString::number(dcId),
					QString::number(media ? 1 : 0),
					DataCenterAddress(dcId)),
				.worker = true,
			});
		} else {
			const auto host = u"kws%1.%2"_q.arg(dcId).arg(domain);
			result.push_back({
				.id = u"cf:"_q + domain,
				.address = host,
				.host = host,
				.path = kPath,
			});
		}
	}
	if (hasDirect && media) {
		result.push_back({
			.id = kDirectId,
			.address = kDirectAddress,
			.host = webHost,
			.path = kPath,
		});
	}
	// Some networks cut TLS by the name of the server. MTProto is encrypted
	// by itself, so the last tries go without TLS.
	for (const auto &domain : domains) {
		if (!IsWorker(domain)) {
			const auto host = u"kws%1.%2"_q.arg(dcId).arg(domain);
			result.push_back({
				.id = u"plain:"_q + domain,
				.address = host,
				.port = 80,
				.host = host,
				.path = kPath,
				.tls = false,
			});
		}
	}
	result.push_back({
		.id = u"relay"_q,
		.address = RelayAddress(webDcId),
		.host = webHost,
		.path = kPath,
	});
	return result;
}

WebSocketPlan PrepareWebSocketPlan(
		int protocolDcId,
		std::vector<QString> &triedRouteIds) {
	auto result = WebSocketPlan();
	if (!WebSocketBypassEnabled()) {
		return result;
	}
	auto routes = WebSocketRoutes(protocolDcId);
	if (routes.empty()) {
		return result;
	}
	const auto tried = [&](const WebSocketRoute &route) {
		return ranges::contains(triedRouteIds, route.id);
	};
	if (ranges::all_of(routes, tried)) {
		triedRouteIds.clear();
	}
	const auto dcId = std::abs(protocolDcId);
	const auto now = Now();
	const auto crowded = (DirectConnections.load() >= kDirectCrowded);

	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	const auto &data = PrepareMemory(memory);
	result.tcp = data.tcp(dcId, now);
	struct Ranked {
		int rank = 0;
		int order = 0;
		crl::time headStart = kNextRouteDelay;
		WebSocketRoute route;
	};
	auto ranked = std::vector<Ranked>();
	ranked.reserve(routes.size());
	for (auto &route : routes) {
		const auto state = data.routeState(route.id, dcId, now);
		auto entry = Ranked{
			.rank = 2 * int(state),
			.order = (state == RouteState::Stalled)
				? data.routeStalls(route.id, dcId, now)
				: data.routeOrder(route.id, dcId, now),
		};
		if (state == RouteState::Good) {
			entry.headStart = std::clamp(
				crl::time(kHeadStartBestPings
					* data.routePing(route.id, dcId, now)),
				kHeadStartBestMin,
				kHeadStartBestMax);
		} else if (state == RouteState::Unknown) {
			entry.order = 0;
		}
		if (crowded && IsDirect(route.id)) {
			// After untested routes, before the ones that are bad.
			entry.rank = std::max(entry.rank, 2 * int(RouteState::Unknown) + 1);
		}
		if (tried(route)) {
			entry.rank += kTriedRank;
		}
		entry.route = std::move(route);
		ranked.push_back(std::move(entry));
	}
	lock.unlock();

	ranges::stable_sort(ranked, ranges::less(), [](const Ranked &entry) {
		return std::pair(entry.rank, entry.order);
	});
	if (ranked.size() > kMaxRoutes) {
		ranked.resize(kMaxRoutes);
	}
	const auto blocked = (result.tcp == TcpVerdict::Blocked);
	auto delay = blocked
		? crl::time(0)
		: (result.tcp == TcpVerdict::Works)
		? kHeadStartWorks
		: kHeadStartUnknown;
	for (auto &entry : ranked) {
		result.entries.push_back({ std::move(entry.route), delay });
		delay += (result.entries.size() == 1)
			? entry.headStart
			: kNextRouteDelay;
	}
	result.tcpDelay = blocked ? kTcpLastResortDelay : crl::time(0);
	return result;
}

void WebSocketBypassWon(
		int protocolDcId,
		const QString &routeId,
		crl::time ping,
		bool tcpWasSilent,
		const std::vector<QString> &failedRouteIds) {
	const auto dcId = std::abs(protocolDcId);
	const auto now = Now();
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	auto &data = PrepareMemory(memory);
	if (routeId.isEmpty()) {
		data.tcpWon(dcId, now);
	} else {
		data.routeWon(routeId, dcId, now, int(ping));
		if (tcpWasSilent) {
			data.tcpLost(dcId, now);
		}
	}
	for (const auto &failed : failedRouteIds) {
		if (failed != routeId) {
			data.routeFailed(failed, dcId, now);
		}
	}
	ScheduleSave(memory);
}

void WebSocketBypassStalled(
		int protocolDcId,
		const QString &routeId,
		crl::time connectedFor) {
	const auto dcId = std::abs(protocolDcId);
	const auto now = Now();
	const auto usedAt = now - (connectedFor / 1000);
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	auto &data = PrepareMemory(memory);
	if (routeId.isEmpty()) {
		data.tcpStalled(dcId, now, usedAt);
	} else {
		data.routeStalled(routeId, dcId, now, usedAt);
	}
	ScheduleSave(memory);
}

bool WebSocketBypassPinged(
		int protocolDcId,
		const QString &routeId,
		crl::time ping) {
	const auto routes = WebSocketRoutes(protocolDcId);
	const auto dcId = std::abs(protocolDcId);
	const auto now = Now();
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	auto &data = PrepareMemory(memory);
	data.routePinged(routeId, dcId, now, int(ping));
	ScheduleSave(memory);
	if (!data.routeSlow(routeId, dcId, now)) {
		return false;
	}
	const auto own = data.routePing(routeId, dcId, now);
	return ranges::any_of(routes, [&](const WebSocketRoute &route) {
		const auto state = data.routeState(route.id, dcId, now);
		return (route.id != routeId)
			&& ((state == RouteState::Unknown)
				|| (state == RouteState::Good
					&& data.routePing(route.id, dcId, now) * 2 < own));
	});
}

QString WebSocketBypassHistory(int dcId) {
	const auto routes = WebSocketRoutes(dcId);
	const auto now = Now();
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	const auto &data = PrepareMemory(memory);
	auto result = QStringList();
	for (const auto &route : routes) {
		const auto ping = data.routePing(route.id, dcId, now);
		const auto stalls = data.routeStalls(route.id, dcId, now);
		if (ping || stalls) {
			// The user's own domains should not be named.
			result.push_back(route.id.section(':', 0, 0)
				+ '='
				+ QString::number(ping)
				+ (stalls ? u"/froze%1"_q.arg(stalls) : QString()));
		}
	}
	return result.join(' ');
}

void WebSocketBypassNetworkChanged() {
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	memory.networkKey = QString();
}

bool WebSocketBypassNeeded() {
	if (!WebSocketBypassEnabled()) {
		return false;
	}
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	return PrepareMemory(memory).anyTcpBlocked(Now());
}

TcpVerdict WebSocketBypassTcpVerdict(int dcId) {
	auto &memory = MemoryInstance();
	QMutexLocker lock(&memory.mutex);
	return PrepareMemory(memory).tcp(dcId, Now());
}

DirectRouteUse::DirectRouteUse(const WebSocketRoute &route)
: _counted(IsDirect(route.id)) {
	if (_counted) {
		++DirectConnections;
	}
}

DirectRouteUse::~DirectRouteUse() {
	if (_counted) {
		--DirectConnections;
	}
}

} // namespace MTP
