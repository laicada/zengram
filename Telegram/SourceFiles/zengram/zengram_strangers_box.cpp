/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_strangers_box.h"

#include "apiwrap.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "countries/countries_instance.h"
#include "data/data_changes.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/basic_click_handlers.h"
#include "ui/controls/userpic_button.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/text/text_utilities.h"
#include "ui/toast/toast.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_details.h"
#include "zengram/zengram_names.h"
#include "zengram/zengram_settings.h"
#include "zengram/zengram_stranger_signs.h"
#include "zengram/zengram_strangers.h"

#include "styles/style_boxes.h"
#include "styles/style_edit_peer_members.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

namespace Zengram {
namespace {

constexpr auto kRefreshDelay = crl::time(200);
constexpr auto kPerPage = 20;
constexpr auto kPreviewLimit = 240;
constexpr auto kUndoDuration = crl::time(5000);

struct CardData {
	not_null<PeerData*> peer;
	QString name;
	QString when;
	QString message;
	QString facts;
	QString signs;
	bool warning = false;
	bool loaded = false;

	friend inline bool operator==(
		const CardData &,
		const CardData &) = default;
};

[[nodiscard]] std::optional<int> DaysSince(TimeId date) {
	return date
		? std::max(int((base::unixtime::now() - date) / 86400), 0)
		: std::optional<int>();
}

[[nodiscard]] QString SignText(StrangerSign sign) {
	switch (sign) {
	case StrangerSign::Marked:
		return Tr("marked by Telegram", "есть пометка Telegram");
	case StrangerSign::Link:
		return Tr("sent a link", "прислана ссылка");
	case StrangerSign::NewAccount:
		return Tr("a new account", "аккаунт новый");
	case StrangerSign::Forwarded:
		return Tr("a forwarded message", "сообщение переслано");
	case StrangerSign::NoPhoto:
		return Tr("no photo", "нет фото");
	case StrangerSign::NameChanged:
		return Tr("the name was changed recently", "имя недавно изменено");
	case StrangerSign::PhotoChanged:
		return Tr("the photo was changed recently", "фото недавно изменено");
	}
	return QString();
}

[[nodiscard]] QString FactsText(not_null<UserData*> user) {
	auto list = QStringList();
	list.push_back(Tr("registered: ", "регистрация: ")
		+ RegistrationDateText(user));
	const auto groups = user->commonChatsCount();
	list.push_back(groups
		? Tr("common groups: %1", "общих групп: %1").arg(groups)
		: Tr("no common groups", "общих групп нет"));
	if (const auto code = user->phoneCountryCode(); !code.isEmpty()) {
		const auto country = Countries::Instance().countryNameByISO2(code);
		if (!country.isEmpty()) {
			list.push_back(Tr("phone: %1", "номер: %1").arg(country));
		}
	}
	return list.join(QString::fromUtf8(" · "));
}

[[nodiscard]] StrangerOpinion Judge(
		not_null<UserData*> user,
		const Stranger &data) {
	return JudgeStranger({
		.marked = user->isScam() || user->isFake(),
		.hasLink = data.hasLink,
		.forwarded = data.forwarded,
		.noPhoto = !user->hasUserpic(),
		.commonGroups = user->commonChatsCount(),
		.accountMonths = AccountMonths(user),
		.nameChangedDays = DaysSince(user->nameChangeDate()),
		.photoChangedDays = DaysSince(user->photoChangeDate()),
	});
}

[[nodiscard]] QString OpinionText(const StrangerOpinion &opinion) {
	if (opinion.verdict == StrangerVerdict::Calm) {
		return Tr("No clear signs of spam", "Явных признаков спама нет");
	}
	auto signs = QStringList();
	for (const auto sign : opinion.signs) {
		signs.push_back(SignText(sign));
	}
	return ((opinion.verdict == StrangerVerdict::Spam)
		? Tr("Looks like spam: ", "Похоже на спам: ")
		: Tr("Be careful: ", "Стоит присмотреться: "))
		+ signs.join(u", "_q);
}

[[nodiscard]] QString MessagePreview(not_null<HistoryItem*> item) {
	if (Streaming()) {
		return Tr("The text is hidden", "Текст скрыт");
	}
	auto text = item->notificationText().text.simplified();
	if (text.size() > kPreviewLimit) {
		text = text.mid(0, kPreviewLimit).trimmed() + Ui::kQEllipsis;
	}
	return text;
}

[[nodiscard]] CardData PrepareCard(
		not_null<Main::Session*> session,
		const Stranger &data) {
	const auto peer = session->data().peer(data.peer);
	auto result = CardData{ .peer = peer };
	result.loaded = peer->isLoaded();
	result.name = result.loaded ? peer->name() : ShownName(data.name);
	const auto history = session->data().historyLoaded(peer);
	if (const auto item = history ? history->lastMessage() : nullptr) {
		result.when = Ui::FormatDialogsDate(
			base::unixtime::parse(item->date()));
		if (const auto count = history->unreadCount(); count > 1) {
			result.when += QString::fromUtf8(" · ")
				+ Tr("messages: %1", "сообщений: %1").arg(count);
		}
		result.message = MessagePreview(item);
	}
	const auto user = peer->asUser();
	if (!user || !result.loaded) {
		return result;
	}
	const auto opinion = Judge(user, data);
	const auto marked = user->isScam() || user->isFake();
	if (user->isFullLoaded()) {
		result.facts = FactsText(user);
	} else {
		result.facts = Tr("Checking the account...", "Проверяю аккаунт...");
	}
	if (user->isFullLoaded() || marked) {
		result.signs = OpinionText(opinion);
		result.warning = (opinion.verdict != StrangerVerdict::Calm);
	}
	return result;
}

class Card final : public Ui::RpWidget {
public:
	Card(
		QWidget *parent,
		const CardData &data,
		Fn<void()> open,
		Fn<void()> letIn,
		Fn<void()> block);

protected:
	int resizeGetHeight(int newWidth) override;

private:
	void addLabel(const QString &text, const style::FlatLabel &st, int skip);

