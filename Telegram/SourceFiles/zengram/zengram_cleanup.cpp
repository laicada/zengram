/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_cleanup.h"

#include "apiwrap.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "boxes/peer_list_box.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
#include "data/data_download_manager.h"
#include "data/data_drafts.h"
#include "data/data_folder.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "main/session/session_show.h"
#include "mtproto/sender.h"
#include "settings/sections/settings_local_storage.h"
#include "settings/settings_common.h"
#include "storage/cache/storage_cache_database.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_separate_id.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_history.h"
#include "zengram/zengram_peers.h"
#include "zengram/zengram_settings.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

namespace Zengram {
namespace {

constexpr auto kPeriods = std::array{ 1, 3, 6, 12 }; // Months.
constexpr auto kDefaultPeriod = 6;
constexpr auto kScanAtOnce = 4;
constexpr auto kScanStalled = 20 * crl::time(1000);
constexpr auto kReloadDelay = 3 * crl::time(1000);
constexpr auto kRefreshDelay = crl::time(200);
constexpr auto kRemoveDelay = crl::time(400);
constexpr auto kRemoveTimeout = 60 * crl::time(1000);

enum class Tab {
	Dead,
	Unread,
	Files,
};

[[nodiscard]] QString PeriodText(int months) {
	return (months >= 12)
		? tr::lng_years(tr::now, lt_count, months / 12)
		: tr::lng_months(tr::now, lt_count, months);
}

[[nodiscard]] TimeId PeriodBorder(int months) {
	return base::unixtime::serialize(
		QDateTime::currentDateTime().addMonths(-months));
}

[[nodiscard]] QString SilenceText(TimeId since) {
	const auto days = base::unixtime::parse(since).date().daysTo(
		QDate::currentDate());
	return (days >= 365)
		? tr::lng_years(tr::now, lt_count, days / 365)
		: (days >= 30)
		? tr::lng_months(tr::now, lt_count, days / 30)
		: tr::lng_days(tr::now, lt_count, std::max(days, qint64(1)));
}

[[nodiscard]] QString KindText(not_null<PeerData*> peer) {
	const auto user = peer->asUser();
	return (user && user->isInaccessible())
		? Tr("deleted account", "удалённый аккаунт")
		: (user && user->isBot())
		? Tr("bot", "бот")
		: user
		? Tr("private chat", "личный чат")
		: peer->isBroadcast()
		? Tr("channel", "канал")
		: Tr("group", "группа");
}

// When something last happened in the chat. Nothing if it is not known yet.
[[nodiscard]] std::optional<TimeId> LastActivity(
		not_null<History*> history) {
	if (!history->lastMessageKnown()) {
		return std::nullopt;
	}
	const auto last = history->lastMessage();
	auto result = std::max({
		history->chatListTimeId(),
		history->topMessageHintDate(), // Known, but not loaded yet.
		last ? last->date() : TimeId(),
	});
	if (const auto draft = history->cloudDraft(MsgId(), PeerId())) {
		if (!Data::DraftIsNull(draft)) {
			result = std::max(result, draft->date);
		}
	}
	if (const auto channel = history->peer->asChannel()) {
		// An old channel could have been joined just now.
		result = std::max({ result, channel->inviteDate, channel->date });
	}
	return result;
}

[[nodiscard]] bool CanBeOffered(not_null<History*> history);

// Removes chats one by one, so that the server doesn't ask to wait. Goes on
// after the box is closed.
class Remover final {
public:
	struct Task {
		PeerId peer = 0;
		TimeId activity = 0; // Keep the chat if it is active since then.
		MsgId readTill = 0; // Keep the channel if it was read since then.
	};

	explicit Remover(not_null<Main::Session*> session);

	void add(
		std::vector<Task> tasks,
		base::weak_ptr<Window::SessionController> controller);

	[[nodiscard]] bool removing(PeerId peer) const;
	[[nodiscard]] rpl::producer<> changes() const;

private:
	void next();
	void remove(not_null<PeerData*> peer);
	void finished(PeerId peer, bool success);
	void stop();
	void report(bool stopped);

