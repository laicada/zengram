/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mtproto/details/mtproto_abstract_socket.h"
#include "mtproto/websocket_bypass.h"
#include "base/timer.h"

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

	enum class FramePart {
		Header,
		Payload,
	};

	void dial();
	void redialOrFail(const QString &reason);
	void tcpConnected();
	void ready();
	void timeout();
	void socketDisconnected();
	void socketReadyRead();
	void sendUpgradeRequest();
	[[nodiscard]] bool readUpgradeResponse();
	[[nodiscard]] bool readFrames();
	[[nodiscard]] bool readFrameHeader(int &offset);
	[[nodiscard]] bool finishFrame();
	void writeFrame(uchar opcode, bytes::const_span a, bytes::const_span b);
	void handleError(int errorCode);
	void fail(const QString &reason);

	const WebSocketRoute _route;
	std::unique_ptr<QSslSocket> _socket;
	std::unique_ptr<DirectRouteUse> _directUse;
	base::Timer _timer;
	int _generation = 0;
	int _dials = 0;
	QString _address;
	int _port = 0;

	QByteArray _key;
	QByteArray _raw;
	QByteArray _incoming;
	int _incomingOffset = 0;
	State _state = State::NotConnected;

	FramePart _framePart = FramePart::Header;
	uchar _frameOpcode = 0;
	bool _frameMasked = false;
	std::array<uchar, 4> _frameMask = {};
	quint64 _frameLeft = 0;
	int _frameMaskIndex = 0;
	QByteArray _controlPayload;

};

} // namespace MTP::details
