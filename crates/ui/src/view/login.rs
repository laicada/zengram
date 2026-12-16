//! Login: phone → code → (2FA password) → (registration).

use iced::widget::{button, column, container, text, text_input};
use iced::{Alignment, Element, Length};
use zengram_core::model::AuthStep;

use super::widgets;
use crate::app::{App, Message};
use crate::theme;

pub fn view<'a>(app: &'a App, step: &'a AuthStep) -> Element<'a, Message> {
    let login = &app.login;
    let busy = login.busy;

    let field = |placeholder: &str, value: &str| {
        text_input(placeholder, value)
            .padding(14)
            .size(16)
            .style(theme::input)
    };
    let primary = |label: &'a str, enabled: bool, msg: Message| {
        button(container(text(label).size(15)).center_x(Length::Fill))
            .padding([12, 20])
            .width(Length::Fill)
            .style(theme::accent_button)
            .on_press_maybe((enabled && !busy).then_some(msg))
    };

    let (title, subtitle, form): (&str, String, Element<'a, Message>) = match step {
        AuthStep::WaitPhone => (
            "Вход",
            "Номер телефона в международном формате".into(),
            column![
                field("+7 900 000 00 00", &login.phone)
                    .on_input(Message::PhoneChanged)
                    .on_submit(Message::SubmitPhone),
                primary("Далее", login.phone.trim().len() > 5, Message::SubmitPhone),
            ]
            .spacing(14)
            .into(),
        ),
        AuthStep::WaitCode {
            phone, delivery, ..
        } => (
            "Код",
            format!("Код для {phone} отправлен {delivery}"),
            column![
                field("Код", &login.code)
                    .on_input(Message::CodeChanged)
                    .on_submit(Message::SubmitCode),
                primary("Войти", !login.code.trim().is_empty(), Message::SubmitCode),
                button(container(text("Отправить код иначе").size(13)).center_x(Length::Fill))
                    .width(Length::Fill)
                    .style(theme::ghost_button)
                    .on_press_maybe((!busy).then_some(Message::ResendCode)),
            ]
            .spacing(14)
            .into(),
        ),
        AuthStep::WaitPassword { hint } => (
            "Облачный пароль",
            if hint.is_empty() {
                "Включена двухэтапная аутентификация".into()
            } else {
                format!("Подсказка: {hint}")
            },
            column![
                field("Пароль", &login.password)
                    .secure(true)
                    .on_input(Message::PasswordChanged)
                    .on_submit(Message::SubmitPassword),
                primary("Войти", !login.password.is_empty(), Message::SubmitPassword),
            ]
            .spacing(14)
            .into(),
        ),
        AuthStep::WaitRegistration => (
            "Регистрация",
            "Этот номер ещё не зарегистрирован в Telegram".into(),
            column![
                field("Имя", &login.first_name).on_input(Message::FirstNameChanged),
                field("Фамилия (необязательно)", &login.last_name)
                    .on_input(Message::LastNameChanged)
                    .on_submit(Message::SubmitRegistration),
                primary(
                    "Создать аккаунт",
                    !login.first_name.trim().is_empty(),
                    Message::SubmitRegistration
                ),
            ]
            .spacing(14)
            .into(),
        ),
        AuthStep::WaitOtherDevice { link } => (
            "Подтвердите вход",
            "Откройте ссылку на устройстве, где вы уже вошли".into(),
            text(link.as_str()).size(13).color(theme::MUTED).into(),
        ),
        AuthStep::Unsupported(what) => ("Вход", what.clone(), column![].into()),
        _ => ("", String::new(), column![].into()),
    };

    let error = login
        .error
        .as_deref()
        .map(|e| text(e).size(13).color(theme::CRIMSON_BRIGHT));

    let card = column![
        widgets::wordmark(30),
        column![
            text(title).size(22).font(widgets::BOLD),
            text(subtitle).size(14).color(theme::MUTED),
        ]
        .spacing(6)
        .align_x(Alignment::Center),
        form,
    ]
    .push(error)
    .spacing(24)
    .align_x(Alignment::Center)
    .width(Length::Fixed(360.0));

    container(container(card).padding(36).style(theme::card))
        .center(Length::Fill)
        .into()
}
