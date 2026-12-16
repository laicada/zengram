//! TDLib → Zengram conversions. This is the only module that knows TDLib's
//! (large and frequently changing) type layout.

use tdlib_rs::enums::{
    self, AuthenticationCodeType, AuthorizationState, ChatList, ChatType, MessageContent,
    MessageSendingState, Update, UserStatus,
};
use tdlib_rs::types;

use crate::model::*;

pub(crate) fn auth_step(state: &AuthorizationState) -> AuthStep {
    match state {
        AuthorizationState::WaitTdlibParameters => AuthStep::Starting,
        AuthorizationState::WaitPhoneNumber => AuthStep::WaitPhone,
        AuthorizationState::WaitCode(s) => AuthStep::WaitCode {
            phone: s.code_info.phone_number.clone(),
            delivery: code_delivery(&s.code_info.r#type),
            timeout: s.code_info.timeout,
        },
        AuthorizationState::WaitPassword(s) => AuthStep::WaitPassword {
            hint: s.password_hint.clone(),
        },
        AuthorizationState::WaitRegistration(_) => AuthStep::WaitRegistration,
        AuthorizationState::WaitOtherDeviceConfirmation(s) => AuthStep::WaitOtherDevice {
            link: s.link.clone(),
        },
        AuthorizationState::WaitEmailAddress(_) | AuthorizationState::WaitEmailCode(_) => {
            AuthStep::Unsupported("вход по e-mail пока не поддерживается".into())
        }
        AuthorizationState::WaitPremiumPurchase(_) => {
            AuthStep::Unsupported("для входа Telegram требует покупку Premium".into())
        }
        AuthorizationState::Ready => AuthStep::Ready,
        AuthorizationState::LoggingOut => AuthStep::LoggingOut,
        AuthorizationState::Closing => AuthStep::Closing,
        AuthorizationState::Closed => AuthStep::Closed,
    }
}

fn code_delivery(kind: &AuthenticationCodeType) -> String {
    match kind {
        AuthenticationCodeType::TelegramMessage(_) => "в приложении Telegram на другом устройстве",
        AuthenticationCodeType::Sms(_)
        | AuthenticationCodeType::SmsWord(_)
        | AuthenticationCodeType::SmsPhrase(_) => "по SMS",
        AuthenticationCodeType::Call(_) => "звонком",
        AuthenticationCodeType::FlashCall(_) | AuthenticationCodeType::MissedCall(_) => {
            "в номере входящего звонка"
        }
        AuthenticationCodeType::Fragment(_) => "на Fragment",
        AuthenticationCodeType::FirebaseAndroid(_) | AuthenticationCodeType::FirebaseIos(_) => {
            "по SMS"
        }
    }
    .into()
}

/// Splits TDLib positions into (main list, archive).
fn orders(positions: &[types::ChatPosition]) -> (Option<ChatOrder>, Option<ChatOrder>) {
    let mut main = None;
    let mut archived = None;
    for p in positions {
        let order = ChatOrder {
            order: p.order,
            is_pinned: p.is_pinned,
        };
        match p.list {
            ChatList::Main => main = Some(order),
            ChatList::Archive => archived = Some(order),
            ChatList::Folder(_) => {}
        }
    }
    (main, archived)
}

pub(crate) fn chat(c: &types::Chat) -> Chat {
    let kind = match &c.r#type {
        ChatType::Private(p) => ChatKind::Private { user_id: p.user_id },
        ChatType::BasicGroup(_) => ChatKind::Group,
        ChatType::Supergroup(s) if s.is_channel => ChatKind::Channel,
        ChatType::Supergroup(_) => ChatKind::Group,
        ChatType::Secret(s) => ChatKind::Secret { user_id: s.user_id },
    };
    let (main, archived) = orders(&c.positions);
    Chat {
        id: c.id,
        title: c.title.clone(),
        kind,
        unread_count: c.unread_count,
        unread_mention_count: c.unread_mention_count,
        last_read_outbox_message_id: c.last_read_outbox_message_id,
        last_message: c.last_message.as_ref().map(message),
        main: main.unwrap_or_default(),
        archived: archived.unwrap_or_default(),
        muted: c.notification_settings.mute_for > 0,
    }
}

pub(crate) fn message(m: &types::Message) -> Message {
    Message {
        id: m.id,
        chat_id: m.chat_id,
        sender: match &m.sender_id {
            enums::MessageSender::User(u) => Sender::User(u.user_id),
            enums::MessageSender::Chat(c) => Sender::Chat(c.chat_id),
        },
        outgoing: m.is_outgoing,
        date: m.date,
        edited: m.edit_date != 0,
        send_state: match m.sending_state {
            None => SendState::Sent,
            Some(MessageSendingState::Pending(_)) => SendState::Pending,
            Some(MessageSendingState::Failed(_)) => SendState::Failed,
        },
        content: content(&m.content),
    }
}