	const not_null<Ui::UserpicButton*> _userpic;
	const not_null<Ui::VerticalLayout*> _rows;

};

Card::Card(
	QWidget *parent,
	const CardData &data,
	Fn<void()> open,
	Fn<void()> letIn,
	Fn<void()> block)
: RpWidget(parent)
, _userpic(Ui::CreateChild<Ui::UserpicButton>(
	this,
	data.peer,
	st::rightsPhotoButton))
, _rows(Ui::CreateChild<Ui::VerticalLayout>(this)) {
	const auto skip = st::defaultVerticalListSkip / 2;
	const auto name = _rows->add(object_ptr<Ui::FlatLabel>(
		_rows,
		rpl::single(data.loaded
			? tr::link(tr::bold(data.name))
			: tr::bold(data.name)),
		st::defaultFlatLabel));
	if (data.loaded) {
		_userpic->setClickedCallback(open);
		name->setClickHandlerFilter([=](const auto &...) {
			open();
			return false;
		});
	} else {
		_userpic->setAttribute(Qt::WA_TransparentForMouseEvents);
	}
	addLabel(data.when, st::boxDividerLabel, 0);
	addLabel(data.message, st::defaultFlatLabel, skip);
	addLabel(data.facts, st::boxDividerLabel, skip);
	if (!data.signs.isEmpty()) {
		const auto label = _rows->add(
			object_ptr<Ui::FlatLabel>(
				_rows,
				data.signs,
				st::boxDividerLabel),
			QMargins(0, skip, 0, 0));
		if (data.warning) {
			label->setTextColorOverride(st::attentionButtonFg->c);
		}
	}

	const auto buttons = _rows->add(
		object_ptr<Ui::RpWidget>(_rows),
		QMargins(0, st::defaultVerticalListSkip, 0, 0));
	const auto first = Ui::CreateChild<Ui::RoundButton>(
		buttons,
		rpl::single(Tr("Let in", "Впустить")),
		st::defaultActiveButton);
	first->setClickedCallback(std::move(letIn));
	buttons->resize(buttons->width(), first->height());
	first->moveToLeft(0, 0);
	if (data.loaded) {
		const auto second = Ui::CreateChild<Ui::RoundButton>(
			buttons,
			rpl::single(Tr("Block", "Заблокировать")),
			st::attentionBoxButton);
		second->setClickedCallback(std::move(block));
		rpl::combine(
			buttons->widthValue(),
			first->widthValue()
		) | rpl::on_next([=](int, int width) {
			second->moveToLeft(width + st::defaultVerticalListSkip, 0);
		}, second->lifetime());
	}
}

void Card::addLabel(
		const QString &text,
		const style::FlatLabel &st,
		int skip) {
	if (!text.isEmpty()) {
		const auto label = _rows->add(
			object_ptr<Ui::FlatLabel>(_rows, text, st),
			QMargins(0, skip, 0, 0));
		label->setBreakEverywhere(true);
	}
}

int Card::resizeGetHeight(int newWidth) {
	const auto &padding = st::boxRowPadding;
	const auto skip = st::defaultVerticalListSkip;
	const auto left = padding.left()
		+ _userpic->width()
		+ st::rightsPhotoMargin.right();
	_userpic->moveToLeft(padding.left(), skip, newWidth);
	_rows->resizeToWidth(newWidth - left - padding.right());
	_rows->moveToLeft(left, skip, newWidth);
	return skip + std::max(_userpic->height(), _rows->height()) + skip;
}

class StrangersList final {
public:
	StrangersList(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller);

private:
	void refresh();
	void refreshDelayed();
	void rebuild();
	void requestInfo(const std::vector<Stranger> &list);
	void open(not_null<PeerData*> peer);
	void letIn(not_null<PeerData*> peer);
	void block(not_null<PeerData*> peer);
	void showBlocked(not_null<PeerData*> peer);

