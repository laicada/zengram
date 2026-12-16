mod chats;
mod conversation;
mod login;
pub mod widgets;

use iced::widget::{column, container, row, text};
use iced::{Element, Length};
use zengram_core::model::AuthStep;

use crate::app::{App, Message};
use crate::theme;

pub fn root(app: &App) -> Element<'_, Message> {
    let content: Element<'_, Message> = if let Some(error) = &app.fatal {
        setup(error)
    } else {
        match &app.store.auth {
            Some(AuthStep::Ready) => main_window(app),
            Some(
                step @ (AuthStep::WaitPhone
                | AuthStep::WaitCode { .. }
                | AuthStep::WaitPassword { .. }
                | AuthStep::WaitRegistration
                | AuthStep::WaitOtherDevice { .. }
                | AuthStep::Unsupported(_)),
            ) => login::view(app, step),
            Some(AuthStep::LoggingOut | AuthStep::Closing | AuthStep::Closed) => splash("Выход…"),
            Some(AuthStep::Starting) | None => splash("Подключение…"),
        }
    };
    container(content)
        .width(Length::Fill)
        .height(Length::Fill)
        .style(theme::app_bg)
        .into()
}

fn main_window(app: &App) -> Element<'_, Message> {
    let divider = container(text(""))
        .width(1)
        .height(Length::Fill)
        .style(theme::divider);
    row![chats::view(app), divider, conversation::view(app)].into()
}

fn splash(label: &str) -> Element<'_, Message> {
    container(
        column![
            widgets::wordmark(34),
            text(label).size(14).color(theme::MUTED)
        ]
        .spacing(10)
        .align_x(iced::Alignment::Center),
    )
    .center(Length::Fill)
    .into()
}

fn setup(error: &str) -> Element<'_, Message> {
    let config_path = zengram_core::Config::config_file()
        .map(|p| p.display().to_string())
        .unwrap_or_default();
    let body = column![
        widgets::wordmark(30),
        text("Нужны ключи Telegram API").size(18),
        text(error).size(13).color(theme::MUTED),
        text("1. Получите api_id и api_hash на my.telegram.org/apps").size(14),
        text("2. Задайте переменные ZENGRAM_API_ID и ZENGRAM_API_HASH (или файл .env рядом с программой)")
            .size(14),
        text(format!("   либо создайте {config_path}")).size(13).color(theme::MUTED),
        text("3. Перезапустите Zengram").size(14),
    ]
    .spacing(12)
    .max_width(560);
    container(container(body).padding(32).style(theme::card))
        .center(Length::Fill)
        .into()
}