	const not_null<Main::Session*> _session;
	std::vector<Task> _queue;
	PeerId _active = 0;
	base::weak_ptr<Window::SessionController> _controller;
	int _removed = 0;
	int _failed = 0;
	int _kept = 0;
	base::Timer _nextTimer;
	base::Timer _timeoutTimer;
	rpl::event_stream<> _changes;

};

Remover::Remover(not_null<Main::Session*> session)
: _session(session)
, _nextTimer([=] { next(); })
, _timeoutTimer([=] { stop(); }) {
}

void Remover::add(
		std::vector<Task> tasks,
		base::weak_ptr<Window::SessionController> controller) {
	_controller = std::move(controller);
	for (const auto &task : tasks) {
		if (!removing(task.peer)) {
			_queue.push_back(task);
		}
	}
	_changes.fire({});
	if (!_active && !_nextTimer.isActive()) {
		next();
	}
}

bool Remover::removing(PeerId peer) const {
	return (_active == peer) || ranges::contains(_queue, peer, &Task::peer);
}

rpl::producer<> Remover::changes() const {
	return _changes.events();
}

void Remover::next() {
	while (!_active) {
		if (_queue.empty()) {
			report(false);
			return;
		}
		const auto task = _queue.front();
		_queue.erase(begin(_queue));

		const auto peer = _session->data().peerLoaded(task.peer);
		const auto history = peer
			? _session->data().historyLoaded(peer)
			: nullptr;
		if (!history || !history->inChatList()) {
			// Already removed from somewhere else.
			continue;
		}
		// The queue may take minutes and the chat could have changed.
		const auto activity = LastActivity(history);
		const auto keep = !CanBeOffered(history)
			|| (task.activity && (!activity || *activity > task.activity))
			|| (task.readTill
				&& (history->inboxReadTillId() != task.readTill
					|| !history->unreadCount()));
		if (keep) {
			++_kept;
			_changes.fire({});
			continue;
		}
		_active = task.peer;
		remove(peer);
		return; // finished() continues after a delay.
	}
}

void Remover::remove(not_null<PeerData*> peer) {
	const auto id = peer->id;
	Core::App().closeChatFromWindows(peer);
	const auto channel = peer->asChannel();
	if (!channel || !channel->amIn()) {
		_session->api().deleteConversation(peer, false);
		finished(id, true);
		return;
	}
	// If the server asks to wait, the request is repeated later by itself
	// without calling fail(), so a long silence means that it's time to stop.
	_timeoutTimer.callOnce(kRemoveTimeout);
	channel->ptsSetWaitingForShortPoll(-1);
	const auto weak = base::make_weak(_session);
	_session->api().leaveChannel(channel, [=] {
		if (!weak) {
			return;
		}
		_session->data().deleteConversationLocally(channel);
		finished(id, true);
	}, [=](const MTP::Error &) {
		if (weak) {
			finished(id, false);
		}
	});
}

void Remover::finished(PeerId peer, bool success) {
	if (_active != peer) {
		return; // The answer came after a timeout.
	}
	_active = 0;
	_timeoutTimer.cancel();
	++(success ? _removed : _failed);
	_changes.fire({});
	_nextTimer.callOnce(kRemoveDelay);
}

void Remover::stop() {
	_timeoutTimer.cancel();
	_failed += int(_queue.size()) + (_active ? 1 : 0);
	_active = 0;
	_queue.clear();
	report(true);
	_changes.fire({});
}

void Remover::report(bool stopped) {
	const auto removed = base::take(_removed);
	const auto failed = base::take(_failed);
	const auto kept = base::take(_kept);
	const auto strong = _controller.get();
	if (!strong || (!removed && !failed && !kept)) {
		return;
	}
	auto text = Tr("Chats removed: %1.", "Убрано чатов: %1.").arg(removed);
	if (kept) {
		text += ' ' + Tr(
			"Kept, as they are in use again: %1.",
			"Оставлено, в них что-то изменилось: %1.").arg(kept);
	}
	if (stopped) {
		text += ' ' + Tr(
			"Telegram doesn't answer, not removed yet: %1. Try again later.",
			"Telegram не отвечает, пока не убрано: %1. Повторите позже."
		).arg(failed);
	} else if (failed) {
		text += ' ' + Tr(
			"Could not remove: %1.",
			"Не удалось убрать: %1.").arg(failed);
	}
	strong->showToast(text);
}

[[nodiscard]] not_null<Remover*> RemoverFor(
		not_null<Main::Session*> session) {
	static auto Map = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Remover>>();
	const auto i = Map.find(session);
	if (i != end(Map)) {
		return i->second.get();
	}
	session->lifetime().add([=] {
		Map.remove(session);
	});
	return Map.emplace(
		session,
		std::make_unique<Remover>(session)).first->second.get();
}

// Pinned chats, own groups and channels and service chats are never offered.
[[nodiscard]] bool CanBeOffered(not_null<History*> history) {
	const auto peer = history->peer;
	const auto session = &history->session();
	const auto pinned = [&] {
		return history->isPinnedDialog(FilterId())
			|| ranges::any_of(
				session->data().chatsFilters().list(),
				[&](const Data::ChatFilter &filter) {
					return history->isPinnedDialog(filter.id());
				});
	};
	if (history->useTopPromotion()
		|| pinned()
		|| IsLocallyPinned(session, peer->id)
		|| peer->isSelf()
		|| peer->isRepliesChat()
		|| peer->isVerifyCodes()
		|| peer->isNotificationsUser()
		|| peer->isServiceUser()
		|| peer->isMonoforum()
		|| RemoverFor(session)->removing(peer->id)) {
		return false;
	} else if (const auto chat = peer->asChat()) {
		return chat->isDeactivated()
			|| (!chat->amCreator() && !chat->hasAdminRights());
	} else if (const auto channel = peer->asChannel()) {
		return !channel->isCommunity()
			&& !channel->amCreator()
			&& !channel->hasAdminRights();
	}
	return true;
}

struct Entry {
	not_null<PeerData*> peer;
	int64 order = 0; // Smaller goes first.
	TimeId activity = 0;
	MsgId readTill = 0;
	int64 size = 0;
	std::vector<GlobalMsgId> files;
	QString status;
};

class Row final : public PeerListRow {
public:
	explicit Row(Entry &&entry)
	: PeerListRow(entry.peer)
	, _entry(std::move(entry)) {
		setCustomStatus(_entry.status);
	}

