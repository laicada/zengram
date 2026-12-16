//! Right side: chat header, message feed and the floating composer.

use iced::widget::{
    Column, button, column, container, row, scrollable, space, stack, text, text_input,
};
use iced::{Alignment, Element, Length, Padding};
use zengram_core::model::{ChatKind, Content, Message as TgMessage, SendState};

use super::widgets;
use crate::app::{App, Message};
use crate::theme;

/// Feed column width: messages don't stretch across wide windows.
const FEED_WIDTH: f32 = 760.0;
const COMPOSER_HEIGHT: f32 = 96.0;

pub fn view(app: &App) -> Element<'_, Message> {
    let Some(chat) = app.selected.and_then(|id| app.store.chat(id)) else {
        return container(text("Выберите чат").size(14).color(theme::MUTED))
            .center(Length::Fill)
            .into();
    };

    let header = container(
        row![
            widgets::avatar(chat.id, &chat.title, 36.0),
            column![
                text(chat.title.as_str()).size(15).font(widgets::BOLD),
                text(app.store.chat_status(chat.id).unwrap_or_default())
                    .size(12)
                    .color(theme::MUTED),
            ]
            .spacing(2),
        ]
        .spacing(12)
        .align_y(Alignment::Center),
    )
    .padding([12, 20])
    .width(Length::Fill);

    let show_names = matches!(chat.kind, ChatKind::Group);
    let mut feed = Column::new().spacing(6).max_width(FEED_WIDTH);
    if !app.store.history_complete(chat.id) && app.store.has_history(chat.id) {
        feed = feed.push(
            container(
                button(text("Показать ранние сообщения").size(12))
                    .padding([6, 14])
                    .style(theme::ghost_button)
                    .on_press_maybe((!app.loading_history).then_some(Message::LoadOlder)),
            )
            .center_x(Length::Fill),
        );
    }
    let mut last_sender = None;
    for m in app.store.messages(chat.id) {
        let first_in_group = last_sender != Some(m.sender);
        last_sender = Some(m.sender);
        feed = feed.push(message(
            app,
            m,
            show_names && first_in_group && !m.outgoing,
            chat.last_read_outbox_message_id,
        ));
    }
    if app.loading_history && !app.store.has_history(chat.id) {
        feed = feed
            .push(container(text("Загрузка…").size(13).color(theme::MUTED)).center_x(Length::Fill));
    }

    let feed = scrollable(container(feed).center_x(Length::Fill).padding(Padding {
        top: 16.0,
        right: 24.0,
        bottom: COMPOSER_HEIGHT,
        left: 24.0,
    }))
    .anchor_bottom()
    .height(Length::Fill)
    .style(theme::thin_scrollbar);

    let layers = stack![feed, composer(app)];
    column![header, layers].into()
}

fn message<'a>(
    app: &'a App,
    m: &'a TgMessage,
    show_name: bool,
    last_read_outbox: i64,
) -> Element<'a, Message> {
    if let Content::Service(label) = &m.content {
        return container(
            container(text(label.as_str()).size(12))
                .padding([4, 12])
                .style(theme::service_pill),
        )
        .center_x(Length::Fill)
        .into();
    }

    let body = match &m.content {
        Content::Text(t) => t.clone(),
        Content::Media { caption, .. } if !caption.is_empty() => {
            format!(
                "[{}]\n{caption}",
                m.content.preview().split(',').next().unwrap_or_default()
            )
        }
        other => format!("[{}]", other.preview()),
    };

    let status = if m.outgoing {
        match m.send_state {
            SendState::Pending => " ◷",
            SendState::Failed => " !",
            SendState::Sent if m.id <= last_read_outbox => " ✓✓",
            SendState::Sent => " ✓",
        }
    } else {
        ""
    };
    let meta = format!(
        "{}{}{}",
        if m.edited { "изм. " } else { "" },
        widgets::clock(m.date),
        status
    );

    let mut inner = Column::new().spacing(4);
    if show_name {
        inner = inner.push(
            text(app.store.sender_name(m.sender))
                .size(12)
                .font(widgets::BOLD)
                .color(theme::CRIMSON_BRIGHT),
        );
    }
    inner = inner
        .push(text(body).size(14))
        .push(container(text(meta).size(10).color(theme::MUTED)).align_right(Length::Shrink));

    let bubble = container(inner)
        .padding([8, 12])
        .max_width(FEED_WIDTH * 0.72)
        .style(theme::bubble(m.outgoing));

    let line = if m.outgoing {
        row![space::horizontal(), bubble]
    } else {
        row![bubble, space::horizontal()]
    };
    line.width(Length::Fill).into()
}

fn composer(app: &App) -> Element<'_, Message> {
    let can_send = !app.composer.trim().is_empty();
    let input = text_input("Сообщение", &app.composer)
        .on_input(Message::ComposerChanged)
        .on_submit(Message::Send)
        .padding([10, 6])
        .size(15)
        .style(theme::bare_input);
    let send = button(text("↑").size(18).font(widgets::BOLD))
        .padding([6, 13])
        .style(theme::accent_button)
        .on_press_maybe(can_send.then_some(Message::Send));

    let pill = container(row![input, send].spacing(8).align_y(Alignment::Center))
        .padding([6, 8])
        .padding(Padding {
            top: 6.0,
            right: 8.0,
            bottom: 6.0,
            left: 18.0,
        })
        .max_width(FEED_WIDTH - 48.0)
        .style(theme::composer);

    let error = app
        .error
        .as_deref()
        .map(|e| text(e).size(12).color(theme::CRIMSON_BRIGHT));

    container(
        column![]
            .push(error)
            .push(pill)
            .spacing(6)
            .align_x(Alignment::Center),
    )
    .center_x(Length::Fill)
    .align_bottom(Length::Fill)
    .padding([20, 24])
    .into()
}
