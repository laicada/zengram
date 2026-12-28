/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_palette.h"

#include "ui/style/style_core_palette.h"
#include "zengram/zengram_settings.h"
#include "window/themes/window_theme_editor.h"

namespace Zengram::Palette {
namespace {

constexpr auto kAccentHueGate = 30. / 360.;
constexpr auto kAccentMinSaturation = 0.2;

struct Group {
	Role role = Role();
	std::vector<const char*> keys;
};

[[nodiscard]] const std::vector<Group> &Groups() {
	static const auto result = std::vector<Group>{
		{ Role::Accent, {
			"windowActiveTextFg",
			"activeButtonBg",
			"activeButtonBgOver",
			"activeLineFg",
			"lightButtonFg",
			"lightButtonFgOver",
			"sliderBgActive",
			"radialFg",
			"mediaPlayerActiveFg",
			"historySendIconFg",
			"historySendIconFgOver",
			"windowBgActive",
			"filterInputBorderFg",
			"historyComposeIconFgOver",
		} },
		{ Role::WindowBg, {
			"windowBg",
			"windowBgOver",
			"windowBgRipple",
			"boxBg",
			"menuBg",
			"menuBgOver",
			"menuBgRipple",
			"emojiPanBg",
			"mainMenuBg",
			"notificationBg",
		} },
		{ Role::TitleBar, { "titleBg", "titleBgActive" } },
		{ Role::Text, {
			"windowFg",
			"windowFgOver",
			"windowBoldFg",
			"windowBoldFgOver",
			"boxTextFg",
			"boxTitleFg",
		} },
		{ Role::SubText, {
			"windowSubTextFg",
			"windowSubTextFgOver",
			"contactsStatusFg",
		} },
		{ Role::Icons, {
			"menuIconFg",
			"menuIconFgOver",
			"historyComposeIconFg",
			"dialogsMenuIconFg",
			"dialogsMenuIconFgOver",
		} },
		{ Role::Danger, {
			"attentionButtonFg",
			"attentionButtonFgOver",
			"boxTextFgError",
			"activeLineFgError",
		} },
		{ Role::ListBg, {
			"dialogsBg",
			"dialogsBgOver",
			"dialogsRippleBg",
		} },
		{ Role::ChatName, {
			"dialogsNameFg",
			"dialogsNameFgOver",
			"contactsNameFg",
		} },
		{ Role::ChatPreview, { "dialogsTextFg", "dialogsTextFgOver" } },
		{ Role::ChatDate, { "dialogsDateFg", "dialogsDateFgOver" } },
		{ Role::Draft, {
			"dialogsDraftFg",
			"dialogsDraftFgOver",
			"dialogsDraftFgActive",
		} },
		{ Role::Selection, { "dialogsBgActive", "dialogsRippleBgActive" } },
		{ Role::SelectionText, {
			"dialogsNameFgActive",
			"dialogsTextFgActive",
			"dialogsDateFgActive",
			"dialogsSentIconFgActive",
		} },
		{ Role::Unread, {
			"dialogsUnreadBg",
			"dialogsUnreadBgOver",
			"trayCounterBg",
		} },
		{ Role::UnreadMuted, {
			"dialogsUnreadBgMuted",
			"dialogsUnreadBgMutedOver",
			"trayCounterBgMute",
		} },
		{ Role::UnreadText, {
			"dialogsUnreadFg",
			"dialogsUnreadFgOver",
			"dialogsUnreadFgActive",
		} },
		{ Role::Online, { "dialogsOnlineBadgeFg", "contactsStatusFgOnline" } },
		{ Role::Header, { "topBarBg" } },
		{ Role::BarBg, {
			"historyComposeAreaBg",
			"historyPinnedBg",
			"historyReplyBg",
			"historyComposeButtonBg",
			"historyComposeButtonBgOver",
			"historyComposeButtonBgRipple",
		} },
		{ Role::InputText, { "historyComposeAreaFg" } },
		{ Role::Placeholder, { "placeholderFg", "placeholderFgActive" } },
		{ Role::InBg, { "msgInBg", "msgInBgSelected" } },
		{ Role::InText, { "historyTextInFg", "historyTextInFgSelected" } },
		{ Role::OutBg, { "msgOutBg", "msgOutBgSelected" } },
		{ Role::OutText, { "historyTextOutFg", "historyTextOutFgSelected" } },
		{ Role::Link, {
			"historyLinkInFg",
			"historyLinkInFgSelected",
			"historyLinkOutFg",
			"historyLinkOutFgSelected",
		} },
		{ Role::Time, { "msgInDateFg", "msgInDateFgSelected" } },
		{ Role::OutTime, { "msgOutDateFg", "msgOutDateFgSelected" } },
		{ Role::Checks, {
			"historyOutIconFg",
			"historyOutIconFgSelected",
			"dialogsSentIconFg",
		} },
		{ Role::InReply, { "msgInReplyBarColor", "msgInReplyBarSelColor" } },
		{ Role::OutReply, {
			"msgOutReplyBarColor",
			"msgOutReplyBarSelColor",
		} },
		{ Role::ServiceBg, { "msgServiceBg", "msgServiceBgSelected" } },
		{ Role::ServiceText, { "msgServiceFg" } },
	};
	return result;
}

[[nodiscard]] const Group &GroupFor(Role role) {
	const auto &groups = Groups();
	const auto i = ranges::find(groups, role, &Group::role);
	Assert(i != end(groups));
	return *i;
}

[[nodiscard]] int Index(const char *name) {
	return style::internal::GetPaletteIndex(QLatin1String(name));
}

[[nodiscard]] QColor At(const style::palette &palette, int index) {
	return palette.colorAtIndex(index)->c;
}

[[nodiscard]] QColor Shifted(QColor color, QColor was, QColor now) {
	const auto channel = [](int value, int from, int to) {
		return std::clamp(value + to - from, 0, 255);
	};
	return QColor(
		channel(color.red(), was.red(), now.red()),
		channel(color.green(), was.green(), now.green()),
		channel(color.blue(), was.blue(), now.blue()),
		color.alpha());
}

[[nodiscard]] QColor HueShifted(QColor color, QColor was, QColor now) {
	const auto own = color.toHsv();
	const auto from = was.toHsv();
	const auto to = now.toHsv();
	const auto ownHue = float64(own.hsvHueF());
	const auto fromHue = float64(from.hsvHueF());
	const auto toHue = float64(to.hsvHueF());
	if (own.hsvSaturationF() < kAccentMinSaturation
		|| ownHue < 0.
		|| fromHue < 0.
		|| toHue < 0.) {
		return color;
	}
	auto difference = std::abs(ownHue - fromHue);
	difference = std::min(difference, 1. - difference);
	if (difference > kAccentHueGate) {
		return color;
	}
	auto hue = ownHue + toHue - fromHue;
	hue -= std::floor(hue);
	const auto ratio = [](float64 a, float64 b) {
		return (b > 0.001) ? (a / b) : 1.;
	};
	const auto fraction = [](float a) {
		return float64(a);
	};
	const auto saturation = std::clamp(
		fraction(own.hsvSaturationF())
			* ratio(to.hsvSaturationF(), from.hsvSaturationF()),
		0.,
		1.);
	const auto value = std::clamp(
		fraction(own.valueF()) * ratio(to.valueF(), from.valueF()),
		0.,
		1.);
	return QColor::fromHsvF(hue, saturation, value, color.alphaF());
}

} // namespace

const std::vector<RoleInfo> &Roles() {
	using S = Section;
	static const auto result = std::vector<RoleInfo>{
		{ Role::Accent, S::General, "Accent", "Акцент" },
		{ Role::WindowBg, S::General, "Window background", "Фон окон и меню" },
		{ Role::TitleBar, S::General, "Window title", "Заголовок окна" },
		{ Role::Text, S::General, "Text", "Основной текст" },
		{ Role::SubText, S::General, "Secondary text", "Второстепенный текст" },
		{ Role::Icons, S::General, "Icons", "Значки" },
		{ Role::Danger, S::General, "Delete and errors", "Удаление и ошибки" },
		{ Role::ListBg, S::ChatList, "Background", "Фон списка" },
		{ Role::ChatName, S::ChatList, "Chat names", "Названия чатов" },
		{ Role::ChatPreview, S::ChatList, "Last message", "Последнее сообщение" },
		{ Role::ChatDate, S::ChatList, "Date", "Дата" },
		{ Role::Draft, S::ChatList, "Draft", "Черновик" },
		{ Role::Selection, S::ChatList, "Selected chat", "Выбранный чат" },
		{
			Role::SelectionText,
			S::ChatList,
			"Selected chat text",
			"Текст выбранного чата",
		},
		{ Role::Unread, S::ChatList, "Unread counter", "Счётчик непрочитанных" },
		{ Role::UnreadMuted, S::ChatList, "Muted counter", "Счётчик заглушённых" },
		{ Role::UnreadText, S::ChatList, "Counter digits", "Цифры в счётчике" },
		{ Role::Online, S::ChatList, "Online status", "Статус «в сети»" },
		{ Role::Header, S::Compose, "Chat header", "Шапка чата" },
		{ Role::BarBg, S::Compose, "Input area", "Поле ввода" },
		{ Role::InputText, S::Compose, "Input text", "Текст в поле ввода" },
		{ Role::Placeholder, S::Compose, "Placeholder", "Подсказка в поле" },
		{ Role::InBg, S::Messages, "Incoming background", "Фон входящих" },
		{ Role::InText, S::Messages, "Incoming text", "Текст входящих" },
		{ Role::OutBg, S::Messages, "Own background", "Фон своих" },
		{ Role::OutText, S::Messages, "Own text", "Текст своих" },
		{ Role::Link, S::Messages, "Links", "Ссылки" },
		{ Role::Time, S::Messages, "Incoming time", "Время входящих" },
		{ Role::OutTime, S::Messages, "Own time", "Время своих" },
		{ Role::Checks, S::Messages, "Read checks", "Галочки прочтения" },
		{ Role::InReply, S::Messages, "Incoming reply line", "Линия ответа во входящих" },
		{ Role::OutReply, S::Messages, "Own reply line", "Линия ответа в своих" },
		{ Role::ServiceBg, S::Messages, "Dates and service", "Плашки дат и событий" },
		{ Role::ServiceText, S::Messages, "Service text", "Текст на плашках" },
	};
	return result;
}

QString SectionTitle(Section section) {
	switch (section) {
	case Section::General: return Zengram::Tr("General", "Общие");
	case Section::ChatList: return Zengram::Tr("Chat list", "Список чатов");
	case Section::Compose: return Zengram::Tr(
		"Header and input",
		"Шапка и поле ввода");
	case Section::Messages: return Zengram::Tr("Messages", "Сообщения");
	}
	Unexpected("Section in Zengram::Palette::SectionTitle.");
}

QColor Read(const style::palette &palette, Role role) {
	return At(palette, Index(GroupFor(role).keys.front()));
}

void Apply(
		style::palette &result,
		const style::palette &base,
		const Edits &edits) {
	result = base;
	auto handled = base::flat_set<int>();
	for (const auto &group : Groups()) {
		for (const auto key : group.keys) {
			handled.emplace(Index(key));
		}
	}
	const auto accent = edits.find(Role::Accent);
	if (accent != end(edits)) {
		const auto was = Read(base, Role::Accent);
		const auto rows = style::main_palette::data();
		for (const auto &row : rows) {
			const auto index = style::internal::GetPaletteIndex(row.name);
			if (index < 0 || handled.contains(index)) {
				continue;
			}
			const auto color = At(base, index);
			const auto shifted = HueShifted(color, was, accent->second);
			if (shifted != color) {
				result.setColor(row.name, shifted);
			}
		}
	}
	for (const auto &[role, now] : edits) {
		const auto &group = GroupFor(role);
		const auto was = Read(base, role);
		for (const auto key : group.keys) {
			const auto color = At(base, Index(key));
			result.setColor(QLatin1String(key), Shifted(color, was, now));
		}
	}
}

QByteArray Content(const style::palette &palette) {
	auto result = QByteArray();
	const auto rows = style::main_palette::data();
	result.reserve(rows.size() * 32);
	for (const auto &row : rows) {
		const auto index = style::internal::GetPaletteIndex(row.name);
		Assert(index >= 0);
		result.append(row.name.data(), row.name.size());
		result.append(": ");
		result.append(
			Window::Theme::ColorHexString(palette.colorAtIndex(index)->c));
		result.append(";\n");
	}
	return result;
}

} // namespace Zengram::Palette
