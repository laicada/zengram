#!/usr/bin/env python3
"""Post a GitHub release of Zengram to the Telegram channel.

Sends the release files themselves to the channel as one album, with a short
caption under the last file: the release title and a few lines of notes. No
buttons and no links, to keep the channel minimal.

The caption is .github/telegram/<tag>.txt when that file exists, otherwise
the first paragraph of the release notes.

Bots may upload only 50 MB through the cloud Bot API, and the builds are
larger, so the workflow starts a local Bot API server (limit 2 GB) and points
TELEGRAM_API_URL at it.

Environment:
  TELEGRAM_BOT_TOKEN   bot token
  TELEGRAM_CHAT_ID     channel id, for example -1005869148172
  TELEGRAM_API_URL     Bot API server, default https://api.telegram.org
  TELEGRAM_DELETE_IDS  optional message ids (comma separated) to delete
                       after posting, for replacing an older post
  GITHUB_TOKEN, GITHUB_REPOSITORY, RELEASE_TAG
"""
import html
import json
import os
import re
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

CAPTION_LIMIT = 1024
NOTES_DIR = os.path.join(os.path.dirname(__file__), "..", "telegram")


def request(url, data=None, headers=None):
    body = json.dumps(data).encode() if data is not None else None
    req = urllib.request.Request(url, data=body, headers=headers or {})
    if body is not None:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=120) as resp:
            return json.load(resp)
    except urllib.error.HTTPError as e:
        try:
            return json.load(e)
        except ValueError:
            raise e


def strip_markdown(text):
    text = re.sub(r"`([^`]+)`", r"\1", text)
    text = re.sub(r"\*\*(.+?)\*\*", r"\1", text)
    text = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)
    return text.strip()


def short_notes(release):
    path = os.path.join(NOTES_DIR, release["tag_name"] + ".txt")
    if os.path.isfile(path):
        with open(path, encoding="utf-8") as f:
            return f.read().strip()
    body = (release.get("body") or "").replace("\r\n", "\n").strip()
    first = re.split(r"\n\s*\n", body, maxsplit=1)[0] if body else ""
    return strip_markdown(first)


def build_caption(release):
    title = release.get("name") or release["tag_name"]
    head = "<b>%s</b>" % html.escape(title, quote=False)
    notes = html.escape(short_notes(release), quote=False)
    caption = head + ("\n\n" + notes if notes else "")
    if len(caption) > CAPTION_LIMIT:
        caption = caption[:CAPTION_LIMIT - 1].rsplit("\n", 1)[0] + "…"
    return caption


def download(asset, folder, gh_headers):
    path = os.path.join(folder, asset["name"])
    req = urllib.request.Request(asset["url"], headers=dict(
        gh_headers, Accept="application/octet-stream"))
    with urllib.request.urlopen(req, timeout=600) as resp, open(path, "wb") as f:
        while True:
            chunk = resp.read(1 << 20)
            if not chunk:
                break
            f.write(chunk)
    return path


def curl_post(url, fields, files):
    cmd = ["curl", "-sS", "--fail-with-body", "--max-time", "1800", "-X", "POST", url]
    for key, value in fields.items():
        cmd += ["--form-string", "%s=%s" % (key, value)]
    for key, path in files.items():
        cmd += ["-F", "%s=@%s" % (key, path)]
    out = subprocess.run(cmd, capture_output=True, text=True)
    try:
        return json.loads(out.stdout)
    except ValueError:
        sys.exit("Bot API answered: %s %s" % (out.stdout[:500], out.stderr[:500]))


def main():
    token = os.environ["TELEGRAM_BOT_TOKEN"].strip()
    chat = os.environ["TELEGRAM_CHAT_ID"].strip()
    api = os.environ.get("TELEGRAM_API_URL", "").rstrip("/") or "https://api.telegram.org"
    api = "%s/bot%s/" % (api, token)
    repo = os.environ["GITHUB_REPOSITORY"]
    tag = os.environ["RELEASE_TAG"].strip()
    gh_headers = {"Authorization": "Bearer " + os.environ["GITHUB_TOKEN"],
                  "Accept": "application/vnd.github+json"}

    release = request("https://api.github.com/repos/%s/releases/tags/%s" % (repo, tag),
                      headers=gh_headers)
    if "tag_name" not in release:
        sys.exit("Release %s not found: %s" % (tag, release.get("message")))
    if release.get("draft"):
        sys.exit("Release %s is a draft, not posting." % tag)

    caption = build_caption(release)
    assets = sorted(release.get("assets", []),
                    key=lambda a: "setup" not in a["name"].lower())

    if api.startswith("https://api.telegram.org/"):
        big = [a["name"] for a in assets if a["size"] > 50 * 1024 * 1024]
        if big:
            sys.exit("%s are over the 50 MB cloud Bot API limit. Set the secrets "
                     "TELEGRAM_API_ID and TELEGRAM_API_HASH so the workflow can run "
                     "a local Bot API server." % ", ".join(big))

    if not assets:
        result = request(api + "sendMessage", {
            "chat_id": chat, "text": caption, "parse_mode": "HTML",
            "link_preview_options": {"is_disabled": True}})
    else:
        with tempfile.TemporaryDirectory() as folder:
            paths = [download(a, folder, gh_headers) for a in assets]
            if len(paths) == 1:
                result = curl_post(api + "sendDocument",
                                   {"chat_id": chat, "caption": caption, "parse_mode": "HTML"},
                                   {"document": paths[0]})
            else:
                media, files = [], {}
                for i, path in enumerate(paths):
                    item = {"type": "document", "media": "attach://file%d" % i}
                    if i == len(paths) - 1:
                        item.update(caption=caption, parse_mode="HTML")
                    media.append(item)
                    files["file%d" % i] = path
                result = curl_post(api + "sendMediaGroup",
                                   {"chat_id": chat, "media": json.dumps(media)}, files)

    if not result.get("ok"):
        sys.exit("Telegram refused the post: %s" % result.get("description"))
    posted = result["result"]
    ids = [m["message_id"] for m in (posted if isinstance(posted, list) else [posted])]
    print("::notice::Posted %s to %s, message ids %s" % (tag, chat, ",".join(map(str, ids))))

    for old in filter(None, (s.strip() for s in os.environ.get("TELEGRAM_DELETE_IDS", "").split(","))):
        gone = request(api + "deleteMessage", {"chat_id": chat, "message_id": int(old)})
        print("Deleted old message %s: %s" % (old, gone.get("ok") or gone.get("description")))


if __name__ == "__main__":
    main()
