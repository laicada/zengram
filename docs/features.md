# Zengram features

All options are in Settings → Zengram, and every one is off until you turn it
on. Time spent in Zengram today is at the bottom of that section.

- **Ghost mode:** don't send read receipts, always appear offline, don't send
  "typing...", view stories without marking them as viewed.
- **Human delay** (Experimental, part of ghost mode): chats you read are
  marked as read for others after a random time, never at night, or a few
  seconds before you answer. The pace for one person is in the chat's menu.
- **Deleted messages:** messages that others delete stay in the chat with the
  "deleted" mark.
- **Edit history:** previous versions of an edited message are in its context
  menu, under "Edit history".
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
- **Lightning rod:** new chats from people you don't know wait in a separate
  quiet place, without notifications and unread counters. For each person it
  shows when the account was created, common groups and signs of spam, with
  "Let in" and "Block". Contacts, bots, service chats with login codes and
  everyone you have written to always stay in the list. Off by default.
- **Cleanup:** Settings → Zengram → Chats and folders. Shows chats with no
  messages for a chosen time, channels you haven't read for a chosen time and
  downloaded files by chat; removes the chosen ones at once. Pinned chats and
  those you manage are never shown.
- **Temporary join:** "Join for a time" or "Leave automatically" in the menu
  of a group or channel, "For a week" in the invite link window. Zengram
  leaves by itself when the time is up, or at its next start.
- **Bypassing blocks:** when Telegram is blocked, Zengram looks for a way
  around by itself and remembers what works in each network. "Check the
  bypass" in Settings → Zengram → Network shows which Telegram servers are
  available. How it works and how to add your own way: [bypass.md](bypass.md).
- **Rune cipher** (Experimental): a lock by the message field. While it is
  closed, messages are sent in runes: other apps show runes, Zengram shows the
  text. Without a secret word it is only a disguise, any Zengram can read it;
  with a secret word set in the chat only those who know it can.
- **Reply to a part of a voice message:** choose the piece you answer to.
- **Voice messages without pauses** (Experimental): long pauses are cut
  short while playing, the next voice message is loaded in advance and starts
  right after the previous one, a quiet voice can be made louder. The message
  itself doesn't change.
- **Rune theme:** messages, counters, voice messages and the chat background
  come alive with runes. While it is on, the theme editor has the tab "Runes"
  with a switch for each effect. At the first start of 0.1.4 everyone sees the
  runes awaken once, in any theme.
- **Rain theme:** rain on the chat background, its own in every chat or of the
  same strength in all of them. Drops break on messages, a lightning strikes
  from some of the new ones, wind blows when you send, deleted messages are
  washed away, voice messages lead the rain. Each effect has a switch in the
  theme editor.
- **ZEN look:** themes with a horizon line or waves behind the chat.
- **Theme editor** for colors, messages, userpics, unread counters and
  background. In winter any theme has snow and colored garlands.
- **Video messages:** hover a playing round video to get the seek ring, or use
  the line under the player bar on top; it works for voice messages too.
- **Confirmations** before calls, stickers and voice messages.
- **Clean links:** tracking parameters are removed when links are copied or
  sent.
- **Details:** seconds in message times, exact numbers of views, reactions and
  subscribers, approximate registration date in profiles, chat and date in the
  names of saved files, "To the beginning" in the chat menu.
- **Wrong keyboard layout:** Pause or Ctrl+Shift+L turns "ghbdtn" into
  "привет" and back (Russian and Ukrainian layouts). Works on the last words
  typed in one alphabet or on the selected text.
- **Copy code:** a button in notifications about messages with a login code.
- **Hide service messages in groups:** who joined, left or pinned a message.
- **Local time of a person:** set the city in the chat menu, the time is shown
  near the name.
- **Streamer mode:** hides chat previews, notification text, phone numbers
  and balances. Names and usernames of people turn into runes, the same ones
  for the same person; groups, channels and bots keep their names.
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
