# Building Zengram

## How it is built

[.github/workflows/windows.yml](../.github/workflows/windows.yml) builds on
GitHub Actions; nothing has to be built by hand.

1. Job **Libraries** builds Qt, FFmpeg, WebRTC and the other dependencies with
   upstream's `Telegram/build/prepare/prepare.py` and caches them. The first
   build takes many hours: when a run is about to hit the time limit, it saves
   its progress and starts the next run itself. When the cache is complete, job
   **Check** finds that out and this job is skipped.
2. Job **Zengram** compiles the Release build with the `api_id` and `api_hash`
   from the repository secrets `ZENGRAM_API_ID` and `ZENGRAM_API_HASH`, then
   packs the installer ([zengram/installer.iss](../zengram/installer.iss)) and a
   portable zip. Compiled files are kept between runs by
   [ccache](https://ccache.dev), so only what has changed is compiled; the
   notice "ccache" on the run page shows how much was reused.

A branch starts from the compiled files of `main`. Several features that are
ready at the same time are quicker to build together, in one branch, than each
in its own.

A push to `main` gives artifacts; a tag `v*` also publishes a release.

## Updating from upstream

Zengram is based on the upstream release written in
[.github/upstream-version](../.github/upstream-version) (submodules point at
upstream). [upstream-sync.yml](../.github/workflows/upstream-sync.yml) brings in
new releases, see [upstream.md](upstream.md). Upstream's own README
is kept in [README.upstream.md](README.upstream.md).
