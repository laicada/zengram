/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_websocket_socket.h"

#include "base/invoke_queued.h"
#include "base/random.h"
#include "mtproto/details/mtproto_domain_resolver.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QPointer>
#include <QtCore/QtEndian>

namespace MTP::details {
namespace {

constexpr auto kOpcodeContinuation = uchar(0x0);
constexpr auto kOpcodeText = uchar(0x1);
constexpr auto kOpcodeBinary = uchar(0x2);
constexpr auto kOpcodeClose = uchar(0x8);
constexpr auto kOpcodePing = uchar(0x9);
constexpr auto kOpcodePong = uchar(0xA);

constexpr auto kMaxFramePayload = quint64(16 * 1024 * 1024);
constexpr auto kMaxUpgradeResponse = 16 * 1024;
constexpr auto kMaxControlPayload = quint64(125);

// Some networks drop a part of new connections without an answer, the next
// try passes. The system itself would try again only after 1, 3, 7 seconds.
constexpr auto kDialTimeout = crl::time(2500);
constexpr auto kHandshakeTimeout = crl::time(6000);
constexpr auto kMaxDials = 3;

constexpr auto kAcceptGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

} // namespace

WebSocketSocket::WebSocketSocket(
	not_null<QThread*> thread,
	const WebSocketRoute &route)
: AbstractSocket(thread)
, _route(route)
, _timer(thread, [=] { timeout(); }) {
}

void WebSocketSocket::connectToHost(const QString &address, int port) {
	Expects(_state == State::NotConnected);

	_address = address;
	_port = port;
	_directUse = std::make_unique<DirectRouteUse>(_route);
	dial();
}

void WebSocketSocket::dial() {
	++_dials;
	_raw.clear();
	_state = State::Connecting;

	const auto generation = ++_generation;
	_socket = std::make_unique<QSslSocket>();
	const auto raw = _socket.get();
	const auto wrap = [&](auto handler) {
		return [=](auto &&...args) {
			InvokeQueued(this, [=] {
				if (_generation == generation) {
					handler(args...);
				}
			});
		};
	};
	using Error = QAbstractSocket::SocketError;
	connect(
		raw,
		&QSslSocket::connected,
		wrap([=] { tcpConnected(); }));
	connect(
		raw,
		&QSslSocket::encrypted,
		wrap([=] { ready(); }));
	connect(
		raw,
		&QSslSocket::disconnected,
		wrap([=] { socketDisconnected(); }));
	connect(
		raw,
		&QSslSocket::readyRead,
		wrap([=] { socketReadyRead(); }));
	connect(
		raw,
		&QAbstractSocket::errorOccurred,
		wrap([=](Error e) { handleError(e); }));

	_timer.callOnce(kDialTimeout);
	if (_route.tls) {
		raw->connectToHostEncrypted(_address, quint16(_port), _route.host);
	} else {
		raw->connectToHost(_address, quint16(_port));
	}
}

void WebSocketSocket::redialOrFail(const QString &reason) {
	if (_dials < kMaxDials) {
		_failReason = reason;
		dial();
	} else {
		fail(reason);
	}
}

void WebSocketSocket::tcpConnected() {
	if (_state != State::Connecting) {
		return;
	}
	_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
	_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
	_timer.callOnce(kHandshakeTimeout);
	if (!_route.tls) {
		ready();
	}
}

void WebSocketSocket::timeout() {
	if (_state == State::Connecting
		&& _socket->state() != QAbstractSocket::ConnectedState) {
		redialOrFail(u"silent"_q);
	} else if (_state == State::Connecting) {
		fail(u"tls-silent"_q);
	} else if (_state == State::Upgrading) {
		fail(u"http-silent"_q);
	}
}

void WebSocketSocket::socketDisconnected() {
	// Take what has arrived right before the connection was closed.
	const auto guard = QPointer<QObject>(this);
	socketReadyRead();
	if (guard) {
		fail(u"closed"_q);
	}
}

bool WebSocketSocket::isGoodStartNonce(bytes::const_span nonce) {
	Expects(nonce.size() >= 2 * sizeof(uint32));

	const auto bytes = nonce.data();
	const auto zero = gsl::to_integer<uchar>(nonce.front());
	const auto first = qFromUnaligned<uint32>(bytes);
	const auto second = qFromUnaligned<uint32>(bytes + sizeof(uint32));
	return (zero != 0xEFU)
		&& (first != 0x44414548U)
		&& (first != 0x54534F50U)
		&& (first != 0x20544547U)
		&& (first != 0xEEEEEEEEU)
		&& (first != 0xDDDDDDDDU)
		&& (first != 0x02010316U)
		&& (second != 0x00000000U);
}

void WebSocketSocket::timedOut() {
}

bool WebSocketSocket::isConnected() {
	return (_state == State::Connected);
}

bool WebSocketSocket::hasBytesAvailable() {
	return (_incomingOffset < _incoming.size());
}

int64 WebSocketSocket::read(bytes::span buffer) {
	const auto available = _incoming.size() - _incomingOffset;
	const auto count = int(std::min<int64>(available, buffer.size()));
	if (count <= 0) {
		return 0;
	}
	bytes::copy(
		buffer,
		bytes::make_span(_incoming).subspan(_incomingOffset, count));
	_incomingOffset += count;
	if (_incomingOffset == _incoming.size()) {
		_incoming.clear();
		_incomingOffset = 0;
	}
	return count;
}

void WebSocketSocket::write(
		bytes::const_span prefix,
		bytes::const_span buffer) {
	Expects(!buffer.empty());

	if (_state != State::Connected) {
		return;
	}
	writeFrame(kOpcodeBinary, prefix, buffer);
}

int32 WebSocketSocket::debugState() {
	return int32(_state);
}

QString WebSocketSocket::debugPostfix() const {
	return u"_ws"_q;
}

void WebSocketSocket::ready() {
	if (_state != State::Connecting) {
		return;
	}
	_state = State::Upgrading;
	sendUpgradeRequest();
}

void WebSocketSocket::sendUpgradeRequest() {
	auto key = bytes::vector(16);
	base::RandomFill(bytes::make_span(key));
	_key = QByteArray(
		reinterpret_cast<const char*>(key.data()),
		int(key.size())).toBase64();
	const auto telegram = _route.host.endsWith(u".web.telegram.org"_q);
	const auto request = u"GET "_q + _route.path + u" HTTP/1.1\r\n"_q
		+ u"Host: "_q + _route.host + u"\r\n"_q
		+ u"Upgrade: websocket\r\n"_q
		+ u"Connection: Upgrade\r\n"_q
		+ u"Sec-WebSocket-Key: "_q + QString::fromLatin1(_key) + u"\r\n"_q
		+ u"Sec-WebSocket-Version: 13\r\n"_q
		+ (_route.worker
			? QString()
			: u"Sec-WebSocket-Protocol: binary\r\n"_q)
		+ (telegram
			? u"Origin: https://web.telegram.org\r\n"_q
			: QString())
		// Cloudflare doesn't like requests without it.
		+ u"User-Agent: "_q + QString::fromLatin1(DnsUserAgent()) + u"\r\n"_q
		+ u"\r\n"_q;
	_socket->write(request.toLatin1());
}

bool WebSocketSocket::readUpgradeResponse() {
	const auto end = _raw.indexOf("\r\n\r\n");
	if (end < 0) {
		if (_raw.size() < kMaxUpgradeResponse) {
			return true;
		}
		fail(u"http-bad"_q);
		return false;
	}
	const auto lines = _raw.left(end).split('\n');
	const auto status = lines.front().split(' ').value(1).toInt();
	if (status >= 500) {
		// Usual for Cloudflare, one of the next tries passes.
		redialOrFail(u"http%1"_q.arg(status));
		return false;
	} else if (status != 101) {
		fail(u"http%1"_q.arg(status));
		return false;
	}
	const auto expected = QCryptographicHash::hash(
		_key + kAcceptGuid,
		QCryptographicHash::Sha1).toBase64();
	auto accepted = false;
	for (const auto &line : lines) {
		const auto colon = line.indexOf(':');
		if (colon > 0
			&& line.left(colon).trimmed().toLower() == "sec-websocket-accept") {
			accepted = (line.mid(colon + 1).trimmed() == expected);
			break;
		}
	}
	if (!accepted) {
		fail(u"http-bad"_q);
		return false;
	}
	_raw.remove(0, end + 4);
	_state = State::Connected;
	_failReason = QString();
	_timer.cancel();
	_connected.fire({});
	return true;
}

void WebSocketSocket::socketReadyRead() {
	if (_state != State::Upgrading && _state != State::Connected) {
		return;
	}
	_raw.append(_socket->readAll());
	if (_state == State::Upgrading) {
		if (!readUpgradeResponse() || _state != State::Connected) {
			return;
		}
	}
	const auto good = readFrames();
	const auto guard = QPointer<QObject>(this);
	if (hasBytesAvailable()) {
		_readyRead.fire({});
	}
	if (guard && !good) {
		fail(u"closed"_q);
	}
}

// Payload is given away as it arrives: on a slow connection a big frame
// takes a long time and the session must see that the data is coming.
bool WebSocketSocket::readFrames() {
	auto offset = 0;
	auto good = true;
	while (good) {
		if (_framePart == FramePart::Header) {
			if (!readFrameHeader(offset)) {
				break;
			}
			_framePart = FramePart::Payload;
			const auto control = (_frameOpcode & 0x08) != 0;
			if (_frameLeft > (control ? kMaxControlPayload : kMaxFramePayload)) {
				good = false;
				break;
			}
		}
		const auto count = int(std::min(
			_frameLeft,
			quint64(_raw.size() - offset)));
		if (count > 0) {
			auto part = _raw.mid(offset, count);
			if (_frameMasked) {
				for (auto &byte : part) {
					byte = char(uchar(byte) ^ _frameMask[_frameMaskIndex]);
					_frameMaskIndex = (_frameMaskIndex + 1) % 4;
				}
			}
			((_frameOpcode & 0x08) ? _controlPayload : _incoming).append(part);
			offset += count;
			_frameLeft -= count;
		}
		if (_frameLeft > 0) {
			break;
		}
		_framePart = FramePart::Header;
		good = finishFrame();
	}
	_raw.remove(0, offset);
	return good;
}

bool WebSocketSocket::readFrameHeader(int &offset) {
	const auto data = reinterpret_cast<const uchar*>(_raw.constData())
		+ offset;
	const auto size = _raw.size() - offset;
	if (size < 2) {
		return false;
	}
	const auto shortLength = (data[1] & 0x7F);
	const auto masked = ((data[1] & 0x80) != 0);
	const auto lengthBytes = (shortLength == 126)
		? 2
		: (shortLength == 127)
		? 8
		: 0;
	const auto header = 2 + lengthBytes + (masked ? 4 : 0);
	if (size < header) {
		return false;
	}
	_frameOpcode = uchar(data[0] & 0x0F);
	_frameLeft = (shortLength == 126)
		? quint64(qFromBigEndian<quint16>(data + 2))
		: (shortLength == 127)
		? qFromBigEndian<quint64>(data + 2)
		: quint64(shortLength);
	_frameMasked = masked;
	_frameMaskIndex = 0;
	if (masked) {
		std::copy_n(data + 2 + lengthBytes, 4, _frameMask.begin());
	}
	offset += header;
	return true;
}

bool WebSocketSocket::finishFrame() {
	const auto control = base::take(_controlPayload);
	switch (_frameOpcode) {
	case kOpcodeContinuation:
	case kOpcodeBinary:
	case kOpcodeText:
	case kOpcodePong:
		return true;
	case kOpcodePing:
		writeFrame(kOpcodePong, {}, bytes::make_span(control));
		return true;
	}
	return false;
}

void WebSocketSocket::writeFrame(
		uchar opcode,
		bytes::const_span a,
		bytes::const_span b) {
	const auto length = quint64(a.size() + b.size());
	auto frame = QByteArray();
	frame.reserve(int(length) + 14);
	frame.append(char(0x80 | opcode));
	if (length < 126) {
		frame.append(char(0x80 | length));
	} else if (length <= 0xFFFF) {
		frame.append(char(0x80 | 126));
		frame.append(char((length >> 8) & 0xFF));
		frame.append(char(length & 0xFF));
	} else {
		frame.append(char(0x80 | 127));
		for (auto i = 7; i >= 0; --i) {
			frame.append(char((length >> (i * 8)) & 0xFF));
		}
	}
	auto mask = std::array<char, 4>();
	base::RandomFill(mask.data(), mask.size());
	frame.append(mask.data(), int(mask.size()));
	auto index = 0;
	for (const auto part : { a, b }) {
		for (const auto byte : part) {
			frame.append(char(gsl::to_integer<uchar>(byte)) ^ mask[index++ % 4]);
		}
	}
	_socket->write(frame);
}

void WebSocketSocket::handleError(int errorCode) {
	if (_state == State::Closed) {
		return;
	} else if (_state == State::Connected
		&& errorCode == QAbstractSocket::RemoteHostClosedError) {
		const auto guard = QPointer<QObject>(this);
		socketReadyRead();
		if (!guard || _state == State::Closed) {
			return;
		}
	}
	logError(errorCode, _socket->errorString());
	_timer.cancel();
	_state = State::Closed;
	_error.fire({});
}

void WebSocketSocket::fail(const QString &reason) {
	if (_state == State::Closed) {
		return;
	}
	_failReason = reason;
	_timer.cancel();
	_state = State::Closed;
	_socket->abort();
	_disconnected.fire({});
}

} // namespace MTP::details