	const not_null<Ui::GenericBox*> _box;
	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;

	Ui::VerticalLayout *_content = nullptr;
	std::optional<std::vector<CardData>> _shown;
	int _total = 0;
	int _limit = kPerPage;
	base::flat_set<PeerId> _requested;
	base::flat_set<not_null<PeerData*>> _blocking;
	base::Timer _refreshTimer;
	rpl::lifetime _lifetime;

};

StrangersList::StrangersList(
	not_null<Ui::GenericBox*> box,
	not_null<Window::SessionController*> controller)
: _box(box)
, _controller(controller)
, _session(&controller->session())
, _refreshTimer([=] { refresh(); }) {
	_box->setTitle(rpl::single(Tr("Lightning rod", "Громоотвод")));
	_box->setWidth(st::boxWideWidth);
	_box->setMaxHeight(st::boxMaxListHeight);
	_box->addButton(tr::lng_close(), [=] { _box->closeBox(); });

	using Flag = Data::PeerUpdate::Flag;
	rpl::merge(
		StrangersChanges(_session),
		_session->changes().peerUpdates(Flag::FullInfo
			| Flag::Name
			| Flag::Photo
			| Flag::CommonChats
			| Flag::IsBlocked
		) | rpl::filter([](const Data::PeerUpdate &update) {
			return IsStranger(update.peer);
		}) | rpl::to_empty,
		_session->data().itemRemoved(
		) | rpl::filter([](not_null<const HistoryItem*> item) {
			return IsStranger(item->history()->peer);
		}) | rpl::to_empty,
		_session->data().chatsListChanges() | rpl::to_empty,
		EnabledValue(Option::StreamerMode) | rpl::skip(1) | rpl::to_empty
	) | rpl::on_next([=] {
		refreshDelayed();
	}, _lifetime);

	refresh();
}

void StrangersList::refreshDelayed() {
	if (!_refreshTimer.isActive()) {
		_refreshTimer.callOnce(kRefreshDelay);
	}
}

void StrangersList::refresh() {
	_refreshTimer.cancel();
	MarkStrangersSeen(_session);

	for (auto i = begin(_blocking); i != end(_blocking);) {
		const auto peer = *i;
		if (IsBlockedStranger(peer)) {
			i = _blocking.erase(i);
			showBlocked(peer);
		} else {
			++i;
		}
	}

	auto list = Strangers(_session);
	const auto total = int(list.size());
	if (total > _limit) {
		list.erase(begin(list) + _limit, end(list));
	}
	requestInfo(list);
	auto cards = std::vector<CardData>();
	cards.reserve(list.size());
	for (const auto &data : list) {
		cards.push_back(PrepareCard(_session, data));
	}
	if (_shown != cards || _total != total) {
		_shown = std::move(cards);
		_total = total;
		rebuild();
	}
}

void StrangersList::requestInfo(const std::vector<Stranger> &list) {
	for (const auto &data : list) {
		const auto peer = _session->data().peer(data.peer);
		if (peer->isLoaded() && _requested.emplace(data.peer).second) {
			// Also refreshes what was loaded long ago.
			_session->api().requestFullPeer(peer);
		}
	}
}

void StrangersList::rebuild() {
	const auto outer = _box->verticalLayout();
	const auto old = base::take(_content);
	_content = outer->add(
		object_ptr<Ui::VerticalLayout>(outer),
		style::margins());
	if (_shown->empty()) {
		_content->add(
			object_ptr<Ui::FlatLabel>(
				_content,
				Tr(
					"Nobody here. When someone you don't know writes to you, "
					"the chat will wait here without a sound.",
					"Здесь пусто. Когда напишет незнакомый человек, его чат "
					"будет ждать здесь, без звука и уведомлений."),
				st::boxLabel),
			st::boxRowPadding);
	}
	auto first = true;
	for (const auto &data : *_shown) {
		if (!base::take(first)) {
			Ui::AddDivider(_content);
		}
		const auto peer = data.peer;
		_content->add(
			object_ptr<Card>(
				_content,
				data,
				[=] { open(peer); },
				[=] { letIn(peer); },
				[=] { block(peer); }),
			style::margins());
	}
	if (_total > int(_shown->size())) {
		const auto more = _content->add(
			object_ptr<Ui::RoundButton>(
				_content,
				rpl::single(Tr("Show more", "Показать ещё")),
				st::defaultLightButton),
			st::boxRowPadding);
		more->setClickedCallback([=] {
			_limit += kPerPage;
			refreshDelayed();
		});
	}
	// The new one is already added, so the scroll stays in its place.
	delete old;
}

void StrangersList::open(not_null<PeerData*> peer) {
	const auto controller = _controller;
	// This destroys the box with the clicked button.
	crl::on_main(controller, [=] {
		controller->hideLayer();
		controller->showPeerHistory(
			peer,
			Window::SectionShow::Way::ClearStack);
	});
}

void StrangersList::letIn(not_null<PeerData*> peer) {
	LetStrangerIn(peer);
	_controller->showToast(Tr(
		"%1 is in the chat list now.",
		"%1 теперь в списке чатов.").arg(peer->name()));
}

void StrangersList::block(not_null<PeerData*> peer) {
	_blocking.emplace(peer);
	BlockStranger(peer);
}

void StrangersList::showBlocked(not_null<PeerData*> peer) {
	const auto toast = std::make_shared<base::weak_ptr<Ui::Toast::Instance>>();
	const auto weak = base::make_weak(_session);
	const auto about = Tr("%1 is blocked.", "%1: в чёрном списке.").arg(
		peer->name());
	*toast = _controller->showToast(Ui::Toast::Config{
		.text = tr::marked(about + u"   "_q).append(
			tr::link(tr::semibold(Tr("Undo", "Отменить")))),
		.filter = [=](const ClickHandlerPtr &, Qt::MouseButton button) {
			if (button == Qt::LeftButton) {
				if (weak.get()) {
					UndoBlockStranger(peer);
				}
				if (const auto strong = toast->get()) {
					strong->hideAnimated();
				}
			}
			return false;
		},
		.duration = kUndoDuration,
	});
}

} // namespace

void ShowStrangersBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->lifetime().make_state<StrangersList>(box, controller);
	}));
}

} // namespace Zengram
