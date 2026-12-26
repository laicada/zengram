# Zengram features

All options are in Settings → Zengram, and every one is off until you turn it
on. Time spent in Zengram today is at the bottom of that section.

- **Ghost mode:** don't send read receipts, always appear offline, don't send
  "typing...", view stories without marking them as viewed.
- **Deleted messages:** messages that others delete stay in the chat with the
  "deleted" mark.
- **Edit history:** previous versions of an edited message are in its context
  menu, under "Edit history".
- **Runes:** a lock by the message field. With the lock closed, messages and
  captions go out as runes: other apps show ᛙᛖᛌᚽ ᚠᚳᚦ, Zengram shows the text.
  Right-click the lock to set a secret word for the chat, then only those who
  entered the same word can read it. Without a secret word the runes are a
  disguise, not protection: the code of Zengram is open. Photos, files and
  voice messages themselves are not hidden. Turned on in Settings → Zengram →
  Experimental; while it is off there is no lock, but runes from others are readable.
- **Remind me:** in the message menu; the message goes to Saved Messages as a
  scheduled message, so Telegram reminds you on every device.
- **Hide a person in groups:** "Hide messages from …" in the message menu
  hides their messages and notifications in all groups, only for you. Undo it
  from their profile menu.
- **Name history:** when someone changes their name or username while
  Zengram runs, the change is saved; "Name history" in their menu shows it.
- **Online alerts:** "Alert when online" in a person's chat or profile menu.
- **Accounts:** up to 32 accounts, without Premium.
- **Undo send:** a sent message waits 5 seconds, with "Undo" in a toast.
- **Quiet hours:** pick chats with "Add to quiet hours" in their menu; their
  notifications are silent at the time set in Settings (23:00–08:00 at first).
- **Local pins:** "Pin locally" in a chat's menu keeps it on top of the list
  below the regular pinned chats, with no limit, only on this computer.
- **Forward without author** by default (the forward box can still turn
  names back on).
- **Copy without names and time:** copying several messages gives their text
  only.
- **IDs:** message ID in the message menu (click to copy), user and chat ID in
  profiles.
- **Hide the stories bar** above the chat list and **hide call buttons** in
  chats and profiles.
- **Keywords:** messages with words from your list are highlighted and
  notify you even in muted chats.
- **Chat menu:** "Send silently by default" for chosen chats, "Mute until I
  reply" (the chat is unmuted as soon as you write there), "Screenshot of an
  area" (drag a rectangle on the screen, it opens in the send box).
- **Send images without compression** by default.
- **Hide chats:** "Hide from list" in a chat's menu; a personal chat comes back
  with a new message, a group with a mention or a reply to you.
- **ZEN look:** themes with a horizon line or waves behind the chat.
- **Theme editor** for colors, messages, userpics, unread counters and
  background. In winter any theme has snow and colored garlands.
- **Confirmations** before calls, stickers and voice messages.
- **Clean links:** tracking parameters are removed when links are copied or
  sent.
- **Details:** seconds in message times, exact numbers of views, reactions and
  subscribers, approximate registration date in profiles, chat and date in the
  names of saved files, "To the beginning" in the chat menu.
- **Other:** hide sponsored messages in channels, keep the window on top.

Deleted messages and edit history cover messages loaded while Zengram runs and
are kept until it quits. Some of these options go against the Telegram API
Terms of Service; use them at your own risk.

## What differs from Telegram Desktop

- Name **Zengram** and an own icon instead of the Telegram logo
  (app icons, intro screen, QR login).
- Own app ids (installer AppId, Windows AppUserModelID, notification
  activator), so Zengram can be installed next to Telegram Desktop.
  Its data lives in `%APPDATA%\Zengram`.
- Auto-update from Telegram's servers is off
  (`DESKTOP_APP_DISABLE_AUTOUPDATE=ON`), and so are crash reports to Telegram
  (`DESKTOP_APP_DISABLE_CRASH_REPORTS=ON`). Zengram checks this repository's
  Releases for new versions instead.