pub(crate) fn content(c: &MessageContent) -> Content {
    let media = |kind, caption: &types::FormattedText| Content::Media {
        kind,
        caption: caption.text.clone(),
    };
    match c {
        MessageContent::MessageText(t) => Content::Text(t.text.text.clone()),
        MessageContent::MessagePhoto(p) => media(MediaKind::Photo, &p.caption),
        MessageContent::MessageVideo(v) => media(MediaKind::Video, &v.caption),
        MessageContent::MessageAnimation(a) => media(MediaKind::Animation, &a.caption),
        MessageContent::MessageAudio(a) => media(MediaKind::Audio, &a.caption),
        MessageContent::MessageVoiceNote(v) => media(MediaKind::Voice, &v.caption),
        MessageContent::MessageVideoNote(_) => Content::Media {
            kind: MediaKind::VideoNote,
            caption: String::new(),
        },
        MessageContent::MessageDocument(d) => media(
            MediaKind::Document {
                file_name: d.document.file_name.clone(),
            },
            &d.caption,
        ),
        MessageContent::MessageSticker(s) => Content::Sticker {
            emoji: s.sticker.emoji.clone(),
        },
        MessageContent::MessageAnimatedEmoji(e) => Content::Emoji(e.emoji.clone()),
        MessageContent::MessagePoll(p) => Content::Poll {
            question: p.poll.question.text.clone(),
        },
        MessageContent::MessageLocation(_) | MessageContent::MessageVenue(_) => Content::Location,
        MessageContent::MessageContact(c) => Content::Contact {
            name: format!("{} {}", c.contact.first_name, c.contact.last_name)
                .trim()
                .to_owned(),
        },
        MessageContent::MessageCall(c) => Content::Call {
            video: c.is_video,
            duration: c.duration,
        },
        MessageContent::MessageChatChangeTitle(t) => {
            Content::Service(format!("Название изменено на «{}»", t.title))
        }
        MessageContent::MessageChatChangePhoto(_) => Content::Service("Фото чата изменено".into()),
        MessageContent::MessageChatDeletePhoto => Content::Service("Фото чата удалено".into()),
        MessageContent::MessageChatAddMembers(_) => {
            Content::Service("Новые участники в чате".into())
        }
        MessageContent::MessageChatJoinByLink | MessageContent::MessageChatJoinByRequest => {
            Content::Service("Присоединился к чату".into())
        }
        MessageContent::MessageChatDeleteMember(_) => Content::Service("Покинул чат".into()),
        MessageContent::MessagePinMessage(_) => Content::Service("Сообщение закреплено".into()),
        MessageContent::MessageBasicGroupChatCreate(_)
        | MessageContent::MessageSupergroupChatCreate(_) => Content::Service("Чат создан".into()),
        MessageContent::MessageScreenshotTaken => Content::Service("Сделан снимок экрана".into()),
        _ => Content::Unsupported,
    }
}

pub(crate) fn user(u: &types::User) -> User {
    User {
        id: u.id,
        first_name: u.first_name.clone(),
        last_name: u.last_name.clone(),
        username: u
            .usernames
            .as_ref()
            .and_then(|n| n.active_usernames.first().cloned()),
        online: matches!(u.status, UserStatus::Online(_)),
    }
}

/// Turns a TDLib update into a Zengram event, or `None` for updates we ignore.
pub(crate) fn event(update: Update) -> Option<Event> {
    Some(match update {
        Update::AuthorizationState(u) => Event::Auth(auth_step(&u.authorization_state)),
        Update::NewChat(u) => Event::NewChat(Box::new(chat(&u.chat))),
        Update::ChatTitle(u) => Event::ChatTitle {
            chat_id: u.chat_id,
            title: u.title,
        },
        Update::ChatLastMessage(u) => {
            let (main, archived) = orders(&u.positions);
            Event::ChatLastMessage {
                chat_id: u.chat_id,
                message: u.last_message.as_ref().map(|m| Box::new(message(m))),
                main,
                archived,
            }
        }
        Update::ChatPosition(u) => {
            let (main, archived) = orders(std::slice::from_ref(&u.position));
            if main.is_none() && archived.is_none() {
                return None;
            }
            Event::ChatPosition {
                chat_id: u.chat_id,
                main,
                archived,
            }
        }
        Update::ChatReadInbox(u) => Event::ChatReadInbox {
            chat_id: u.chat_id,
            unread_count: u.unread_count,
        },
        Update::ChatReadOutbox(u) => Event::ChatReadOutbox {
            chat_id: u.chat_id,
            last_read_outbox_message_id: u.last_read_outbox_message_id,
        },
        Update::ChatUnreadMentionCount(u) => Event::ChatUnreadMentions {
            chat_id: u.chat_id,
            count: u.unread_mention_count,
        },
        Update::NewMessage(u) => Event::NewMessage(Box::new(message(&u.message))),
        Update::MessageSendSucceeded(u) => Event::MessageSent {
            old_id: u.old_message_id,
            message: Box::new(message(&u.message)),
        },
        Update::MessageSendFailed(u) => Event::MessageSendFailed {
            old_id: u.old_message_id,
            message: Box::new(message(&u.message)),
        },
        Update::MessageContent(u) => Event::MessageContent {
            chat_id: u.chat_id,
            message_id: u.message_id,
            content: content(&u.new_content),
        },
        Update::MessageEdited(u) => Event::MessageEdited {
            chat_id: u.chat_id,
            message_id: u.message_id,
        },
        Update::DeleteMessages(u) if u.is_permanent => Event::MessagesDeleted {
            chat_id: u.chat_id,
            message_ids: u.message_ids,
        },
        Update::User(u) => Event::User(Box::new(user(&u.user))),
        Update::UserStatus(u) => Event::UserOnline {
            user_id: u.user_id,
            online: matches!(u.status, UserStatus::Online(_)),
        },
        _ => return None,
    })
}
