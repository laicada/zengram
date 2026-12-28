/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_look.h"

#include "core/application.h"
#include "data/data_session.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"
#include "ui/cached_round_corners.h"
#include "ui/chat/chat_style.h"
#include "ui/unread_badge_paint.h"
#include "window/themes/window_theme.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Zengram::Look {
namespace {

struct State {
	bool loaded = false;
	Values values;
	rpl::event_stream<> changes;
	rpl::variable<bool> runeTheme;
	rpl::variable<bool> rainTheme;
	bool runeAftermath = false;
	bool marksHeld = false;
};

[[nodiscard]] State &Instance() {
	static auto result = State();
	return result;
}

[[nodiscard]] QString LookPath() {
	return cWorkingDir() + u"tdata/zengram_look.json"_q;
}

[[nodiscard]] QJsonObject ToJson(const Values &values) {
	auto result = QJsonObject();
	result.insert(u"radius_large"_q, values.radiusLarge);
	result.insert(u"radius_small"_q, values.radiusSmall);
	result.insert(u"all_left"_q, values.allLeft);
	result.insert(u"all_right"_q, values.allRight);
	result.insert(u"chat_userpics"_q, values.chatUserpics);
	result.insert(u"gap"_q, values.gap);
	result.insert(u"userpic_shape"_q, values.userpicShape);
	result.insert(u"counters"_q, values.counters);
	result.insert(u"glow"_q, values.glow);
	result.insert(u"shadow"_q, values.shadow);
	result.insert(u"opacity"_q, values.opacity);
	result.insert(u"tails"_q, values.tails);
	result.insert(u"outline"_q, values.outline);
	result.insert(u"dim"_q, values.dim);
	result.insert(u"zen_anywhere"_q, values.zenAnywhere);
	result.insert(u"zen_water"_q, values.zenWater);
	result.insert(u"zen_waves_shown"_q, values.zenWavesShown);
	result.insert(u"zen_waves"_q, values.zenWaves);
	result.insert(u"zen_ripples"_q, values.zenRipples);
	result.insert(u"zen_message_ring"_q, values.zenMessageRing);
	result.insert(u"zen_glow"_q, values.zenGlow);
	result.insert(u"zen_sound"_q, values.zenSound);
	result.insert(u"zen_surfacing"_q, values.zenSurfacing);
	result.insert(u"winter_snow"_q, values.winterSnow);
	result.insert(u"winter_garlands"_q, values.winterGarlands);
	result.insert(u"rune_theme"_q, values.runeTheme);
	result.insert(u"rune_field_light"_q, values.runeFieldLight);
	result.insert(u"rune_field"_q, values.runeField);
	result.insert(u"rune_wave"_q, values.runeWave);
	result.insert(u"rune_breathing"_q, values.runeBreathing);
	result.insert(u"rune_messages"_q, values.runeMessages);
	result.insert(u"rune_events"_q, values.runeEvents);
	result.insert(u"rune_opening"_q, values.runeOpening);
	result.insert(u"rune_typing"_q, values.runeTyping);
	result.insert(u"rune_status"_q, values.runeStatus);
	result.insert(u"rune_badges"_q, values.runeBadges);
	result.insert(u"rune_voice"_q, values.runeVoice);
	result.insert(u"rune_seal"_q, values.runeSeal);
	result.insert(u"rune_sound"_q, values.runeSound);
	result.insert(u"rain_theme"_q, values.rainTheme);
	result.insert(u"rain_bolt_chance"_q, values.rainBoltChance);
	result.insert(u"rain_hits"_q, values.rainHits);
	result.insert(u"rain_bolt"_q, values.rainBolt);
	result.insert(u"rain_born"_q, values.rainBorn);
	result.insert(u"rain_gust"_q, values.rainGust);
	result.insert(u"rain_wash"_q, values.rainWash);
	result.insert(u"rain_calm"_q, values.rainCalm);
	result.insert(u"rain_wave"_q, values.rainWave);
	result.insert(u"rain_listen"_q, values.rainListen);
	result.insert(u"rain_drops"_q, values.rainDrops);
	return result;
}

[[nodiscard]] Values FromJson(const QJsonObject &object) {
	auto result = Values();
	const auto number = [&](const char *key, int &field, int min, int max) {
		const auto value = object.value(QString::fromLatin1(key));
		if (value.isDouble()) {
			field = std::clamp(value.toInt(), min, max);
		}
	};
	const auto flag = [&](const char *key, bool &field) {
		const auto value = object.value(QString::fromLatin1(key));
		if (value.isBool()) {
			field = value.toBool();
		}
	};
	number("radius_large", result.radiusLarge, -1, 32);
	number("radius_small", result.radiusSmall, -1, 32);
	flag("all_left", result.allLeft);
	flag("all_right", result.allRight);
	if (result.allLeft && result.allRight) {
		result.allRight = false;
	}
	flag("chat_userpics", result.chatUserpics);
	number("gap", result.gap, 0, 24);
	number("userpic_shape", result.userpicShape, 0, 2);
	number("counters", result.counters, 0, 2);
	number("glow", result.glow, 0, 300);
	number("shadow", result.shadow, 0, 100);
	number("opacity", result.opacity, 30, 100);
	flag("tails", result.tails);
	flag("outline", result.outline);
	number("dim", result.dim, 0, 90);
	flag("zen_anywhere", result.zenAnywhere);
	flag("zen_water", result.zenWater);
	flag("zen_waves_shown", result.zenWavesShown);
	number("zen_waves", result.zenWaves, 0, 300);
	flag("zen_ripples", result.zenRipples);
	flag("zen_message_ring", result.zenMessageRing);
	flag("zen_glow", result.zenGlow);
	flag("zen_sound", result.zenSound);
	flag("zen_surfacing", result.zenSurfacing);
	flag("winter_snow", result.winterSnow);
	flag("winter_garlands", result.winterGarlands);
	flag("rune_theme", result.runeTheme);
	number("rune_field_light", result.runeFieldLight, 25, 300);
	flag("rune_field", result.runeField);
	flag("rune_wave", result.runeWave);
	flag("rune_breathing", result.runeBreathing);
	flag("rune_messages", result.runeMessages);
	flag("rune_events", result.runeEvents);
	flag("rune_opening", result.runeOpening);
	flag("rune_typing", result.runeTyping);
	flag("rune_status", result.runeStatus);
	flag("rune_badges", result.runeBadges);
	flag("rune_voice", result.runeVoice);
	flag("rune_seal", result.runeSeal);
	flag("rune_sound", result.runeSound);
	flag("rain_theme", result.rainTheme);
	number("rain_bolt_chance", result.rainBoltChance, 0, 100);
	flag("rain_hits", result.rainHits);
	flag("rain_bolt", result.rainBolt);
	flag("rain_born", result.rainBorn);
	flag("rain_gust", result.rainGust);
	flag("rain_wash", result.rainWash);
	flag("rain_calm", result.rainCalm);
	flag("rain_wave", result.rainWave);
	flag("rain_listen", result.rainListen);
	flag("rain_drops", result.rainDrops);
	return result;
}

[[nodiscard]] bool IsWinter(QDate date) {
	return (date.month() == 12) || (date.month() <= 2);
}

[[nodiscard]] State &Loaded() {
	auto &state = Instance();
	if (!state.loaded) {
		state.loaded = true;
		auto file = QFile(LookPath());
		if (file.open(QIODevice::ReadOnly)) {
			if (const auto parsed = Parse(file.readAll())) {
				state.values = *parsed;
			}
		}
	}
	return state;
}

void Save(const Values &values) {
	QDir().mkpath(cWorkingDir() + u"tdata"_q);
	auto file = QSaveFile(LookPath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(Serialize(values));
		file.commit();
	}
}

void RelayoutMessages() {
	if (!Core::IsAppLaunched()) {
		return;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->sessionExists()) {
			account->session().data().requestAllViewsResize();
		}
	}
}

} // namespace