	void update(Entry &&entry) {
		_entry = std::move(entry);
		setCustomStatus(_entry.status);
	}
	[[nodiscard]] const Entry &entry() const {
		return _entry;
	}

private:
	Entry _entry;

};

class ListController final : public PeerListController {
public:
	explicit ListController(
		not_null<Window::SessionController*> window)
	: _window(window) {
	}

	Main::Session &session() const override {
		return _window->session();
	}
	void prepare() override {
	}
	void rowClicked(not_null<PeerListRow*> row) override {
		delegate()->peerListSetRowChecked(row, !row->checked());
		_checkedChanges.fire({});
	}
	base::unique_qptr<Ui::PopupMenu> rowContextMenu(
			QWidget *parent,
			not_null<PeerListRow*> row) override {
		const auto window = _window;
		const auto peer = row->peer();
		auto result = base::make_unique_q<Ui::PopupMenu>(
			parent,
			st::popupMenuWithIcons);
		result->addAction(
			Tr("Open in a new window", "Открыть в отдельном окне"),
			[=] { window->showInNewWindow(peer); },
			&st::menuIconNewWindow);
		return result;
	}

	void apply(std::vector<Entry> &&entries) {
		ranges::stable_sort(entries, ranges::less(), &Entry::order);
		if (updateInPlace(entries)) {
			return;
		}
		auto ids = base::flat_set<PeerListRowId>();
		for (const auto &entry : entries) {
			ids.emplace(entry.peer->id.value);
		}
		for (auto i = delegate()->peerListFullRowsCount(); i != 0;) {
			const auto row = delegate()->peerListRowAt(--i);
			if (!ids.contains(row->id())) {
				delegate()->peerListRemoveRow(row);
			}
		}
		for (auto &entry : entries) {
			const auto id = entry.peer->id.value;
			if (const auto row = delegate()->peerListFindRow(id)) {
				static_cast<Row*>(row)->update(std::move(entry));
				delegate()->peerListUpdateRow(row);
			} else {
				delegate()->peerListAppendRow(
					std::make_unique<Row>(std::move(entry)));
			}
		}
		delegate()->peerListSortRows([](
				const PeerListRow &a,
				const PeerListRow &b) {
			return static_cast<const Row&>(a).entry().order
				< static_cast<const Row&>(b).entry().order;
		});
		delegate()->peerListRefreshRows();
		_checkedChanges.fire({});
	}

