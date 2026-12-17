/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_send.h"

#include "base/call_delayed.h"
#include "core/application.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "ui/layers/show.h"
#include "ui/text/text_utilities.h"
#include "ui/toast/toast.h"
#include "window/window_controller.h"
#include "zengram/zengram_settings.h"

namespace Zengram {
namespace {

constexpr auto kUndoDelay = crl::time(5000);

struct Pending {
	uint64 randomId = 0;
	base::weak_ptr<Main::Session> session;
	Fn<void()> send;
};

struct State {
	std::vector<Pending> pending;
	base::flat_set<uint64> delayed;
	base::weak_ptr<Ui::Toast::Instance> toast;
};

[[nodiscard]] State &Instance() {
	static auto result = State();
	return result;
}

void Fire(uint64 randomId) {
	auto &state = Instance();
	const auto i = ranges::find(state.pending, randomId, &Pending::randomId);
	if (i == end(state.pending)) {
		return;
	}
	auto pending = std::move(*i);
	state.pending.erase(i);
	if (pending.session) {
		pending.send();
	}
}

void CancelAll() {
	auto &state = Instance();
	auto list = base::take(state.pending);
	for (const auto &pending : list) {
		const auto session = pending.session.get();
		if (!session) {
			continue;
		}
		const auto owner = &session->data();
		const auto id = owner->messageIdByRandomId(pending.randomId);
		if (const auto item = id ? owner->message(id) : nullptr) {
			item->destroy();
		}
	}
	if (const auto toast = state.toast.get()) {
		toast->hideAnimated();
	}
}

void ShowUndoToast() {
	const auto window = Core::App().activePrimaryWindow();
	if (!window) {
		return;
	}
	auto &state = Instance();
	if (const auto toast = state.toast.get()) {
		toast->hideAnimated();
	}
	auto text = TextWithEntities{
		Tr("Sending in 5 seconds. ", "Отправка через 5 секунд. "),
	}.append(Ui::Text::Link(Tr("Undo", "Отменить")));
	state.toast = window->uiShow()->showToast({
		.text = std::move(text),
		.filter = [](const ClickHandlerPtr &, Qt::MouseButton) {
			CancelAll();
			return false;
		},
		.duration = kUndoDelay,
	});
}

} // namespace

bool DelaySend(
		not_null<History*> history,
		uint64 randomId,
		Fn<void()> send) {
	auto &state = Instance();
	if (!Enabled(Option::UndoSend)
		|| !randomId
		|| !state.delayed.emplace(randomId).second) {
		return false;
	}
	const auto session = &history->session();
	state.pending.push_back({
		.randomId = randomId,
		.session = base::make_weak(session),
		.send = std::move(send),
	});
	base::call_delayed(kUndoDelay, session, [=] {
		Fire(randomId);
	});
	ShowUndoToast();
	return true;
}

} // namespace Zengram
