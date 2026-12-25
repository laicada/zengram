/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mtproto/details/mtproto_abstract_socket.h"
#include "mtproto/websocket_bypass.h"

#include <QtNetwork/QSslSocket>

namespace MTP::details {

class WebSocketSocket final : public AbstractSocket {
public:
	WebSocketSocket(
		not_null<QThread*> thread,
		const WebSocketRoute &route);

	void connectToHost(const QString &address, int port) override;
	bool isGoodStartNonce(bytes::const_span nonce) override;
	void timedOut() override;
	bool isConnected() override;
	bool hasBytesAvailable() override;
	int64 read(bytes::span buffer) override;
	void write(bytes::const_span prefix, bytes::const_span buffer) override;

	int32 debugState() override;
	QString debugPostfix() const override;

private:
	enum class State {
		NotConnected,
		Connecting,
		Upgrading,
		Connected,
		Closed,
	};

	void encrypted();
	void socketReadyRead();
	void sendUpgradeRequest();
	[[nodiscard]] bool readUpgradeResponse();
	[[nodiscard]] bool readFrames();
	void writeFrame(uchar opcode, bytes::const_span a, bytes::const_span b);
	void handleError(int errorCode);
	void fail();

	const WebSocketRoute _route;
	QSslSocket _socket;
	QByteArray _key;
	QByteArray _raw;
	QByteArray _incoming;
	int _incomingOffset = 0;
	State _state = State::NotConnected;

};

} // namespace MTP::details
