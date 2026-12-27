# Bypassing blocks

Where Telegram is blocked, Zengram connects the way Telegram Web does: MTProto
inside of a WebSocket. Messages stay encrypted between the app and Telegram,
nothing on the way can read them. Calls use UDP and don't go this way.

## Ways

| Id | Way | Telegram servers |
| --- | --- | --- |
| `tcp` | regular connection | all |
| `direct`, `direct-media` | Telegram Web, 149.154.167.220 | 2, 4 |
| `cf` | `kws1…5.<domain>` through Cloudflare | all |
| `worker` | a Cloudflare Worker | all |
| `plain` | same as `cf`, without TLS (port 80) | all |
| `relay` | other addresses of Telegram Web | all, often closed |

They start one after another, the first one to answer is used. What worked and
what didn't is kept for each network in `tdata/zengram_bypass.json` (networks
are stored as hashes) and changes the order next time; no way is excluded for
good. Fast ways go first. A way that answers slower than 0.6 seconds twice in a
row, or freezes twice after connecting, goes after those that weren't tried yet, and
the main connection leaves a slow way by itself. A regular connection is considered blocked for 30 minutes (up to 2 hours
if it repeats) when it was silent twice while another way won, or when it froze
twice.

Everything is in `mtproto/websocket_bypass*`,
`mtproto/details/mtproto_websocket_socket.*` and `mtproto/session_private.cpp`.

## Your own domain

The domain must be on Cloudflare, the free plan is enough.

1. DNS: add `A` records with the proxy on (orange cloud):

   | Name | Address |
   | --- | --- |
   | `kws1` | 149.154.175.50 |
   | `kws2` | 149.154.167.51 |
   | `kws3` | 149.154.175.100 |
   | `kws4` | 149.154.167.91 |
   | `kws5` | 149.154.171.5 |
   | `kws203` | 91.105.192.100 |

2. Rules → Configuration Rules: if *Hostname* starts with `kws`, then *SSL* is
   *Flexible*. Don't change the SSL mode of the whole domain if it has a site.
3. For `plain` to work, *Always Use HTTPS* must be off for these names.

## Your own Worker

1. Workers & Pages → Create → start with "Hello World" → Deploy.
2. Edit code, replace everything with [bypass-worker.js](bypass-worker.js),
   Deploy.
3. Put the address (`….workers.dev`) into the domain field in Zengram.

The free plan has 100,000 connections a day.

## The check

"Check the bypass" gives one line, for example
`DC2(blocked) tcp=silent direct=210 cf=180`: a number is the answer time in
milliseconds, a word is the reason: `silent` no answer, `dns` the name is not
found, `refused` or `closed` the connection was dropped, `tls` and
`tls-silent` TLS was cut, `http302` this server isn't there, `http5xx`
Cloudflare couldn't reach Telegram. `(blocked)` means the regular connection
is known to be blocked in this network. After `used:` come the ways that carried
messages lately, with their answer time and how many times they froze
(`cf=80/froze2`), then the settings that delay sending, if they are on.
