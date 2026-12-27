/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Zengram::Look {

// What the theme editor sets beyond the palette. Kept in
// tdata/zengram_look.json and inside exported themes as zengram.json.
struct Values {
	int radiusLarge = -1; // Bubble corners in px at 100%, -1 for default.
	int radiusSmall = -1;
	bool allLeft = false; // Own messages on the left too.
	bool chatUserpics = true; // Userpics next to messages in groups.
	int gap = 0; // Extra px between messages at 100%.
	int userpicShape = 0; // UserpicShape.
	int counters = 0; // Counters.
	int glow = 100;
	int shadow = 0;
	int opacity = 100;
	bool tails = true;
	bool outline = false;
	int dim = 0;
	bool zenAnywhere = false;
	bool zenWater = true;
	bool zenWavesShown = false; // Instead of the horizon.
	int zenWaves = 100;
	bool zenRipples = true;
	bool zenMessageRing = false;
	bool zenGlow = true;
	bool zenSound = true;
	bool zenSurfacing = true;
	bool winterSnow = true;
	bool winterGarlands = true;
	bool runeTheme = false; // Saved from the rune theme by the editor.
	bool runeField = true;
	int runeFieldLight = 100;
	bool runeWave = true;
	bool runeBreathing = true;
	bool runeMessages = true;
	bool runeEvents = true;
	bool runeOpening = true;
	bool runeTyping = true;
	bool runeStatus = true;
	bool runeBadges = true;
	bool runeVoice = true;
	bool runeSeal = true;
	bool runeSound = true;

	friend inline bool operator==(const Values &, const Values &) = default;
};

enum class UserpicShape {
	Circle,
	Rounded,
	Square,
};
[[nodiscard]] UserpicShape CurrentUserpicShape();

enum class Counters {
	Number,
	Dot,
	Hidden,
};
[[nodiscard]] Counters CurrentCounters();

[[nodiscard]] const Values &Current();
void Set(const Values &values);
[[nodiscard]] rpl::producer<> Changes();

[[nodiscard]] QByteArray Serialize(const Values &values);
[[nodiscard]] std::optional<Values> Parse(const QByteArray &json);

enum class Zen {
	Water,
	Ripples,
	MessageRing,
	Glow,
	Sound,
	Surfacing,
};
[[nodiscard]] bool ZenWanted(bool zenTheme);
[[nodiscard]] bool ZenEffect(Zen effect);

// Rune theme only. While the awakening waits for an answer, Status and
// Badges stay in runes in any theme.
enum class Rune {
	Field,
	Wave,
	Breathing,
	Messages,
	Events,
	Opening,
	Typing,
	Status,
	Badges,
	Voice,
	Seal,
	Sound,
};
[[nodiscard]] bool RuneTheme();
[[nodiscard]] rpl::producer<bool> RuneThemeValue();
[[nodiscard]] bool RuneEffect(Rune effect);
void RefreshRuneTheme();

// While the theme and its look are being replaced one after another.
void HoldRuneTheme(bool hold);
void SetRuneAftermath(bool active);
[[nodiscard]] QString IncomingSound(); // Empty for the usual one.

// In any theme, from December to February.
[[nodiscard]] bool WinterSnow();
[[nodiscard]] bool WinterGarlands();

} // namespace Zengram::Look
