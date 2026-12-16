<p align="center"><img src="zengram/logo.png" width="128" alt="Zengram"></p>

# Zengram

Zengram is an unofficial Telegram client for Windows, a fork of
[Telegram Desktop](https://github.com/telegramdesktop/tdesktop) **v7.5.3**.
For now it is the upstream client with its own name and icon; the "Night"
redesign comes next.

It uses the Telegram API with its own `api_id`, and it is not affiliated with
Telegram. The source code is under GPLv3 with the OpenSSL exception, like
upstream: see [LICENSE](LICENSE) and [LEGAL](LEGAL).

## What differs from Telegram Desktop

- Name **Zengram** and an own icon instead of the Telegram logo
  (app icons, intro screen, QR login).
- Own app ids (installer AppId, Windows AppUserModelID, notification
  activator), so Zengram can be installed next to Telegram Desktop.
  Its data lives in `%APPDATA%\Zengram`.
- Auto-update from Telegram's servers is off
  (`DESKTOP_APP_DISABLE_AUTOUPDATE=ON`), and so are crash reports to Telegram
  (`DESKTOP_APP_DISABLE_CRASH_REPORTS=ON`). New versions come from this
  repository's Releases.

## Download

Get `Zengram-setup-x64-<version>.exe` (installer) or
`Zengram-portable-x64-<version>.zip` from
[Releases](../../releases), or from the artifacts of the latest
[Windows installer](../../actions/workflows/windows.yml) run.

## How it is built

[.github/workflows/windows.yml](.github/workflows/windows.yml) builds on
GitHub Actions; nothing has to be built by hand.

1. Job **Libraries** builds Qt, FFmpeg, WebRTC and the other dependencies with
   upstream's `Telegram/build/prepare/prepare.py` and caches them. The first
   build takes many hours: when a run is about to hit the time limit, it saves
   its progress and starts the next run itself.
2. Job **Zengram** compiles the Release build with the `api_id` and `api_hash`
   from the repository secrets `ZENGRAM_API_ID` and `ZENGRAM_API_HASH`, then
   packs the installer ([zengram/installer.iss](zengram/installer.iss)) and a
   portable zip.

A push to `main` gives artifacts; a tag `v*` also publishes a release.

## Updating from upstream

The tree is a snapshot of upstream tag `v7.5.3` (submodules point at
upstream). Zengram changes are listed above; `git diff` against the upstream
tag shows them. Upstream's own README is kept in
[docs/README.upstream.md](docs/README.upstream.md).