	[[nodiscard]] int count() {
		return delegate()->peerListFullRowsCount();
	}
	[[nodiscard]] std::vector<not_null<Row*>> checked() {
		auto result = std::vector<not_null<Row*>>();
		for (auto i = 0, till = count(); i != till; ++i) {
			const auto row = delegate()->peerListRowAt(i);
			if (row->checked()) {
				result.push_back(static_cast<Row*>(row.get()));
			}
		}
		return result;
	}
	void checkAll(bool checked) {
		for (auto i = 0, till = count(); i != till; ++i) {
			const auto row = delegate()->peerListRowAt(i);
			if (row->checked() != checked) {
				delegate()->peerListSetRowChecked(row, checked);
			}
		}
		_checkedChanges.fire({});
	}
	[[nodiscard]] rpl::producer<> checkedChanges() const {
		return _checkedChanges.events();
	}

private:
	// Moving rows loses a click that is in progress, so don't do it when the
	// rows are the same.
	[[nodiscard]] bool updateInPlace(std::vector<Entry> &entries) {
		if (count() != int(entries.size())) {
			return false;
		}
		for (auto i = 0, till = count(); i != till; ++i) {
			const auto id = delegate()->peerListRowAt(i)->id();
			if (id != entries[i].peer->id.value) {
				return false;
			}
		}
		for (auto i = 0, till = count(); i != till; ++i) {
			const auto row = delegate()->peerListRowAt(i);
			static_cast<Row*>(row.get())->update(std::move(entries[i]));
			delegate()->peerListUpdateRow(row);
		}
		_checkedChanges.fire({});
		return true;
	}

	const not_null<Window::SessionController*> _window;
	rpl::event_stream<> _checkedChanges;

};

class Cleanup final {
public:
	Cleanup(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller);

private:
	struct Scanned {
		MsgId readTill = 0;
		TimeId since = 0; // Zero if there is nothing to show.
		bool failed = false;
	};

	void setupTop();
	void setupList();
	void switchTab(Tab tab);
	void choosePeriod();

	void refresh();
	void refreshDelayed();
	void refreshButtonsQueued();
	void refreshButtons();

	[[nodiscard]] bool loadChats();
	template <typename Callback>
	void enumerateChats(Callback &&callback) const;
	[[nodiscard]] std::vector<Entry> collectDead() const;
	[[nodiscard]] std::optional<std::vector<Entry>> collectUnread();
	[[nodiscard]] std::optional<std::vector<Entry>> collectFiles();
	void scan(not_null<History*> history);
	void scanned(PeerId peer, Scanned result);

	void removeChecked();
	void removeChats(const std::vector<not_null<Row*>> &rows);
	void removeFiles(const std::vector<not_null<Row*>> &rows);

	const not_null<Ui::GenericBox*> _box;
	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;
	const not_null<Remover*> _remover;
	ListController _list;
	PeerListContentDelegateShow _delegate;

	Tab _tab = Tab::Dead;
	std::array<rpl::variable<int>, 2> _periods;
	rpl::variable<QString> _periodTitle;
	rpl::variable<QString> _periodLabel;
	rpl::variable<QString> _status;
	rpl::variable<QString> _about;
	Ui::SlideWrap<Ui::VerticalLayout> *_periodWrap = nullptr;
	Ui::SlideWrap<Ui::VerticalLayout> *_cacheWrap = nullptr;
	base::unique_qptr<Ui::PopupMenu> _menu;

	MTP::Sender _api;
	base::flat_map<PeerId, Scanned> _scanned;
	base::flat_set<PeerId> _scanning;
	bool _scanStopped = false;
	bool _scanFailed = false; // Some channels could not be checked.
	bool _filesResolved = false;

