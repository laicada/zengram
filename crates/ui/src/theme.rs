//! «Ночь» (Night): near-black surfaces, crimson accents, nothing extra.

use iced::widget::{button, container, scrollable, text_input};
use iced::{Background, Border, Color, Shadow, Theme, Vector, color, theme::Palette};

pub const BG: Color = color!(0x0b0b0d);
pub const SIDEBAR: Color = color!(0x0f0f12);
pub const SURFACE: Color = color!(0x17171b);
pub const SURFACE_HOVER: Color = color!(0x1e1e23);
pub const LINE: Color = color!(0x222228);
pub const TEXT: Color = color!(0xe9e6e7);
pub const MUTED: Color = color!(0x85838a);
pub const CRIMSON: Color = color!(0xc0182f);
pub const CRIMSON_BRIGHT: Color = color!(0xe0263f);
pub const CRIMSON_DEEP: Color = color!(0x4a0d17);
pub const OUT_BUBBLE: Color = color!(0x3a0c15);
pub const IN_BUBBLE: Color = color!(0x18181c);

pub fn night() -> Theme {
    Theme::custom(
        "Ночь",
        Palette {
            background: BG,
            text: TEXT,
            primary: CRIMSON,
            success: color!(0x3aa36b),
            warning: color!(0xd99a2b),
            danger: CRIMSON_BRIGHT,
        },
    )
}

/// Avatar colours: muted, dark, all leaning warm to fit the palette.
const AVATAR: [Color; 6] = [
    color!(0x7a1626),
    color!(0x5b2340),
    color!(0x6b3a1f),
    color!(0x2f3a5c),
    color!(0x24524a),
    color!(0x4b2d6b),
];

pub fn avatar_color(id: i64) -> Color {
    AVATAR[id.unsigned_abs() as usize % AVATAR.len()]
}

fn border(radius: f32) -> Border {
    Border {
        radius: radius.into(),
        ..Border::default()
    }
}

pub fn app_bg(_: &Theme) -> container::Style {
    container::Style {
        background: Some(BG.into()),
        text_color: Some(TEXT),
        ..Default::default()
    }
}

pub fn sidebar(_: &Theme) -> container::Style {
    container::Style {
        background: Some(SIDEBAR.into()),
        border: Border {
            color: LINE,
            width: 0.0,
            radius: 0.0.into(),
        },
        ..Default::default()
    }
}

pub fn divider(_: &Theme) -> container::Style {
    container::Style {
        background: Some(LINE.into()),
        ..Default::default()
    }
}

pub fn card(_: &Theme) -> container::Style {
    container::Style {
        background: Some(SURFACE.into()),
        border: Border {
            color: LINE,
            width: 1.0,
            radius: 18.0.into(),
        },
        ..Default::default()
    }
}

pub fn avatar(id: i64) -> impl Fn(&Theme) -> container::Style {
    move |_| container::Style {
        background: Some(avatar_color(id).into()),
        text_color: Some(TEXT),
        border: border(999.0),
        ..Default::default()
    }
}

pub fn badge(muted: bool) -> impl Fn(&Theme) -> container::Style {
    move |_| container::Style {
        background: Some(if muted { SURFACE_HOVER } else { CRIMSON }.into()),
        text_color: Some(TEXT),
        border: border(999.0),
        ..Default::default()
    }
}

pub fn bubble(outgoing: bool) -> impl Fn(&Theme) -> container::Style {
    move |_| container::Style {
        background: Some(if outgoing { OUT_BUBBLE } else { IN_BUBBLE }.into()),
        text_color: Some(TEXT),
        border: Border {
            color: if outgoing { CRIMSON_DEEP } else { LINE },
            width: 1.0,
            radius: 14.0.into(),
        },
        ..Default::default()
    }
}

pub fn service_pill(_: &Theme) -> container::Style {
    container::Style {
        background: Some(SURFACE.into()),
        text_color: Some(MUTED),
        border: border(999.0),
        ..Default::default()
    }
}

/// The floating composer: lifted off the feed with a soft shadow.
pub fn composer(_: &Theme) -> container::Style {
    container::Style {
        background: Some(SURFACE.into()),
        border: Border {
            color: LINE,
            width: 1.0,
            radius: 26.0.into(),
        },
        shadow: Shadow {
            color: Color::from_rgba(0.0, 0.0, 0.0, 0.6),
            offset: Vector::new(0.0, 8.0),
            blur_radius: 28.0,
        },
        ..Default::default()
    }
}

pub fn chat_row(selected: bool) -> impl Fn(&Theme, button::Status) -> button::Style {
    move |_, status| {
        let bg = match (selected, status) {
            (true, _) => Some(CRIMSON_DEEP.into()),
            (false, button::Status::Hovered | button::Status::Pressed) => {
                Some(SURFACE_HOVER.into())
            }
            _ => None,
        };
        button::Style {
            background: bg,
            text_color: TEXT,
            border: border(12.0),
            ..Default::default()
        }
    }
}

pub fn accent_button(_: &Theme, status: button::Status) -> button::Style {
    let bg = match status {
        button::Status::Hovered | button::Status::Pressed => CRIMSON_BRIGHT,
        button::Status::Disabled => CRIMSON_DEEP,
        button::Status::Active => CRIMSON,
    };
    button::Style {
        background: Some(bg.into()),
        text_color: if status == button::Status::Disabled {
            MUTED
        } else {
            TEXT
        },
        border: border(999.0),
        ..Default::default()
    }
}

pub fn ghost_button(_: &Theme, status: button::Status) -> button::Style {
    button::Style {
        background: matches!(status, button::Status::Hovered | button::Status::Pressed)
            .then_some(Background::Color(SURFACE_HOVER)),
        text_color: match status {
            button::Status::Hovered | button::Status::Pressed => TEXT,
            _ => MUTED,
        },
        border: border(999.0),
        ..Default::default()
    }
}

pub fn input(_: &Theme, status: text_input::Status) -> text_input::Style {
    let focused = matches!(status, text_input::Status::Focused { .. });
    text_input::Style {
        background: SURFACE.into(),
        border: Border {
            color: if focused { CRIMSON } else { LINE },
            width: 1.0,
            radius: 12.0.into(),
        },
        icon: MUTED,
        placeholder: MUTED,
        value: TEXT,
        selection: CRIMSON_DEEP,
    }
}

/// Borderless input, used inside the composer and the search pill.
pub fn bare_input(_: &Theme, _: text_input::Status) -> text_input::Style {
    text_input::Style {
        background: Color::TRANSPARENT.into(),
        border: Border::default(),
        icon: MUTED,
        placeholder: MUTED,
        value: TEXT,
        selection: CRIMSON_DEEP,
    }
}

pub fn search_pill(_: &Theme) -> container::Style {
    container::Style {
        background: Some(SURFACE.into()),
        border: border(999.0),
        ..Default::default()
    }
}

pub fn thin_scrollbar(theme: &Theme, status: scrollable::Status) -> scrollable::Style {
    let mut s = scrollable::default(theme, status);
    for rail in [&mut s.vertical_rail, &mut s.horizontal_rail] {
        rail.background = None;
        rail.border = Border::default();
        rail.scroller.background = SURFACE_HOVER.into();
        rail.scroller.border = border(999.0);
    }
    s
}
