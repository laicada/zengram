//! In-memory client state. Pure data: it only applies [`Event`]s and answers
//! queries, so it is fully unit-testable without TDLib or a window.

use std::collections::{BTreeMap, HashMap};

use zengram_core::model::*;

#[derive(Debug, Default)]
pub struct Store {
    pub auth: Option<AuthStep>,
    chats: HashMap<ChatId, Chat>,
    users: HashMap<UserId, User>,
    /// Loaded messages per chat, keyed (and so ordered) by message id.
    messages: HashMap<ChatId, BTreeMap<MessageId, Message>>,
    /// Chats whose history has been loaded back to the first message.
    history_complete: HashMap<ChatId, bool>,
}

/// Which chat list to show.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum ListKind {
    #[default]
    Main,
    Archive,
}

impl Store {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn apply(&mut self, event: Event) {
        match event {
            Event::Auth(step) => {
                if matches!(step, AuthStep::Closed | AuthStep::LoggingOut) {
                    self.clear_session();
                }
                self.auth = Some(step);
            }
            Event::NewChat(chat) => {
                self.chats.insert(chat.id, *chat);
            }
            Event::ChatTitle { chat_id, title } => {
                if let Some(c) = self.chats.get_mut(&chat_id) {
                    c.title = title;
                }
            }
            Event::ChatLastMessage {
                chat_id,
                message,
                main,
                archived,
            } => {
                if let Some(c) = self.chats.get_mut(&chat_id) {
                    c.last_message = message.map(|m| *m);
                    if let Some(o) = main {
                        c.main = o;
                    }
                    if let Some(o) = archived {
                        c.archived = o;
                    }
                }
            }
            Event::ChatPosition {
                chat_id,
                main,
                archived,
            } => {
                if let Some(c) = self.chats.get_mut(&chat_id) {
                    if let Some(o) = main {
                        c.main = o;
                    }
                    if let Some(o) = archived {
                        c.archived = o;
                    }
                }
            }
            Event::ChatReadInbox {
                chat_id,
                unread_count,
            } => {
                if let Some(c) = self.chats.get_mut(&chat_id) {
                    c.unread_count = unread_count;
                }
            }
            Event::ChatReadOutbox {
                chat_id,
                last_read_outbox_message_id,
            } => {
                if let Some(c) = self.chats.get_mut(&chat_id) {
                    c.last_read_outbox_message_id = last_read_outbox_message_id;
                }
            }
            Event::ChatUnreadMentions { chat_id, count } => {
                if let Some(c) = self.chats.get_mut(&chat_id) {
                    c.unread_mention_count = count;
                }
            }
            Event::NewMessage(m) => self.insert_message(*m),
            Event::MessageSent { old_id, message }
            | Event::MessageSendFailed { old_id, message } => {
                if let Some(list) = self.messages.get_mut(&message.chat_id) {
                    list.remove(&old_id);
                }
                self.insert_message(*message);
            }
            Event::MessageContent {
                chat_id,
                message_id,
                content,
            } => {
                if let Some(m) = self.message_mut(chat_id, message_id) {
                    m.content = content;
                }
            }
            Event::MessageEdited {
                chat_id,
                message_id,
            } => {
                if let Some(m) = self.message_mut(chat_id, message_id) {
                    m.edited = true;
                }
            }
            Event::MessagesDeleted {
                chat_id,
                message_ids,
            } => {
                if let Some(list) = self.messages.get_mut(&chat_id) {
                    for id in message_ids {
                        list.remove(&id);
                    }
                }
            }
            Event::User(user) => {
                self.users.insert(user.id, *user);
            }
            Event::UserOnline { user_id, online } => {
                if let Some(u) = self.users.get_mut(&user_id) {
                    u.online = online;
                }
            }
        }
    }

    fn clear_session(&mut self) {
        self.chats.clear();
        self.users.clear();
        self.messages.clear();
        self.history_complete.clear();
    }

    fn message_mut(&mut self, chat_id: ChatId, id: MessageId) -> Option<&mut Message> {
        self.messages.get_mut(&chat_id)?.get_mut(&id)
    }

    fn insert_message(&mut self, m: Message) {
        // Only keep messages for chats whose history we already hold, so an
        // unopened chat doesn't end up with a gap between old and new messages.
        if let Some(list) = self.messages.get_mut(&m.chat_id) {
            list.insert(m.id, m);
        }
    }

    /// Adds a page of history (any order).
    pub fn add_history(&mut self, chat_id: ChatId, page: Vec<Message>, complete: bool) {
        let list = self.messages.entry(chat_id).or_default();
        for m in page {
            list.insert(m.id, m);
        }
        if complete {
            self.history_complete.insert(chat_id, true);
        }
    }

    pub fn has_history(&self, chat_id: ChatId) -> bool {
        self.messages.contains_key(&chat_id)
    }

    pub fn history_complete(&self, chat_id: ChatId) -> bool {
        self.history_complete
            .get(&chat_id)
            .copied()
            .unwrap_or(false)
    }

    /// Loaded messages, oldest first.
    pub fn messages(&self, chat_id: ChatId) -> impl Iterator<Item = &Message> {
        self.messages
            .get(&chat_id)
            .into_iter()
            .flat_map(|l| l.values())
    }