UserpicShape CurrentUserpicShape() {
	return UserpicShape(Current().userpicShape);
}

Counters CurrentCounters() {
	return Counters(Current().counters);
}

const Values &Current() {
	return Loaded().values;
}

void Set(const Values &values) {
	auto &state = Loaded();
	if (state.values == values) {
		return;
	}
	const auto relayout = (state.values.allLeft != values.allLeft)
		|| (state.values.allRight != values.allRight)
		|| (state.values.chatUserpics != values.chatUserpics)
		|| (state.values.gap != values.gap);
	state.values = values;
	Save(values);
	Ui::ResetBubbleCornerMasks();
	Ui::SetZenEffects(ZenWanted(Window::Theme::IsZenTheme()));
	RefreshThemeMarks();
	Window::Theme::Background()->appliedEditedPalette();
	state.changes.fire({}); // Updates the wide chat layout first.
	if (relayout) {
		RelayoutMessages();
	}
}

rpl::producer<> Changes() {
	return Loaded().changes.events();
}

QByteArray Serialize(const Values &values) {
	return QJsonDocument(ToJson(values)).toJson(QJsonDocument::Indented);
}

std::optional<Values> Parse(const QByteArray &json) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(json, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return std::nullopt;
	}
	return FromJson(document.object());
}