	bool _buttonsQueued = false;
	std::optional<std::pair<QString, int>> _buttons; // What is shown.
	base::Timer _refreshTimer;
	base::Timer _reloadTimer;
	base::Timer _scanTimer;
	rpl::lifetime _lifetime;

};

Cleanup::Cleanup(
	not_null<Ui::GenericBox*> box,
	not_null<Window::SessionController*> controller)
: _box(box)
, _controller(controller)
, _session(&controller->session())
, _remover(RemoverFor(_session))
, _list(controller)
, _delegate(controller->uiShow())
, _api(&_session->mtp())
, _refreshTimer([=] { refresh(); })
, _reloadTimer([=] { refresh(); })
, _scanTimer([=] {
	_scanStopped = true;
	refresh();
}) {
	for (auto &period : _periods) {
		period = kDefaultPeriod;
	}

	_box->setTitle(rpl::single(Tr("Cleanup", "Уборка")));
	_box->setWidth(st::boxWideWidth);
	_box->setMinHeight(st::boxMaxListHeight);
	_box->setMaxHeight(st::boxMaxListHeight);
	setupTop();
	setupList();

	auto &downloads = Core::App().downloadManager();
	downloads.loadedResolveDone() | rpl::on_next([=] {
		_filesResolved = true;
		refreshDelayed();
	}, _lifetime);
	rpl::merge(
		_session->data().chatsListChanges() | rpl::to_empty,
		_session->data().chatsListLoadedEvents() | rpl::to_empty,
		downloads.loadedAdded() | rpl::to_empty,
		downloads.loadedRemoved() | rpl::to_empty,
		_remover->changes()
	) | rpl::on_next([=] {
		refreshDelayed();
	}, _lifetime);

	switchTab(Tab::Dead);
	refreshButtons();
}

void Cleanup::setupTop() {
	const auto top = _box->setPinnedToTopContent(
		object_ptr<Ui::VerticalLayout>(_box));

	const auto tabs = top->add(
		object_ptr<Ui::SettingsSlider>(top, st::settingsSlider),
		st::boxRowPadding);
	tabs->setSections(std::vector<QString>{
		Tr("Silent", "Затихли"),
		Tr("Unread", "Не читаю"),
		Tr("Files", "Файлы"),
	});
	tabs->setActiveSectionFast(0);
	tabs->sectionActivated() | rpl::on_next([=](int index) {
		switchTab(Tab(index));
	}, tabs->lifetime());
	Ui::AddSkip(top);

	_periodWrap = top->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
		top,
		object_ptr<Ui::VerticalLayout>(top)));
	::Settings::AddButtonWithLabel(
		_periodWrap->entity(),
		_periodTitle.value(),
		_periodLabel.value(),
		st::settingsButtonNoIcon
	)->setClickedCallback([=] {
		choosePeriod();
	});

	_cacheWrap = top->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
		top,
		object_ptr<Ui::VerticalLayout>(top)));
	::Settings::AddButtonWithLabel(
		_cacheWrap->entity(),
		rpl::single(Tr("Cache of all chats", "Кэш всех чатов")),
		rpl::combine(
			_session->data().cache().statsOnMain(),
			_session->data().cacheBigFile().statsOnMain()
		) | rpl::map([](
				const auto &small,
				const auto &big) {
			return Ui::FormatSizeText(
				small.full.totalSize + big.full.totalSize);
		}),
		st::settingsButtonNoIcon
	)->setClickedCallback([=] {
		const auto controller = _controller;
		controller->hideLayer();
		controller->showSettings(::Settings::LocalStorageId());
	});

	top->add(
		object_ptr<Ui::FlatLabel>(
			top,
			_status.value(),
			st::boxDividerLabel),
		st::boxRowPadding);
	Ui::AddSkip(top);
}

void Cleanup::setupList() {
	const auto content = _box->addRow(
		object_ptr<PeerListContent>(_box, &_list),
		style::margins());
	_delegate.setContent(content);
	_list.setDelegate(&_delegate);
	_list.checkedChanges() | rpl::on_next([=] {
		refreshButtonsQueued();
	}, _lifetime);

	Ui::AddDividerText(_box->verticalLayout(), _about.value());
}

void Cleanup::switchTab(Tab tab) {
	_tab = tab;
	_list.apply({});
	_periodWrap->toggle(tab != Tab::Files, anim::type::instant);
	_cacheWrap->toggle(tab == Tab::Files, anim::type::instant);
	if (tab == Tab::Unread) {
		_scanStopped = false;
		for (auto i = begin(_scanned); i != end(_scanned);) {
			i = i->second.failed ? _scanned.erase(i) : (i + 1);
		}
		if (!_scanning.empty() && !_scanTimer.isActive()) {
			_scanTimer.callOnce(kScanStalled);
		}
	}
	if (tab != Tab::Files) {
		_periodTitle = (tab == Tab::Dead)
			? Tr("No messages for", "Нет сообщений дольше")
			: Tr("Not read for", "Не читаю дольше");
		_periodLabel = PeriodText(_periods[int(tab)].current());
	}
	const auto common = Tr(
		"Pinned chats and those you manage are not shown. "
		"Right-click a chat to open it in a new window.",
		"Закреплённые и те, где вы админ, не показаны. "
		"Правой кнопкой чат открывается в отдельном окне.");
	_about = (tab == Tab::Files)
		? Tr(
			"Files downloaded from chats. Messages stay in place.",
			"Скачанные из чатов файлы. Сообщения останутся на месте.")
		: (tab == Tab::Unread && Enabled(Option::GhostRead))
		? Tr(
			"Reading without receipts is on: channels that you read may "
			"look unread here.",
			"Включено чтение без отметок: здесь могут быть каналы, "
			"которые вы на самом деле читаете.") + ' ' + common
		: common;
	refresh();
}

