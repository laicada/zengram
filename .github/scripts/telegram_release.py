#!/usr/bin/env python3
"""Post a GitHub release of Zengram to the Telegram channel.

Reads the release by tag through the GitHub API and sends one message to the
channel through the Bot API: the title, the release notes and a button for
each file. The files themselves are not uploaded, because a bot may send at
most 50 MB and the builds are larger.

Environment:
  TELEGRAM_BOT_TOKEN  bot token (repository secret)
  TELEGRAM_CHAT_ID    channel id or @username; a bare id such as 5869148172
                      is also tried as -1005869148172
  GITHUB_TOKEN, GITHUB_REPOSITORY, RELEASE_TAG
"""
import html
import json
import os
import re
import sys
import urllib.error
import urllib.request

LIMIT = 4096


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


def inline(text):
    text = html.escape(text, quote=False)
    text = re.sub(r"`([^`]+)`", r"<code>\1</code>", text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", text)
    text = re.sub(r"(?<![\w*])\*(?!\s)(.+?)(?<!\s)\*(?![\w*])", r"<i>\1</i>", text)
    text = re.sub(r"\[([^\]]+)\]\((https?://[^)\s]+)\)",
                  lambda m: '<a href="%s">%s</a>' % (html.escape(m.group(2)), m.group(1)),
                  text)
    return text


def markdown_to_html(md):
    lines = []
    for line in md.replace("\r\n", "\n").split("\n"):
        stripped = line.strip()
        heading = re.match(r"#{1,6}\s+(.*)", stripped)
        bullet = re.match(r"[-*+]\s+(.*)", stripped)
        if heading:
            lines.append("<b>%s</b>" % inline(heading.group(1)))
        elif bullet:
            lines.append("• " + inline(bullet.group(1)))
        else:
            lines.append(inline(stripped))
    text = "\n".join(lines)
    return re.sub(r"\n{3,}", "\n\n", text).strip()


def size_label(size):
    return "%d МБ" % round(size / 1024 / 1024)


def button_label(name, size):
    lower = name.lower()
    if "setup" in lower or lower.endswith((".exe", ".msi")):
        kind = "Установщик"
    elif "portable" in lower or lower.endswith(".zip"):
        kind = "Портативная"
    else:
        kind = name
    return "⬇ %s (%s)" % (kind, size_label(size))


def build_message(release):
    title = release.get("name") or release["tag_name"]
    head = "<b>%s</b>" % html.escape(title, quote=False)
    tail = '\n\n<a href="%s">Страница релиза на GitHub</a>' % html.escape(release["html_url"])
    body = markdown_to_html(release.get("body") or "")
    text = head + ("\n\n" + body if body else "") + tail
    if len(text) > LIMIT:
        # Cut the plain notes (not the HTML) so no tag is left open.
        room = LIMIT - len(head) - len(tail) - 10
        plain = html.escape(re.sub(r"<[^>]+>", "", html.unescape(body)), quote=False)
        text = head + "\n\n" + plain[:room].rstrip() + "…" + tail
    return text


def chat_candidates(chat):
    chat = chat.strip()
    if chat.startswith("@") or chat.startswith("-"):
        return [chat]
    if chat.isdigit():
        return ["-100" + chat, chat, "-" + chat]
    return ["@" + chat]


def main():
    token = os.environ["TELEGRAM_BOT_TOKEN"].strip()
    chat = os.environ["TELEGRAM_CHAT_ID"]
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

    keyboard = [[{"text": button_label(a["name"], a["size"]),
                  "url": a["browser_download_url"]}]
                for a in sorted(release.get("assets", []),
                                key=lambda a: "setup" not in a["name"].lower())]
    payload = {
        "text": build_message(release),
        "parse_mode": "HTML",
        "link_preview_options": {"is_disabled": True},
    }
    if keyboard:
        payload["reply_markup"] = {"inline_keyboard": keyboard}

    api = "https://api.telegram.org/bot%s/sendMessage" % token
    errors = []
    for candidate in chat_candidates(chat):
        result = request(api, dict(payload, chat_id=candidate))
        if result.get("ok"):
            print("Posted %s to chat %s (message %s)."
                  % (tag, candidate, result["result"]["message_id"]))
            if candidate != chat.strip():
                print("::notice::Channel chat_id that works: %s" % candidate)
            return
        errors.append("%s: %s" % (candidate, result.get("description")))
    sys.exit("Telegram refused the post. " + "; ".join(errors))


if __name__ == "__main__":
    main()
