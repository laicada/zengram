// Zengram: a second way to Telegram through Cloudflare Workers.
// How to install it: docs/bypass.md.
//
// It passes bytes between a WebSocket and a Telegram data center. Messages
// are encrypted between the app and Telegram, the worker can't read them.
// It connects only to the addresses below, so it is not an open proxy.

import { connect } from 'cloudflare:sockets';

const PORT = 443;
const DATA_CENTERS = {
  1: '149.154.175.50',
  2: '149.154.167.51',
  3: '149.154.175.100',
  4: '149.154.167.91',
  5: '149.154.171.5',
  203: '91.105.192.100',
};

export default {
  async fetch(request) {
    const url = new URL(request.url);
    const hostname = DATA_CENTERS[url.searchParams.get('dc')];
    if (url.pathname !== '/apiws' || !hostname) {
      return new Response('Not found', { status: 404 });
    }
    if ((request.headers.get('Upgrade') || '').toLowerCase() !== 'websocket') {
      return new Response('WebSocket expected', { status: 426 });
    }

    const socket = connect({ hostname, port: PORT });
    try {
      await socket.opened;
    } catch {
      return new Response('Data center is not available', { status: 502 });
    }

    const [client, server] = Object.values(new WebSocketPair());
    server.binaryType = 'arraybuffer';
    server.accept();

    const writer = socket.writable.getWriter();
    const close = () => {
      try { server.close(); } catch {}
      socket.close().catch(() => {});
    };
    server.addEventListener('message', ({ data }) => {
      if (typeof data === 'string') {
        close();
      } else {
        writer.write(new Uint8Array(data)).catch(close);
      }
    });
    server.addEventListener('close', close);
    server.addEventListener('error', close);

    socket.readable.pipeTo(new WritableStream({
      write(chunk) { server.send(chunk); },
    })).then(close, close);

    return new Response(null, { status: 101, webSocket: client });
  },
};
