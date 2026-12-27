/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Zengram {

// How much a stranger looks like a spammer. Only what is really known goes
// here: nothing is guessed when Telegram did not tell something.
struct StrangerFacts {
	bool marked = false; // Telegram itself marked the account.
	bool hasLink = false; // Of the messages: any of them has it.
	bool forwarded = false;
	bool noPhoto = false;
	int commonGroups = 0;
	std::optional<int> accountMonths; // Exact, from Telegram.
	std::optional<int> nameChangedDays;
	std::optional<int> photoChangedDays;
};

enum class StrangerSign {
	Marked,
	Link,
	NewAccount,
	Forwarded,
	NoPhoto,
	NameChanged,
	PhotoChanged,
};

enum class StrangerVerdict {
	Calm,
	Suspicious,
	Spam,
};

struct StrangerOpinion {
	StrangerVerdict verdict = StrangerVerdict::Calm;
	std::vector<StrangerSign> signs; // The strongest first.
};

[[nodiscard]] StrangerOpinion JudgeStranger(const StrangerFacts &facts);

} // namespace Zengram
