#!/usr/bin/env python3
"""Post a short text about a Zengram release to the Telegram channel.

Minimal on purpose: the release title and a few lines, no buttons, no links.
The files are uploaded to the channel by hand.

The text is .github/telegram/<tag>.txt when that file exists, otherwise the
first paragraph of the release notes.

Environment:
  TELEGRAM_BOT_TOKEN  bot token
  TELEGRAM_CHAT_ID    channel id, for example -1005869148172
  TELEGRAM_EDIT_ID    optional id of an existing post to rewrite instead of
                      sending a new one
  GITHUB_TOKEN, GITHUB_REPOSITORY, RELEASE_TAG
"""
import html
import json
import os
import re
import sys
import urllib.error
import urllib.request

NOTES_DIR = os.path.join(os.path.dirname(__file__), "..", "telegram")


def request(url, data=None, headers=None):
    body = json.dumps(data).encode() if data is not None else None
    req = urllib.request.Request(url, data=body, headers=headers or {})
    if body is not None:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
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


def build_text(release):
    title = release.get("name") or release["tag_name"]
    head = "<b>%s</b>" % html.escape(title, quote=False)
    notes = html.escape(short_notes(release), quote=False)
    return head + ("\n\n" + notes if notes else "")


def main():
    token = os.environ["TELEGRAM_BOT_TOKEN"].strip()
    chat = os.environ["TELEGRAM_CHAT_ID"].strip()
    repo = os.environ["GITHUB_REPOSITORY"]
    tag = os.environ["RELEASE_TAG"].strip()
    edit_id = os.environ.get("TELEGRAM_EDIT_ID", "").strip()
    gh_headers = {"Authorization": "Bearer " + os.environ["GITHUB_TOKEN"],
                  "Accept": "application/vnd.github+json"}

    release = request("https://api.github.com/repos/%s/releases/tags/%s" % (repo, tag),
                      headers=gh_headers)
    if "tag_name" not in release:
        sys.exit("Release %s not found: %s" % (tag, release.get("message")))
    if release.get("draft"):
        sys.exit("Release %s is a draft, not posting." % tag)

    payload = {
        "chat_id": chat,
        "text": build_text(release),
        "parse_mode": "HTML",
        "link_preview_options": {"is_disabled": True},
    }
    api = "https://api.telegram.org/bot%s/" % token
    if edit_id:
        payload["message_id"] = int(edit_id)
        payload["reply_markup"] = {"inline_keyboard": []}
        result = request(api + "editMessageText", payload)
    else:
        result = request(api + "sendMessage", payload)
    if not result.get("ok"):
        sys.exit("Telegram refused the post: %s" % result.get("description"))
    message_id = result["result"]["message_id"]
    print("::notice::%s %s in %s, message %s"
          % ("Rewrote" if edit_id else "Posted", tag, chat, message_id))


if __name__ == "__main__":
    main()