bool ZenWanted(bool zenTheme) {
	return zenTheme || Current().zenAnywhere;
}

bool ZenEffect(Zen effect) {
	if (!Ui::ZenEffects()) {
		return false;
	}
	const auto &values = Current();
	switch (effect) {
	case Zen::Water: return values.zenWater && (values.zenWaves > 0);
	case Zen::Ripples: return values.zenRipples;
	case Zen::MessageRing: return values.zenMessageRing;
	case Zen::Glow: return values.zenGlow && (values.glow > 0);
	case Zen::Sound: return values.zenSound;
	case Zen::Surfacing: return values.zenSurfacing;
	}
	Unexpected("Effect in Zengram::Look::ZenEffect.");
}

bool RuneTheme() {
	return Instance().runeTheme.current();
}

rpl::producer<bool> RuneThemeValue() {
	return Instance().runeTheme.value();
}

void HoldThemeMarks(bool hold) {
	Instance().marksHeld = hold;
	if (!hold) {
		RefreshThemeMarks();
	}
}

void RefreshThemeMarks() {
	if (Instance().marksHeld) {
		return;
	}
	Instance().runeTheme = Window::Theme::IsRuneTheme();
	Instance().rainTheme = Window::Theme::IsRainTheme();
	Ui::SetRuneBadges(RuneEffect(Rune::Badges));
}

void SetRuneAftermath(bool active) {
	Instance().runeAftermath = active;
	Ui::SetRuneBadges(RuneEffect(Rune::Badges));
}

QString IncomingSound() {
	return RuneEffect(Rune::Sound)
		? u":/sounds/rune_bell.mp3"_q
		: ZenEffect(Zen::Sound)
		? u":/sounds/zen_incoming.mp3"_q
		: QString();
}

bool RuneEffect(Rune effect) {
	if (Instance().runeAftermath
		&& (effect == Rune::Status || effect == Rune::Badges)) {
		return true;
	}
	if (!RuneTheme()) {
		return false;
	}
	const auto &values = Current();
	switch (effect) {
	case Rune::Field: return values.runeField;
	case Rune::Wave: return values.runeWave;
	case Rune::Breathing: return values.runeBreathing;
	case Rune::Messages: return values.runeMessages;
	case Rune::Events: return values.runeEvents;
	case Rune::Opening: return values.runeOpening;
	case Rune::Typing: return values.runeTyping;
	case Rune::Status: return values.runeStatus;
	case Rune::Badges: return values.runeBadges;
	case Rune::Voice: return values.runeVoice;
	case Rune::Seal: return values.runeSeal;
	case Rune::Sound: return values.runeSound;
	}
	Unexpected("Effect in Zengram::Look::RuneEffect.");
}

bool RainTheme() {
	return Instance().rainTheme.current();
}

rpl::producer<bool> RainThemeValue() {
	return Instance().rainTheme.value();
}

bool RainEffect(Rain effect) {
	if (!RainTheme()) {
		return false;
	}
	const auto &values = Current();
	switch (effect) {
	case Rain::Hits: return values.rainHits;
	case Rain::Bolt: return values.rainBolt;
	case Rain::Born: return values.rainBorn;
	case Rain::Gust: return values.rainGust;
	case Rain::Wash: return values.rainWash;
	case Rain::Calm: return values.rainCalm;
	case Rain::Wave: return values.rainWave;
	case Rain::Listen: return values.rainListen;
	case Rain::Drops: return values.rainDrops;
	}
	Unexpected("Effect in Zengram::Look::RainEffect.");
}

bool WinterSnow() {
	return Current().winterSnow && IsWinter(QDate::currentDate());
}

bool WinterGarlands() {
	return Current().winterGarlands && IsWinter(QDate::currentDate());
}

} // namespace Zengram::Look
