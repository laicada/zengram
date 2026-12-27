/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_split_codec.h"

#include <QtCore/QFile>
#include <QtCore/QRandomGenerator>
#include <QtCore/QStringList>

#include <algorithm>

namespace Zengram {
namespace {

constexpr auto kPrefixLength = 2; // "zg"
constexpr auto kHexLength = 16;
constexpr auto kCopyChunk = int64_t(4 * 1024 * 1024);
constexpr auto kCodeLength = kPrefixLength + kHexLength;

[[nodiscard]] bool IsCode(const QString &word) {
	if (word.size() != kCodeLength || !word.startsWith(QLatin1String("zg"))) {
		return false;
	}
	for (auto i = kPrefixLength; i != kCodeLength; ++i) {
		const auto ch = word[i].unicode();
		if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
			return false;
		}
	}
	return true;
}

[[nodiscard]] QString Suffix(int index) {
	return QString(".%1").arg(index, 3, 10, QChar('0'));
}

// Only plain digits, unlike QString::toLongLong().
[[nodiscard]] int64_t ParseNumber(const QString &text) {
	if (text.isEmpty() || text.size() > 18) {
		return 0;
	}
	auto result = int64_t();
	for (const auto ch : text) {
		if (ch.unicode() < '0' || ch.unicode() > '9') {
			return 0;
		}
		result = result * 10 + (ch.unicode() - '0');
	}
	return result;
}

} // namespace

QString GenerateSplitCode() {
	const auto value = QRandomGenerator::system()->generate64();
	return QString("zg%1").arg(value, kHexLength, 16, QChar('0'));
}

int SplitPartsCount(int64_t total, int64_t partSize) {
	return int((total + partSize - 1) / partSize);
}

QString SplitServiceLine(const SplitPart &part) {
	return QString("%1 %2/%3 %4"
	).arg(part.code
	).arg(part.index
	).arg(part.count
	).arg(qint64(part.total));
}

std::optional<SplitPart> ParseSplitCaption(const QString &caption) {
	const auto line = caption.mid(caption.lastIndexOf(QChar('\n')) + 1);
	if (!line.startsWith(QLatin1String("zg"))) {
		return std::nullopt;
	}
	const auto words = line.split(QChar(' '));
	if (words.size() != 3 || !IsCode(words[0])) {
		return std::nullopt;
	}
	const auto numbers = words[1].split(QChar('/'));
	if (numbers.size() != 2) {
		return std::nullopt;
	}
	const auto index = ParseNumber(numbers[0]);
	const auto count = ParseNumber(numbers[1]);
	const auto total = ParseNumber(words[2]);
	if (count < 2
		|| count > kSplitMaxParts
		|| index < 1
		|| index > count
		|| total < count) {
		return std::nullopt;
	}
	return SplitPart{
		.code = words[0],
		.index = int(index),
		.count = int(count),
		.total = total,
	};
}

QString SplitPartName(const QString &name, int index) {
	return name + Suffix(index);
}

QString SplitWholeName(const QString &partName, int index) {
	const auto suffix = Suffix(index);
	return partName.endsWith(suffix)
		? partName.left(partName.size() - suffix.size())
		: partName;
}

bool SplitSizesFit(const SplitPart &part, int64_t partSize) {
	return (partSize > 0)
		&& (part.total > (part.count - 1) * partSize)
		&& (part.total <= part.count * partSize);
}

int64_t SplitPartSize(const SplitPart &part, int64_t partSize) {
	return (part.index < part.count)
		? partSize
		: (part.total - (part.count - 1) * partSize);
}

bool AppendSplitPart(
		const QString &from,
		const QString &to,
		int64_t offset,
		int64_t size,
		bool temporary) {
	auto input = QFile(from);
	if (!input.open(QIODevice::ReadOnly) || input.size() != size) {
		return false;
	}
	if (!offset && temporary) {
		input.close();
		QFile::remove(to);
		if (QFile::rename(from, to)) {
			return true;
		} else if (!input.open(QIODevice::ReadOnly)) {
			return false;
		}
	}
	auto output = QFile(to);
	if (!output.open(QIODevice::ReadWrite)
		|| (output.size() < offset)
		|| !output.resize(offset)
		|| !output.seek(offset)) {
		return false;
	}
	auto left = size;
	while (left > 0) {
		const auto bytes = input.read(std::min(left, kCopyChunk));
		if (bytes.isEmpty() || output.write(bytes) != bytes.size()) {
			return false;
		}
		left -= bytes.size();
	}
	if (!output.flush()) {
		return false;
	}
	output.close();
	input.close();
	if (temporary) {
		QFile::remove(from);
	}
	return true;
}

} // namespace Zengram
