/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_websocket_socket.h"

#include "base/invoke_queued.h"
#include "base/random.h"

#include <QtCore/QCryptographicHash>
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
constexpr auto kAcceptGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

} // namespace

WebSocketSocket::WebSocketSocket(
	not_null<QThread*> thread,
	const WebSocketRoute &route)
: AbstractSocket(thread)
, _route(route) {
	_socket.moveToThread(thread);
	const auto wrap = [&](auto handler) {
		return [=](auto &&...args) {
			InvokeQueued(this, [=] { handler(args...); });
		};
	};
	using Error = QAbstractSocket::SocketError;
	connect(
		&_socket,
		&QSslSocket::encrypted,
		wrap([=] { encrypted(); }));
	connect(
		&_socket,
		&QSslSocket::disconnected,
		wrap([=] { fail(); }));
	connect(
		&_socket,
		&QSslSocket::readyRead,
		wrap([=] { socketReadyRead(); }));
	connect(
		&_socket,
		&QAbstractSocket::errorOccurred,
		wrap([=](Error e) { handleError(e); }));
}

void WebSocketSocket::connectToHost(const QString &address, int port) {
	Expects(_state == State::NotConnected);

	_state = State::Connecting;
	_socket.connectToHostEncrypted(address, quint16(port), _route.host);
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

void WebSocketSocket::encrypted() {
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
	const auto request = u"GET "_q + _route.path + u" HTTP/1.1\r\n"_q
		+ u"Host: "_q + _route.host + u"\r\n"_q
		+ u"Upgrade: websocket\r\n"_q
		+ u"Connection: Upgrade\r\n"_q
		+ u"Sec-WebSocket-Key: "_q + QString::fromLatin1(_key) + u"\r\n"_q
		+ u"Sec-WebSocket-Version: 13\r\n"_q
		+ u"Sec-WebSocket-Protocol: binary\r\n"_q
		+ u"\r\n"_q;
	_socket.write(request.toLatin1());
}

bool WebSocketSocket::readUpgradeResponse() {
	const auto end = _raw.indexOf("\r\n\r\n");
	if (end < 0) {
		return (_raw.size() < kMaxUpgradeResponse);
	}
	const auto lines = _raw.left(end).split('\n');
	if (lines.isEmpty() || !lines.front().contains(" 101")) {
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
		return false;
	}
	_raw.remove(0, end + 4);
	_state = State::Connected;
	_connected.fire({});
	return true;
}

void WebSocketSocket::socketReadyRead() {
	if (_state != State::Upgrading && _state != State::Connected) {
		return;
	}
	_raw.append(_socket.readAll());
	if (_state == State::Upgrading) {
		if (!readUpgradeResponse()) {
			fail();
			return;
		} else if (_state != State::Connected) {
			return;
		}
	}
	if (!readFrames()) {
		fail();
	} else if (hasBytesAvailable()) {
		_readyRead.fire({});
	}
}

bool WebSocketSocket::readFrames() {
	const auto data = reinterpret_cast<const uchar*>(_raw.constData());
	const auto size = quint64(_raw.size());
	auto offset = quint64(0);
	while (size - offset >= 2) {
		const auto opcode = uchar(data[offset] & 0x0F);
		const auto masked = ((data[offset + 1] & 0x80) != 0);
		auto length = quint64(data[offset + 1] & 0x7F);
		auto header = quint64(2);
		if (length == 126) {
			if (size - offset < 4) {
				break;
			}
			length = qFromBigEndian<quint16>(data + offset + 2);
			header = 4;
		} else if (length == 127) {
			if (size - offset < 10) {
				break;
			}
			length = qFromBigEndian<quint64>(data + offset + 2);
			header = 10;
		}
		if (length > kMaxFramePayload) {
			return false;
		} else if (masked) {
			header += 4;
		}
		if (size - offset < header + length) {
			break;
		}
		auto payload = _raw.mid(int(offset + header), int(length));
		if (masked) {
			const auto mask = data + offset + header - 4;
			for (auto i = 0; i != int(length); ++i) {
				payload[i] = char(payload[i] ^ char(mask[i % 4]));
			}
		}
		offset += header + length;

		switch (opcode) {
		case kOpcodeContinuation:
		case kOpcodeBinary:
		case kOpcodeText:
			_incoming.append(payload);
			break;
		case kOpcodePing:
			writeFrame(
				kOpcodePong,
				{},
				bytes::make_span(payload));
			break;
		case kOpcodePong:
			break;
		default:
			return false;
		}
	}
	_raw.remove(0, int(offset));
	return true;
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
	_socket.write(frame);
}

void WebSocketSocket::handleError(int errorCode) {
	if (_state == State::Closed) {
		return;
	}
	logError(errorCode, _socket.errorString());
	_state = State::Closed;
	_error.fire({});
}

void WebSocketSocket::fail() {
	if (_state == State::Closed) {
		return;
	}
	_state = State::Closed;
	_socket.abort();
	_disconnected.fire({});
}

} // namespace MTP::details
