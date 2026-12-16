//! Small reusable pieces.

use iced::widget::{container, rich_text, span, text};
use iced::{Element, Font, Length, font};

use crate::app::Message;
use crate::theme;

pub const BOLD: Font = Font {
    weight: font::Weight::Semibold,
    ..Font::DEFAULT
};

/// "zen" in white, "gram" in crimson.
pub fn wordmark<'a>(size: u32) -> Element<'a, Message> {
    rich_text![
        span("zen").font(BOLD).color(theme::TEXT),
        span("gram").font(BOLD).color(theme::CRIMSON_BRIGHT),
    ]
    .size(size as f32)
    .on_link_click(iced::never)
    .into()
}

/// Round avatar with the first letter of the title.
pub fn avatar<'a>(id: i64, title: &str, size: f32) -> Element<'a, Message> {
    let letter: String = title
        .chars()
        .find(|c| c.is_alphanumeric())
        .map(|c| c.to_uppercase().collect())
        .unwrap_or_else(|| "·".into());
    container(text(letter).size(size * 0.42).font(BOLD))
        .width(Length::Fixed(size))
        .height(Length::Fixed(size))
        .center_x(Length::Fixed(size))
        .center_y(Length::Fixed(size))
        .style(theme::avatar(id))
        .into()
}

/// Local "HH:MM" for today, "DD.MM" otherwise.
pub fn short_time(unix: i32) -> String {
    use chrono::{Local, TimeZone};
    let Some(t) = Local.timestamp_opt(unix as i64, 0).single() else {
        return String::new();
    };
    if t.date_naive() == Local::now().date_naive() {
        t.format("%H:%M").to_string()
    } else {
        t.format("%d.%m").to_string()
    }
}

pub fn clock(unix: i32) -> String {
    use chrono::{Local, TimeZone};
    Local
        .timestamp_opt(unix as i64, 0)
        .single()
        .map(|t| t.format("%H:%M").to_string())
        .unwrap_or_default()
}
