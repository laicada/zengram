/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QString>

#include <optional>

namespace Zengram {

// The caption of each part of a split file ends with a service line:
//
//     zg0123456789abcdef 3/26 53687091200
//
// It is the code of the file, the number of the part, the count of the
// parts and the size of the whole file in bytes. The code is a separate word
// so that the server search finds all the parts by it. Parts are plain
// pieces of the file named "name.ext.001", "name.ext.002" and so on: 7-Zip
// opens them as they are. Never change this format after a release.
struct SplitPart {
	QString code;
	int index = 0; // From 1.
	int count = 0;
	int64_t total = 0;

	friend inline bool operator==(
		const SplitPart &,
		const SplitPart &) = default;
};

constexpr auto kSplitMaxParts = 999;

[[nodiscard]] QString GenerateSplitCode();
[[nodiscard]] int SplitPartsCount(int64_t total, int64_t partSize);

[[nodiscard]] QString SplitServiceLine(const SplitPart &part);
[[nodiscard]] std::optional<SplitPart> ParseSplitCaption(
	const QString &caption);

[[nodiscard]] QString SplitPartName(const QString &name, int index);
[[nodiscard]] QString SplitWholeName(const QString &partName, int index);

// The sizes come from other people, so check them before joining: all the
// parts but the last one have the same size.
[[nodiscard]] bool SplitSizesFit(const SplitPart &part, int64_t partSize);
[[nodiscard]] int64_t SplitPartSize(
	const SplitPart &part,
	int64_t partSize);

// Appends a part to the file that already has offset bytes. Anything after
// them is a trace of an interrupted copy and is dropped. A temporary part is
// removed when it is not needed anymore.
[[nodiscard]] bool AppendSplitPart(
	const QString &from,
	const QString &to,
	int64_t offset,
	int64_t size,
	bool temporary);

} // namespace Zengram
