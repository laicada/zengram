//! Left column: search pill and the chat list.

use iced::widget::{Column, button, column, container, row, scrollable, space, text, text_input};
use iced::{Alignment, Element, Length};
use zengram_core::model::Chat;
use zengram_state::ListKind;

use super::widgets;
use crate::app::{App, Message};
use crate::theme;

const WIDTH: f32 = 320.0;

pub fn view(app: &App) -> Element<'_, Message> {
    let query = app.search.trim().to_lowercase();
    let chats = app.store.chat_list(app.list);

    let header = row![
        widgets::wordmark(20),
        space::horizontal(),
        button(text("Выйти").size(12))
            .padding([4, 10])
            .style(theme::ghost_button)
            .on_press(Message::LogOut),
    ]
    .align_y(Alignment::Center);

    let search = container(
        text_input("Поиск", &app.search)
            .on_input(Message::SearchChanged)
            .padding([8, 14])
            .size(14)
            .style(theme::bare_input),
    )
    .style(theme::search_pill);

    let mut list = Column::new().spacing(2);
    match app.list {
        ListKind::Main => {
            let archived = app.store.archive_unread();
            list = list.push(
                button(
                    row![
                        text("Архив").size(14).color(theme::MUTED),
                        space::horizontal(),
                        (archived > 0)
                            .then(|| text(archived.to_string()).size(12).color(theme::MUTED)),
                    ]
                    .align_y(Alignment::Center),
                )
                .padding([8, 12])
                .width(Length::Fill)
                .style(theme::chat_row(false))
                .on_press(Message::ShowList(ListKind::Archive)),
            );
        }
        ListKind::Archive => {
            list = list.push(
                button(text("← Все чаты").size(14).color(theme::MUTED))
                    .padding([8, 12])
                    .width(Length::Fill)
                    .style(theme::chat_row(false))
                    .on_press(Message::ShowList(ListKind::Main)),
            );
        }
    }
    for chat in chats
        .into_iter()
        .filter(|c| query.is_empty() || c.title.to_lowercase().contains(&query))
    {
        list = list.push(chat_row(app, chat));
    }

    let body = column![
        header,
        search,
        scrollable(list.padding([0, 4]))
            .height(Length::Fill)
            .style(theme::thin_scrollbar),
    ]
    .spacing(14)
    .padding([16, 12]);

    container(body)
        .width(Length::Fixed(WIDTH))
        .height(Length::Fill)
        .style(theme::sidebar)
        .into()
}

fn chat_row<'a>(app: &'a App, chat: &'a Chat) -> Element<'a, Message> {
    let selected = app.selected == Some(chat.id);
    let (preview, time) = match &chat.last_message {
        Some(m) => {
            let body = m.content.preview();
            let prefix = if m.outgoing {
                "Вы: ".to_owned()
            } else if matches!(chat.kind, zengram_core::ChatKind::Group) {
                format!("{}: ", app.store.sender_name(m.sender))
            } else {
                String::new()
            };
            (format!("{prefix}{body}"), widgets::short_time(m.date))
        }
        None => (String::new(), String::new()),
    };

    let badge = (chat.unread_count > 0).then(|| {
        container(
            text(chat.unread_count.to_string())
                .size(11)
                .font(widgets::BOLD),
        )
        .padding([2, 7])
        .style(theme::badge(chat.muted))
    });
    let mention = (chat.unread_mention_count > 0).then(|| {
        container(text("@").size(11).font(widgets::BOLD))
            .padding([2, 6])
            .style(theme::badge(false))
    });
    let pin = (chat.main.is_pinned && app.list == ListKind::Main && chat.unread_count == 0)
        .then(|| text("•").size(12).color(theme::MUTED));

    let top = row![
        text(chat.title.as_str())
            .size(15)
            .font(widgets::BOLD)
            .wrapping(text::Wrapping::None),
        space::horizontal(),
        text(time).size(11).color(theme::MUTED),
    ]
    .spacing(8)
    .align_y(Alignment::Center);
    let bottom = row![
        text(preview)
            .size(13)
            .color(theme::MUTED)
            .wrapping(text::Wrapping::None)
            .width(Length::Fill),
    ]
    .push(mention)
    .push(badge)
    .push(pin)
    .spacing(6)
    .align_y(Alignment::Center);

    let content = row![
        widgets::avatar(chat.id, &chat.title, 46.0),
        column![top, bottom]
            .spacing(3)
            .width(Length::Fill)
            .clip(true),
    ]
    .spacing(12)
    .align_y(Alignment::Center);

    button(content)
        .padding([8, 10])
        .width(Length::Fill)
        .style(theme::chat_row(selected))
        .on_press(Message::SelectChat(chat.id))
        .into()
}