void Cleanup::choosePeriod() {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		_box,
		st::defaultPopupMenu);
	for (const auto months : kPeriods) {
		_menu->addAction(PeriodText(months), [=] {
			_periods[int(_tab)] = months;
			_periodLabel = PeriodText(months);
			refresh();
		});
	}
	_menu->popup(QCursor::pos());
}

void Cleanup::refreshDelayed() {
	if (!_refreshTimer.isActive()) {
		_refreshTimer.callOnce(kRefreshDelay);
	}
}

// Rows are shown only when everything is known, so that they don't move
// under the cursor while someone is checking them.
void Cleanup::refresh() {
	_refreshTimer.cancel();
	if (_tab == Tab::Files) {
		if (auto files = collectFiles()) {
			auto size = int64();
			for (const auto &entry : *files) {
				size += entry.size;
			}
			_status = files->empty()
				? Tr("No downloaded files.", "Скачанных файлов нет.")
				: Tr("Chats: %1, files: %2", "Чатов: %1, файлы: %2").arg(
					files->size()).arg(Ui::FormatSizeText(size));
			_list.apply(std::move(*files));
		} else {
			_status = Tr("Checking files...", "Проверяю файлы...");
		}
		return;
	} else if (!loadChats()) {
		_status = Tr("Loading chats...", "Загружаю чаты...");
		return;
	}
	auto entries = (_tab == Tab::Dead)
		? std::make_optional(collectDead())
		: collectUnread();
	if (!entries) {
		return; // collectUnread() shows the progress.
	}
	_status = (entries->empty()
		? Tr("Nothing to clean up.", "Убирать нечего.")
		: Tr("Found: %1", "Найдено: %1").arg(entries->size()))
		+ ((_tab == Tab::Unread && (_scanStopped || _scanFailed))
			? ' ' + Tr(
				"Not all channels were checked, open this tab again later.",
				"Проверены не все каналы, откройте вкладку позже.")
			: QString());
	_list.apply(std::move(*entries));
}

bool Cleanup::loadChats() {
	const auto data = &_session->data();
	const auto folder = data->folderLoaded(Data::Folder::kId);
	if (!data->chatsListLoaded()) {
		_session->api().requestDialogs();
	} else if (folder && !data->chatsListLoaded(folder)) {
		_session->api().requestDialogs(folder);
	} else {
		_reloadTimer.cancel();
		return true;
	}
	// A failed request tells nothing, so ask again from time to time.
	_reloadTimer.callOnce(kReloadDelay);
	return false;
}

template <typename Callback>
void Cleanup::enumerateChats(Callback &&callback) const {
	const auto process = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : list->indexed()->all()) {
			const auto history = row->history();
			if (history && CanBeOffered(history)) {
				callback(not_null(history));
			}
		}
	};
	const auto data = &_session->data();
	process(data->chatsList());
	if (const auto folder = data->folderLoaded(Data::Folder::kId)) {
		process(folder->chatsList());
	}
}

std::vector<Entry> Cleanup::collectDead() const {
	auto result = std::vector<Entry>();
	const auto border = PeriodBorder(_periods[int(Tab::Dead)].current());
	enumerateChats([&](not_null<History*> history) {
		const auto activity = LastActivity(history);
		if (!activity) {
			return;
		}
		const auto peer = history->peer;
		const auto user = peer->asUser();
		const auto gone = user && user->isInaccessible();
		if (!gone && *activity > border) {
			return;
		}
		result.push_back({
			.peer = peer,
			.order = gone ? 0 : *activity,
			.activity = std::max(*activity, 1),
			.status = *activity
				? Tr("%1, silent for %2", "%1, тишина %2").arg(
					KindText(peer),
					SilenceText(*activity))
				: Tr("%1, empty", "%1, пусто").arg(KindText(peer)),
		});
	});
	return result;
}

