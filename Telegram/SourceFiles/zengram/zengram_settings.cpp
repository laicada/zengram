/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_settings.h"

#include "lang/lang_instance.h"
#include "settings.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Zengram {
namespace {

struct OptionInfo {
	Option option;
	const char *key;
	bool byDefault;
};

constexpr auto kOptions = std::array{
	OptionInfo{ Option::GhostRead, "ghost_read", false },
	OptionInfo{ Option::GhostOnline, "ghost_online", false },
	OptionInfo{ Option::GhostTyping, "ghost_typing", false },
	OptionInfo{ Option::GhostStories, "ghost_stories", false },
	OptionInfo{ Option::KeepDeleted, "keep_deleted", false },
	OptionInfo{ Option::KeepEdits, "keep_edits", false },
};

struct State {
	bool loaded = false;
	base::flat_map<Option, std::unique_ptr<rpl::variable<bool>>> values;
};

[[nodiscard]] State &Instance() {
	static auto result = State();
	return result;
}

[[nodiscard]] QString SettingsPath() {
	return cWorkingDir() + u"tdata/zengram.json"_q;
}

void Load(State &state) {
	state.loaded = true;
	auto object = QJsonObject();
	auto file = QFile(SettingsPath());
	if (file.open(QIODevice::ReadOnly)) {
		object = QJsonDocument::fromJson(file.readAll()).object();
	}
	for (const auto &info : kOptions) {
		const auto key = QString::fromLatin1(info.key);
		const auto value = object.contains(key)
			? object.value(key).toBool(info.byDefault)
			: info.byDefault;
		state.values.emplace(
			info.option,
			std::make_unique<rpl::variable<bool>>(value));
	}
}

[[nodiscard]] rpl::variable<bool> &Value(Option option) {
	auto &state = Instance();
	if (!state.loaded) {
		Load(state);
	}
	const auto i = state.values.find(option);
	Assert(i != end(state.values));
	return *i->second;
}

void Save() {
	auto object = QJsonObject();
	for (const auto &info : kOptions) {
		object.insert(
			QString::fromLatin1(info.key),
			Value(info.option).current());
	}
	QDir().mkpath(cWorkingDir() + u"tdata"_q);
	auto file = QSaveFile(SettingsPath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
		file.commit();
	}
}

} // namespace

bool Enabled(Option option) {
	return Value(option).current();
}

void SetEnabled(Option option, bool enabled) {
	auto &value = Value(option);
	if (value.current() != enabled) {
		value = enabled;
		Save();
	}
}

rpl::producer<bool> EnabledValue(Option option) {
	return Value(option).value();
}

QString Tr(const char *english, const char *russian) {
	const auto id = Lang::GetInstance().id();
	return QString::fromUtf8(id.startsWith(u"ru"_q) ? russian : english);
}

} // namespace Zengram
