/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_stranger_signs.h"

namespace Zengram {
namespace {

constexpr auto kNewAccountMonths = 3;
constexpr auto kRecentChangeDays = 7;
constexpr auto kSuspiciousFrom = 2;
constexpr auto kSpamFrom = 3;

} // namespace

StrangerOpinion JudgeStranger(const StrangerFacts &facts) {
	auto result = StrangerOpinion();
	auto score = 0;
	const auto add = [&](bool found, StrangerSign sign, int weight) {
		if (found) {
			result.signs.push_back(sign);
			score += weight;
		}
	};
	add(facts.marked, StrangerSign::Marked, kSpamFrom + 1);
	add(facts.hasLink, StrangerSign::Link, 2);
	add(
		facts.accountMonths && *facts.accountMonths < kNewAccountMonths,
		StrangerSign::NewAccount,
		2);
	add(facts.forwarded, StrangerSign::Forwarded, 1);
	add(facts.noPhoto, StrangerSign::NoPhoto, 1);
	add(
		facts.nameChangedDays && *facts.nameChangedDays < kRecentChangeDays,
		StrangerSign::NameChanged,
		1);
	add(
		facts.photoChangedDays && *facts.photoChangedDays < kRecentChangeDays,
		StrangerSign::PhotoChanged,
		1);
	if (facts.commonGroups > 0) {
		// Spammers also find people in groups, so it is a weak excuse.
		--score;
	}
	result.verdict = (score >= kSpamFrom)
		? StrangerVerdict::Spam
		: (score >= kSuspiciousFrom)
		? StrangerVerdict::Suspicious
		: StrangerVerdict::Calm;
	return result;
}

} // namespace Zengram