std::optional<std::vector<Entry>> Cleanup::collectUnread() {
	auto result = std::vector<Entry>();
	auto total = 0;
	auto left = 0;
	_scanFailed = false;
	const auto border = PeriodBorder(_periods[int(Tab::Unread)].current());
	enumerateChats([&](not_null<History*> history) {
		const auto channel = history->peer->asBroadcast();
		if (!channel
			|| !channel->amIn()
			|| !history->unreadCountKnown()
			|| !history->unreadCount()) {
			return;
		}
		++total;
		const auto i = _scanned.find(channel->id);
		if (i == end(_scanned)
			|| i->second.readTill != history->inboxReadTillId()) {
			++left;
			if (!_scanStopped) {
				scan(history);
			}
			return;
		}
		_scanFailed |= i->second.failed;
		const auto since = i->second.since;
		if (!since || since > border) {
			return;
		}
		result.push_back({
			.peer = channel,
			.order = since,
			.readTill = i->second.readTill,
			.status = Tr(
				"unread: %1, since %2",
				"непрочитано: %1, с %2").arg(
					QString::number(history->unreadCount()),
					langDayOfMonthFull(base::unixtime::parse(since).date())),
		});
	});
	if (left && !_scanStopped) {
		_status = Tr(
			"Checking channels: %1 of %2",
			"Проверяю каналы: %1 из %2").arg(total - left).arg(total);
		return std::nullopt;
	}
	return result;
}

// Finds the first unread post: its date tells since when the channel is not
// read. The post is not added to the history and nothing is marked as read.
void Cleanup::scan(not_null<History*> history) {
	const auto peer = history->peer->id;
	if (int(_scanning.size()) >= kScanAtOnce
		|| !_scanning.emplace(peer).second) {
		return;
	}
	if (!_scanTimer.isActive()) {
		_scanTimer.callOnce(kScanStalled);
	}
	const auto readTill = history->inboxReadTillId();
	const auto invited = history->peer->asChannel()->inviteDate;
	_api.request(MTPmessages_GetHistory(
		history->peer->input(),
		MTP_int(readTill + 1), // offset_id
		MTP_int(0), // offset_date
		MTP_int(-1), // add_offset
		MTP_int(1), // limit
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		auto since = TimeId();
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			for (const auto &message : data.vmessages().v) {
				if (IdFromMessage(message) > readTill) {
					since = std::max(DateFromMessage(message), invited);
				}
			}
		});
		scanned(peer, { .readTill = readTill, .since = since });
	}).fail([=] {
		scanned(peer, { .readTill = readTill, .failed = true });
	}).send();
}

void Cleanup::scanned(PeerId peer, Scanned result) {
	_scanning.remove(peer);
	_scanned[peer] = result;
	_scanTimer.cancel();
	if (!_scanning.empty()) {
		_scanTimer.callOnce(kScanStalled);
	}
	if (_tab == Tab::Unread) {
		refresh();
	}
}

std::optional<std::vector<Entry>> Cleanup::collectFiles() {
	auto result = std::vector<Entry>();
	auto indices = base::flat_map<not_null<PeerData*>, int>();
	for (const auto id : Core::App().downloadManager().loadedList()) {
		const auto item = id->object->item;
		const auto history = item->history();
		// Files without a message can't be downloaded again.
		if (&history->session() != _session
			|| !item->isHistoryEntry()
			|| IsDeletedKept(item)) {
			continue;
		}
		const auto peer = history->peer;
		const auto i = indices.emplace(peer, int(result.size())).first;
		if (i->second == int(result.size())) {
			result.push_back({ .peer = peer });
		}
		auto &entry = result[i->second];
		entry.size += id->size;
		entry.files.push_back(item->globalId());
	}
	if (!_filesResolved) {
		return std::nullopt;
	}
	for (auto &entry : result) {
		entry.order = -entry.size;
		entry.status = Tr("files: %1, %2", "файлов: %1, %2").arg(
			QString::number(entry.files.size()),
			Ui::FormatSizeText(entry.size));
	}
	return result;
}