    pub fn oldest_message_id(&self, chat_id: ChatId) -> Option<MessageId> {
        self.messages.get(&chat_id)?.keys().next().copied()
    }

    pub fn chat(&self, id: ChatId) -> Option<&Chat> {
        self.chats.get(&id)
    }

    pub fn user(&self, id: UserId) -> Option<&User> {
        self.users.get(&id)
    }

    /// Chats of a list in Telegram order: pinned first, then by `order` desc.
    pub fn chat_list(&self, kind: ListKind) -> Vec<&Chat> {
        let pos = |c: &Chat| match kind {
            ListKind::Main => c.main,
            ListKind::Archive => c.archived,
        };
        let mut list: Vec<&Chat> = self.chats.values().filter(|c| pos(c).order != 0).collect();
        // TDLib's order already puts pinned chats first.
        list.sort_by(|a, b| pos(b).order.cmp(&pos(a).order).then(b.id.cmp(&a.id)));
        list
    }

    pub fn archive_unread(&self) -> i32 {
        self.chats
            .values()
            .filter(|c| c.archived.order != 0 && !c.muted)
            .map(|c| c.unread_count)
            .sum()
    }

    /// Display name of a message sender.
    pub fn sender_name(&self, sender: Sender) -> String {
        match sender {
            Sender::User(id) => self
                .users
                .get(&id)
                .map(User::full_name)
                .unwrap_or_else(|| "…".into()),
            Sender::Chat(id) => self
                .chats
                .get(&id)
                .map(|c| c.title.clone())
                .unwrap_or_else(|| "…".into()),
        }
    }

    /// Subtitle under a chat title: online status for people.
    pub fn chat_status(&self, chat_id: ChatId) -> Option<String> {
        let chat = self.chats.get(&chat_id)?;
        Some(match chat.kind {
            ChatKind::Private { user_id } | ChatKind::Secret { user_id } => {
                match self.users.get(&user_id) {
                    Some(u) if u.online => "в сети".into(),
                    Some(u) => u
                        .username
                        .as_ref()
                        .map(|n| format!("@{n}"))
                        .unwrap_or_else(|| "был(а) недавно".into()),
                    None => String::new(),
                }
            }
            ChatKind::Group => "группа".into(),
            ChatKind::Channel => "канал".into(),
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn chat(id: ChatId, order: i64) -> Chat {
        Chat {
            id,
            title: format!("chat {id}"),
            kind: ChatKind::Group,
            unread_count: 0,
            unread_mention_count: 0,
            last_read_outbox_message_id: 0,
            last_message: None,
            main: ChatOrder {
                order,
                is_pinned: false,
            },
            archived: ChatOrder::default(),
            muted: false,
        }
    }

    fn msg(chat_id: ChatId, id: MessageId, text: &str) -> Message {
        Message {
            id,
            chat_id,
            sender: Sender::User(1),
            outgoing: true,
            date: 0,
            edited: false,
            send_state: SendState::Sent,
            content: Content::Text(text.into()),
        }
    }

    #[test]
    fn chat_list_is_ordered_and_hides_unlisted() {
        let mut s = Store::new();
        s.apply(Event::NewChat(Box::new(chat(1, 10))));
        s.apply(Event::NewChat(Box::new(chat(2, 30))));
        s.apply(Event::NewChat(Box::new(chat(3, 0))));
        s.apply(Event::NewChat(Box::new(chat(4, 20))));
        let ids: Vec<_> = s.chat_list(ListKind::Main).iter().map(|c| c.id).collect();
        assert_eq!(ids, vec![2, 4, 1]);

        s.apply(Event::ChatPosition {
            chat_id: 1,
            main: Some(ChatOrder {
                order: 99,
                is_pinned: true,
            }),
            archived: None,
        });
        let ids: Vec<_> = s.chat_list(ListKind::Main).iter().map(|c| c.id).collect();
        assert_eq!(ids, vec![1, 2, 4]);
    }

    #[test]
    fn sent_message_replaces_pending_one() {
        let mut s = Store::new();
        s.add_history(7, vec![msg(7, 1, "old")], false);
        let mut pending = msg(7, 1_000_000, "hi");
        pending.send_state = SendState::Pending;
        s.apply(Event::NewMessage(Box::new(pending)));
        assert_eq!(s.messages(7).count(), 2);

        s.apply(Event::MessageSent {
            old_id: 1_000_000,
            message: Box::new(msg(7, 2, "hi")),
        });
        let ids: Vec<_> = s.messages(7).map(|m| m.id).collect();
        assert_eq!(ids, vec![1, 2]);
    }

    #[test]
    fn new_messages_for_unloaded_chats_are_not_kept() {
        let mut s = Store::new();
        s.apply(Event::NewMessage(Box::new(msg(5, 1, "x"))));
        assert!(!s.has_history(5));
    }

    #[test]
    fn logout_clears_everything() {
        let mut s = Store::new();
        s.apply(Event::NewChat(Box::new(chat(1, 10))));
        s.add_history(1, vec![msg(1, 1, "a")], true);
        s.apply(Event::Auth(AuthStep::LoggingOut));
        assert!(s.chat_list(ListKind::Main).is_empty());
        assert!(!s.has_history(1));
    }
}
