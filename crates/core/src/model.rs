//! Zengram's own domain types. The UI and state never see raw TDLib structs:
//! everything is converted once, in [`crate::convert`].

pub type ChatId = i64;
pub type MessageId = i64;
pub type UserId = i64;

/// Where the login flow currently is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum AuthStep {
    /// TDLib is starting; parameters are sent automatically.
    Starting,
    WaitPhone,
    WaitCode {
        phone: String,
        /// How the code was delivered, e.g. "в приложении Telegram".
        delivery: String,
        /// Seconds before a different delivery method can be requested.
        timeout: i32,
    },
    WaitPassword {
        hint: String,
    },
    WaitRegistration,
    /// QR login confirmation on another device.
    WaitOtherDevice {
        link: String,
    },
    /// A step Zengram does not support yet (e-mail login, Premium purchase…).
    Unsupported(String),
    Ready,
    LoggingOut,
    Closing,
    Closed,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum ChatKind {
    Private { user_id: UserId },
    Group,
    Channel,
    Secret { user_id: UserId },
}

/// Position of a chat in the main chat list. `order == 0` means "not in the list".
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ChatOrder {
    pub order: i64,
    pub is_pinned: bool,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Chat {
    pub id: ChatId,
    pub title: String,
    pub kind: ChatKind,
    pub unread_count: i32,
    pub unread_mention_count: i32,
    pub last_read_outbox_message_id: MessageId,
    pub last_message: Option<Message>,
    pub main: ChatOrder,
    pub archived: ChatOrder,
    pub muted: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Sender {
    User(UserId),
    Chat(ChatId),
}

#[derive(Clone, Debug, PartialEq)]
pub enum MediaKind {
    Photo,
    Video,
    Animation,
    Audio,
    Voice,
    VideoNote,
    Document { file_name: String },
}

#[derive(Clone, Debug, PartialEq)]
pub enum Content {
    Text(String),
    Media {
        kind: MediaKind,
        caption: String,
    },
    Sticker {
        emoji: String,
    },
    Emoji(String),
    Poll {
        question: String,
    },
    Location,
    Contact {
        name: String,
    },
    Call {
        video: bool,
        duration: i32,
    },
    /// Service message ("X joined the group", "photo changed"…).
    Service(String),
    /// Content type Zengram does not render yet.
    Unsupported,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SendState {
    Sent,
    Pending,
    Failed,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Message {
    pub id: MessageId,
    pub chat_id: ChatId,
    pub sender: Sender,
    pub outgoing: bool,
    /// Unix time, seconds.
    pub date: i32,
    pub edited: bool,
    pub send_state: SendState,
    pub content: Content,
}

#[derive(Clone, Debug, PartialEq)]
pub struct User {
    pub id: UserId,
    pub first_name: String,
    pub last_name: String,
    pub username: Option<String>,
    pub online: bool,
}

impl User {
    pub fn full_name(&self) -> String {
        match (self.first_name.is_empty(), self.last_name.is_empty()) {
            (false, false) => format!("{} {}", self.first_name, self.last_name),
            (false, true) => self.first_name.clone(),
            (true, false) => self.last_name.clone(),
            (true, true) => "Удалённый аккаунт".into(),
        }
    }
}

impl Content {
    /// One-line preview for the chat list.
    pub fn preview(&self) -> String {
        fn with_caption(label: &str, caption: &str) -> String {
            if caption.is_empty() {
                label.to_owned()
            } else {
                format!("{label}, {caption}")
            }
        }
        match self {
            Content::Text(text) => text.lines().next().unwrap_or_default().to_owned(),
            Content::Media { kind, caption } => {
                let label = match kind {
                    MediaKind::Photo => "Фото",
                    MediaKind::Video => "Видео",
                    MediaKind::Animation => "GIF",
                    MediaKind::Audio => "Аудио",
                    MediaKind::Voice => "Голосовое сообщение",
                    MediaKind::VideoNote => "Видеосообщение",
                    MediaKind::Document { file_name } => file_name.as_str(),
                };
                with_caption(label, caption)
            }
            Content::Sticker { emoji } => format!("{emoji} Стикер"),
            Content::Emoji(emoji) => emoji.clone(),
            Content::Poll { question } => format!("Опрос: {question}"),
            Content::Location => "Геопозиция".into(),
            Content::Contact { name } => format!("Контакт: {name}"),
            Content::Call { video: true, .. } => "Видеозвонок".into(),
            Content::Call { video: false, .. } => "Звонок".into(),
            Content::Service(text) => text.clone(),
            Content::Unsupported => "Сообщение не поддерживается".into(),
        }
    }
}

/// Everything the UI needs to know, pushed from the TDLib thread.
#[derive(Clone, Debug)]
pub enum Event {
    Auth(AuthStep),
    NewChat(Box<Chat>),
    ChatTitle {
        chat_id: ChatId,
        title: String,
    },
    ChatLastMessage {
        chat_id: ChatId,
        message: Option<Box<Message>>,
        main: Option<ChatOrder>,
        archived: Option<ChatOrder>,
    },
    ChatPosition {
        chat_id: ChatId,
        main: Option<ChatOrder>,
        archived: Option<ChatOrder>,
    },
    ChatReadInbox {
        chat_id: ChatId,
        unread_count: i32,
    },
    ChatReadOutbox {
        chat_id: ChatId,
        last_read_outbox_message_id: MessageId,
    },
    ChatUnreadMentions {
        chat_id: ChatId,
        count: i32,
    },
    NewMessage(Box<Message>),
    MessageSent {
        old_id: MessageId,
        message: Box<Message>,
    },
    MessageSendFailed {
        old_id: MessageId,
        message: Box<Message>,
    },
    MessageContent {
        chat_id: ChatId,
        message_id: MessageId,
        content: Content,
    },
    MessageEdited {
        chat_id: ChatId,
        message_id: MessageId,
    },
    MessagesDeleted {
        chat_id: ChatId,
        message_ids: Vec<MessageId>,
    },
    User(Box<User>),
    UserOnline {
        user_id: UserId,
        online: bool,
    },
}
