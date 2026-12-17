/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_settings.h"

#include "base/timer.h"
#include "core/application.h"
#include "lang/lang_instance.h"
#include "settings.h"
#include "window/main_window.h"
#include "window/window_controller.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

#ifdef Q_OS_WIN
#include <windows.h>
#endif // Q_OS_WIN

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
	OptionInfo{ Option::HideAds, "hide_ads", false },
	OptionInfo{ Option::WindowOnTop, "window_on_top", false },
};

constexpr auto kUsageTick = crl::time(60 * 1000);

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

struct Usage {
	QString day;
	rpl::variable<int> seconds = 0;
	std::unique_ptr<base::Timer> timer;
	rpl::lifetime lifetime;
};

[[nodiscard]] Usage &UsageInstance() {
	static auto result = Usage();
	return result;
}

[[nodiscard]] QString UsagePath() {
	return cWorkingDir() + u"tdata/zengram_usage.json"_q;
}

[[nodiscard]] QString Today() {
	return QDate::currentDate().toString(Qt::ISODate);
}

void LoadUsage(Usage &usage) {
	usage.day = Today();
	auto file = QFile(UsagePath());
	if (file.open(QIODevice::ReadOnly)) {
		const auto object = QJsonDocument::fromJson(file.readAll()).object();
		usage.seconds = object.value(usage.day).toInt();
	}
}

void SaveUsage(const Usage &usage) {
	auto object = QJsonObject();
	auto file = QFile(UsagePath());
	if (file.open(QIODevice::ReadOnly)) {
		object = QJsonDocument::fromJson(file.readAll()).object();
		file.close();
	}
	object.insert(usage.day, usage.seconds.current());

	// Keep the last 60 days.
	auto keys = object.keys();
	std::sort(keys.begin(), keys.end());
	while (keys.size() > 60) {
		object.remove(keys.front());
		keys.pop_front();
	}
	QDir().mkpath(cWorkingDir() + u"tdata"_q);
	auto save = QSaveFile(UsagePath());
	if (save.open(QIODevice::WriteOnly)) {
		save.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
		save.commit();
	}
}

[[nodiscard]] bool AppIsActive() {
	auto result = false;
	Core::App().enumerateWindows([&](not_null<Window::Controller*> window) {
		if (window->widget()->isActiveWindow()) {
			result = true;
		}
	});
	return result;
}

void UsageTick() {
	auto &usage = UsageInstance();
	const auto today = Today();
	if (usage.day != today) {
		usage.day = today;
		usage.seconds = 0;
	}
	if (AppIsActive()) {
		usage.seconds = usage.seconds.current() + int(kUsageTick / 1000);
		SaveUsage(usage);
	}
}

void ApplyWindowOnTop(bool enabled) {
	Core::App().enumerateWindows([&](not_null<Window::Controller*> window) {
		const auto widget = window->widget();
#ifdef Q_OS_WIN
		// Changing Qt window flags recreates the native window, which the
		// custom title bar code doesn't expect: set the z-order directly.
		SetWindowPos(
			reinterpret_cast<HWND>(widget->winId()),
			enabled ? HWND_TOPMOST : HWND_NOTOPMOST,
			0,
			0,
			0,
			0,
			SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else // Q_OS_WIN
		const auto has = (widget->windowFlags() & Qt::WindowStaysOnTopHint);
		if (bool(has) == enabled) {
			return;
		}
		const auto visible = widget->isVisible();
		widget->setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
		if (visible) {
			widget->show();
		}
#endif // Q_OS_WIN
	});
}

} // namespace

void StartApp() {
	auto &usage = UsageInstance();
	if (usage.timer) {
		return;
	}
	LoadUsage(usage);
	usage.timer = std::make_unique<base::Timer>(UsageTick);
	usage.timer->callEach(kUsageTick);

	EnabledValue(
		Option::WindowOnTop
	) | rpl::on_next(ApplyWindowOnTop, usage.lifetime);
}

rpl::producer<int> UsageTodayValue() {
	return UsageInstance().seconds.value();
}

QString FormatUsage(int seconds) {
	const auto minutes = seconds / 60;
	const auto hours = minutes / 60;
	return hours
		? Tr("%1 h %2 min", "%1 ч %2 мин").arg(hours).arg(minutes % 60)
		: Tr("%1 min", "%1 мин").arg(minutes);
}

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