void Cleanup::refreshButtonsQueued() {
	// A button must not be destroyed from its own click handler.
	if (_buttonsQueued) {
		return;
	}
	_buttonsQueued = true;
	crl::on_main(_box, [=] {
		_buttonsQueued = false;
		refreshButtons();
	});
}

void Cleanup::refreshButtons() {
	const auto rows = _list.checked();
	const auto checked = int(rows.size());
	const auto count = _list.count();
	const auto all = count && (checked == count);
	auto size = int64();
	for (const auto &row : rows) {
		size += row->entry().size;
	}
	const auto text = !checked
		? QString()
		: Tr("Delete (%1)", "Удалить (%1)").arg((_tab == Tab::Files)
			? Ui::FormatSizeText(size)
			: QString::number(checked));
	const auto now = std::make_pair(text, !count ? 0 : all ? 1 : 2);
	if (_buttons == now) {
		return;
	}
	_buttons = now;
	_box->clearButtons();
	if (checked) {
		_box->addButton(
			rpl::single(text),
			[=] { removeChecked(); },
			st::attentionBoxButton);
	}
	_box->addButton(tr::lng_close(), [=] { _box->closeBox(); });
	if (count) {
		_box->addLeftButton(
			rpl::single(all
				? Tr("Clear", "Снять")
				: Tr("Select all", "Выбрать все")),
			[=] { _list.checkAll(!all); });
	}
}

void Cleanup::removeChecked() {
	const auto rows = _list.checked();
	if (rows.empty()) {
		return;
	} else if (_tab == Tab::Files) {
		removeFiles(rows);
	} else {
		removeChats(rows);
	}
}

void Cleanup::removeChats(const std::vector<not_null<Row*>> &rows) {
	auto tasks = std::vector<Remover::Task>();
	auto personal = 0;
	auto shared = 0;
	for (const auto &row : rows) {
		tasks.push_back({
			.peer = row->entry().peer->id,
			.activity = row->entry().activity,
			.readTill = row->entry().readTill,
		});
		++(row->entry().peer->isUser() ? personal : shared);
	}
	auto text = QStringList();
	if (personal) {
		text.push_back(Tr(
			"Private chats and bots: %1. The messages will be deleted only "
			"for you and can't be restored.",
			"Личные чаты и боты: %1. Переписка удалится только у вас, "
			"вернуть её нельзя.").arg(personal));
	}
	if (shared) {
		text.push_back(Tr(
			"Groups and channels: %1. You will leave them. To return to a "
			"private one you will need an invitation.",
			"Группы и каналы: %1. Вы выйдете из них. В закрытые можно "
			"вернуться только по приглашению.").arg(shared));
	}
	const auto remover = _remover;
	const auto controller = base::make_weak(_controller);
	_controller->show(Ui::MakeConfirmBox({
		.text = text.join(u"\n\n"_q),
		.confirmed = crl::guard(_session, [=](Fn<void()> close) {
			close();
			remover->add(tasks, controller);
		}),
		.confirmText = Tr("Delete", "Удалить"),
		.confirmStyle = &st::attentionBoxButton,
		.title = Tr("Delete chats: %1?", "Удалить чаты: %1?").arg(
			rows.size()),
	}));
}

void Cleanup::removeFiles(const std::vector<not_null<Row*>> &rows) {
	auto files = std::vector<GlobalMsgId>();
	auto size = int64();
	for (const auto &row : rows) {
		const auto &list = row->entry().files;
		files.insert(end(files), begin(list), end(list));
		size += row->entry().size;
	}
	const auto count = int(files.size());
	_controller->show(Ui::MakeConfirmBox({
		.text = Tr(
			"Files: %1, %2. They will be deleted from this computer. "
			"Messages will stay, files can be downloaded again.",
			"Файлов: %1, %2. Они удалятся с этого компьютера. Сообщения "
			"останутся, файлы можно скачать снова.").arg(
				QString::number(count),
				Ui::FormatSizeText(size)),
		.confirmed = [=](Fn<void()> close) {
			close();
			Core::App().downloadManager().deleteFiles(files);
		},
		.confirmText = Tr("Delete", "Удалить"),
		.confirmStyle = &st::attentionBoxButton,
		.title = Tr("Delete files?", "Удалить файлы?"),
	}));
}

} // namespace

void ShowCleanupBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->lifetime().make_state<Cleanup>(box, controller);
	}));
}

} // namespace Zengram
// Build speed check.
