/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_strangers.h"

#include "api/api_blocked_peers.h"
#include "apiwrap.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "main/main_session.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "window/notifications_manager.h"
#include "zengram/zengram_account.h"
#include "zengram/zengram_hidden_chats.h"
#include "zengram/zengram_peers.h"
#include "zengram/zengram_settings.h"

#include "styles/style_menu_icons.h"

namespace Zengram {
namespace {

const auto kStrangers = u"strangers"_q;
const auto kBlockedStrangers = u"strangers_blocked"_q;
const auto kKnownPeople = u"strangers_known"_q;
const auto kStrangersState = u"strangers_state"_q;
const auto kSinceKey = u"since"_q;

// If there are so many messages and no own ones among them, that is an old
// chat which we know too little about, so it is left in the list.
constexpr auto kCheckLimit = 100;

struct Check {
	std::vector<FullMsgId> notifications;
	bool again = false; // Something came while the request was sent.
};

struct State {
	base::flat_map<PeerId, Check> checks;
	std::vector<PeerId> queue;
	PeerId active = 0;
	base::flat_set<FullMsgId> passed; // To be shown without checking.
	base::flat_set<PeerId> failed; // To be checked with the next message.
	base::flat_set<PeerId> unblocking;
	rpl::event_stream<> changes;
};

[[nodiscard]] base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<State>> &States() {
	static auto result = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<State>>();
	return result;
}

[[nodiscard]] State &StateFor(not_null<Main::Session*> session) {
	auto &result = States()[session];
	if (!result) {
		result = std::make_unique<State>();
	}
	return *result;
}

[[nodiscard]] QString Key(PeerId peer) {
	return QString::number(peer.value);
}

[[nodiscard]] Stranger Read(not_null<Main::Session*> session, PeerId peer) {
	const auto text = Text(session, kStrangersState, Key(peer));
	const auto flags = text.section(' ', 3, 3);
	return {
		.peer = peer,
		.lastId = MsgId(text.section(' ', 0, 0).toLongLong()),
		.seenId = MsgId(text.section(' ', 1, 1).toLongLong()),
		.checkedId = MsgId(text.section(' ', 2, 2).toLongLong()),
		.hasLink = flags.contains('l'),
		.forwarded = flags.contains('f'),
		.name = text.section(' ', 4),
	};
}

[[nodiscard]] QString Serialize(const Stranger &data) {
	const auto flags = u"-"_q
		+ (data.hasLink ? u"l"_q : QString())
		+ (data.forwarded ? u"f"_q : QString());
	return QString::number(data.lastId.bare)
		+ ' '
		+ QString::number(data.seenId.bare)
		+ ' '
		+ QString::number(data.checkedId.bare)
		+ ' '
		+ flags
		+ ' '
		+ data.name;
}

void Write(not_null<Main::Session*> session, const Stranger &data) {
	SetText(session, kStrangersState, Key(data.peer), Serialize(data));
}

// When the option was turned on. Older messages stay where they are.
[[nodiscard]] TimeId Since(not_null<Main::Session*> session) {
	return Text(session, kStrangersState, kSinceKey).toInt();
}

[[nodiscard]] bool InList(not_null<const PeerData*> peer) {
	return PeerInList(&peer->session(), kStrangers, peer->id);
}

void Changed(not_null<Main::Session*> session) {
	StateFor(session).changes.fire({});
}

// The chat was arranged by hand, so this is someone known.
[[nodiscard]] bool Arranged(not_null<History*> history) {
	if (history->isPinnedDialog(FilterId())
		|| IsLocallyPinned(&history->session(), history->peer->id)) {
		return true;
	}
	return ranges::any_of(
		history->owner().chatsFilters().list(),
		[&](const Data::ChatFilter &filter) {
			return filter.id() && filter.always().contains(history);
		});
}

[[nodiscard]] bool CouldBeStranger(not_null<History*> history) {
	const auto user = history->peer->asUser();
	return user
		&& !user->isSelf()
		&& !user->isContact()
		&& !user->isBot()
		&& !user->isServiceUser() // Login codes come from there.
		&& !user->isNotificationsUser()
		&& !user->isVerifyCodes()
		&& !user->isRepliesChat()
		&& !user->isSavedHiddenAuthor()
		&& !user->isSupport()
		&& !user->isVerified()
		&& !user->isInaccessible()
		&& !PeerInList(&user->session(), kKnownPeople, user->id)
		&& !Arranged(history);
}

void Forget(not_null<Main::Session*> session, PeerId peer) {
	SetPeerInList(session, kStrangers, peer, false);
	SetPeerInList(session, kBlockedStrangers, peer, false);
	SetText(session, kStrangersState, Key(peer), QString());
	Changed(session);
}

// After the chat may be in the list again.
void ReturnToList(not_null<History*> history) {
	if (!history->folderKnown()) {
		history->owner().histories().requestDialogEntry(history);
		return;
	}
	history->updateChatListSortPosition();
	const auto folder = history->folder();
	if (folder && history->inChatList()) {
		folder->registerOne(history);
	}
}

void RemoveFromList(not_null<History*> history) {
	history->updateChatListExistence();
	if (const auto folder = history->folder()) {
		folder->unregisterOne(history);
	}
}

void AddStranger(not_null<History*> history, Stranger data) {
	const auto session = &history->session();
	data.name = history->peer->realName();
	data.checkedId = data.lastId;
	Write(session, data);
	SetPeerInList(session, kStrangers, data.peer, true);
	RemoveFromList(history);
	Changed(session);
}

void LetIn(not_null<PeerData*> peer) {
	const auto session = &peer->session();
	SetPeerInList(session, kKnownPeople, peer->id, true);
	Forget(session, peer->id);
	if (const auto history = session->data().historyLoaded(peer)) {
		ReturnToList(history);
	}
}

[[nodiscard]] bool HasLink(const TextWithEntities &text) {
	return ranges::any_of(text.entities, [](const EntityInText &entity) {
		return (entity.type() == EntityType::Url)
			|| (entity.type() == EntityType::CustomUrl);
	});
}

[[nodiscard]] bool HasLink(const MTPDmessage &data) {
	const auto entities = data.ventities();
	return entities && ranges::any_of(entities->v, [](
			const MTPMessageEntity &entity) {
		return (entity.type() == mtpc_messageEntityUrl)
			|| (entity.type() == mtpc_messageEntityTextUrl);
	});
}

struct Found {
	Stranger data;
	int count = 0;
	TimeId date = 0; // Of the newest message.
	bool own = false; // There is a message written by us.
};

[[nodiscard]] Found ParseMessages(
		PeerId peer,
		const MTPmessages_Messages &result) {
	auto found = Found{ .data = { .peer = peer } };
	const auto add = [&](MsgId id, TimeId date) {
		++found.count;
		if (found.data.lastId < id) {
			found.data.lastId = id;
			found.date = date;
		}
	};
	result.match([](const MTPDmessages_messagesNotModified &) {
	}, [&](const auto &data) {
		for (const auto &message : data.vmessages().v) {
			message.match([](const MTPDmessageEmpty &) {
			}, [&](const MTPDmessage &data) {
				add(data.vid().v, data.vdate().v);
				if (data.is_out()) {
					// Greetings of a business account are sent by itself.
					found.own |= !data.is_offline();
				} else {
					found.data.hasLink |= HasLink(data);
					found.data.forwarded |= (data.vfwd_from() != nullptr);
				}
			}, [&](const MTPDmessageService &data) {
				add(data.vid().v, data.vdate().v);
				found.own |= data.is_out();
			});
		}
	});
	return found;
}

void Decide(not_null<History*> history, const Found &found) {
	const auto peer = history->peer;
	const auto session = &history->session();
	if (InList(peer)) {
		if (found.own
			|| peer->asUser()->isContact()
			|| Arranged(history)) {
			LetIn(peer);
			return;
		}
		auto data = Read(session, peer->id);
		if (data.checkedId < found.data.lastId) {
			data.checkedId = found.data.lastId;
			data.lastId = std::max(data.lastId, found.data.lastId);
			data.hasLink |= found.data.hasLink;
			data.forwarded |= found.data.forwarded;
			Write(session, data);
			Changed(session);
		}
	} else if (!Enabled(Option::LightningRod)
		|| !CouldBeStranger(history)) {
		return;
	} else if (found.own || found.count >= kCheckLimit) {
		SetPeerInList(session, kKnownPeople, peer->id, true);
	} else if (found.count && found.date >= Since(session)) {
		AddStranger(history, found.data);
	}
}

void ShowHeld(
		not_null<Main::Session*> session,
		const std::vector<FullMsgId> &notifications) {
	for (const auto &id : notifications) {
		const auto item = session->data().message(id);
		if (!item || !item->showNotification()) {
			continue; // Deleted or read while we were checking.
		}
		const auto notification = Data::ItemNotification{
			.item = item,
			.type = Data::ItemNotificationType::Message,
		};
		StateFor(session).passed.emplace(id);
		item->notificationThread()->pushNotification(notification);
		Core::App().notifications().schedule(notification);
		StateFor(session).passed.remove(id);
	}
}

void CheckNext(not_null<Main::Session*> session);

void FinishCheck(
		not_null<History*> history,
		const std::optional<Found> &found) {
	const auto session = &history->session();
	const auto id = history->peer->id;
	if (found) {
		Decide(history, *found);
	}
	auto &state = StateFor(session);
	state.active = 0;
	auto check = state.checks.take(id).value_or(Check());
	if (found) {
		state.failed.remove(id);
	} else if (InList(history->peer)) {
		state.failed.emplace(id);
	}
	if (InList(history->peer) && check.again) {
		// Maybe we have written there while the request was sent.
		check.again = false;
		state.checks.emplace(id, std::move(check));
		state.queue.push_back(id);
	} else if (!IsStranger(history->peer)) {
		ShowHeld(session, check.notifications);
	}
	CheckNext(session);
}

void CheckNext(not_null<Main::Session*> session) {
	auto &state = StateFor(session);
	if (state.active || state.queue.empty()) {
		return;
	}
	const auto id = state.queue.front();
	state.queue.erase(begin(state.queue));
	state.active = id;

	const auto history = session->data().history(id);
	const auto after = InList(history->peer)
		? Read(session, id).checkedId
		: MsgId();
	session->api().request(MTPmessages_GetHistory(
		history->peer->input(),
		MTP_int(0), // offset_id
		MTP_int(0), // offset_date
		MTP_int(0), // add_offset
		MTP_int(kCheckLimit),
		MTP_int(0), // max_id
		MTP_int(after), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		// Before this someone could be known only by a short version,
		// that does not tell about contacts.
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			session->data().processUsers(data.vusers());
		});
		FinishCheck(history, ParseMessages(id, result));
	}).fail([=] {
		FinishCheck(history, std::nullopt);
	}).send();
}

// Nothing is marked as read by this.
void StartCheck(not_null<History*> history, bool urgent) {
	const auto session = &history->session();
	const auto id = history->peer->id;
	auto &state = StateFor(session);
	if (const auto i = state.checks.find(id); i != end(state.checks)) {
		if (state.active == id) {
			i->second.again = true;
			return;
		} else if (!urgent) {
			return;
		}
		state.queue.erase(ranges::remove(state.queue, id), end(state.queue));
	} else {
		state.checks.emplace(id, Check());
	}
	state.queue.insert(urgent ? begin(state.queue) : end(state.queue), id);
	CheckNext(session);
}

void NewOwnItem(not_null<HistoryItem*> item) {
	const auto history = item->history();
	const auto known = !InList(history->peer);
	if (known
		&& (!Enabled(Option::LightningRod) || !CouldBeStranger(history))) {
		return;
	} else if (!item->isSending()) {
		// Sent from another device or a greeting that was sent by itself.
		StartCheck(history, true);
	} else if (known) {
		SetPeerInList(
			&history->session(),
			kKnownPeople,
			history->peer->id,
			true);
	} else {
		LetIn(history->peer);
	}
}

void NewItem(not_null<HistoryItem*> item) {
	const auto history = item->history();
	const auto session = &history->session();
	if (!history->peer->isUser()
		|| item->isScheduled()
		|| item->isBusinessShortcut()) {
		return;
	} else if (item->out()) {
		NewOwnItem(item);
	} else if (!IsServerMsgId(item->id)) {
		return;
	} else if (InList(history->peer)) {
		auto data = Read(session, history->peer->id);
		if (data.lastId < item->id) {
			data.lastId = item->id;
			data.hasLink |= HasLink(item->originalText());
			data.forwarded |= item->Has<HistoryMessageForwarded>();
			Write(session, data);
			Changed(session);
		}
		if (StateFor(session).failed.contains(history->peer->id)) {
			StartCheck(history, true);
		}
	} else if (Enabled(Option::LightningRod)
		&& item->date() >= Since(session)
		&& CouldBeStranger(history)) {
		StartCheck(history, true);
	}
}

// Pinned or added to a folder, maybe on another device.
void LetArrangedIn(not_null<Main::Session*> session) {
	for (const auto id : PeersInList(session, kStrangers)) {
		const auto history = session->data().historyLoaded(id);
		if (history
			&& !IsBlockedStranger(history->peer)
			&& Arranged(history)) {
			LetIn(history->peer);
		}
	}
}

// The option was switched.
void RefreshAll(not_null<Main::Session*> session) {
	for (const auto id : PeersInList(session, kStrangers)) {
		if (const auto history = session->data().historyLoaded(id)) {
			if (IsStranger(history->peer)) {
				RemoveFromList(history);
			} else {
				ReturnToList(history);
			}
		}
	}
	Changed(session);
}

// Chats without messages were deleted, here or on another device.
[[nodiscard]] bool IsDeleted(not_null<Main::Session*> session, PeerId id) {
	const auto history = session->data().historyLoaded(id);
	return history && history->lastMessageKnown() && !history->lastMessage();
}

} // namespace

bool IsStranger(not_null<const PeerData*> peer) {
	return Enabled(Option::LightningRod) && InList(peer);
}

bool IsOffTheList(not_null<const PeerData*> peer) {
	return IsHiddenChat(peer) || IsStranger(peer);
}

std::vector<Stranger> Strangers(not_null<Main::Session*> session) {
	auto result = std::vector<Stranger>();
	if (!Enabled(Option::LightningRod)) {
		return result;
	}
	for (const auto id : PeersInList(session, kStrangers)) {
		if (!PeerInList(session, kBlockedStrangers, id)
			&& !IsDeleted(session, id)) {
			result.push_back(Read(session, id));
		}
	}
	ranges::sort(result, ranges::greater(), &Stranger::lastId);
	return result;
}

std::vector<PeerId> AllStrangers(not_null<Main::Session*> session) {
	return Enabled(Option::LightningRod)
		? PeersInList(session, kStrangers)
		: std::vector<PeerId>();
}

rpl::producer<> StrangersChanges(not_null<Main::Session*> session) {
	return StateFor(session).changes.events();
}

rpl::producer<int> StrangersCountValue(not_null<Main::Session*> session) {
	return rpl::single(rpl::empty) | rpl::then(
		StrangersChanges(session)
	) | rpl::map([=] {
		return int(Strangers(session).size());
	}) | rpl::distinct_until_changed();
}

int UnseenStrangers(not_null<Main::Session*> session) {
	return int(ranges::count_if(Strangers(session), [](const Stranger &data) {
		return data.lastId > data.seenId;
	}));
}

void MarkStrangersSeen(not_null<Main::Session*> session) {
	auto values = base::flat_map<QString, QString>();
	for (auto &data : Strangers(session)) {
		if (data.seenId < data.lastId) {
			data.seenId = data.lastId;
			values.emplace(Key(data.peer), Serialize(data));
		}
	}
	if (!values.empty()) {
		SetTexts(session, kStrangersState, values);
		Changed(session);
	}
}

void LetStrangerIn(not_null<PeerData*> peer) {
	LetIn(peer);
}

void BlockStranger(not_null<PeerData*> peer) {
	const auto session = &peer->session();
	if (!StateFor(session).unblocking.contains(peer->id)) {
		session->api().blockedPeers().block(peer);
	}
}

void UndoBlockStranger(not_null<PeerData*> peer) {
	const auto session = &peer->session();
	// Otherwise the chat would return to the chat list.
	SetPeerInList(session, kBlockedStrangers, peer->id, false);
	Changed(session);
	if (peer->isBlocked()) {
		const auto id = peer->id;
		StateFor(session).unblocking.emplace(id);
		session->api().blockedPeers().unblock(peer, [=](bool) {
			StateFor(session).unblocking.remove(id);
		});
	}
}

bool IsBlockedStranger(not_null<const PeerData*> peer) {
	return PeerInList(&peer->session(), kBlockedStrangers, peer->id);
}

void StartStrangers(not_null<Main::Session*> session) {
	session->lifetime().add([=] {
		States().remove(session);
	});

	EnabledValue(
		Option::LightningRod
	) | rpl::on_next([=](bool enabled) {
		if (enabled != (Since(session) > 0)) {
			SetText(session, kStrangersState, kSinceKey, enabled
				? QString::number(base::unixtime::now())
				: QString());
		}
	}, session->lifetime());

	EnabledValue(
		Option::LightningRod
	) | rpl::skip(1) | rpl::on_next([=] {
		RefreshAll(session);
	}, session->lifetime());

	session->data().newItemAdded(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		NewItem(item);
	}, session->lifetime());

	rpl::merge(
		session->data().chatsFilters().changed(),
		session->data().pinnedDialogsOrderUpdated()
	) | rpl::on_next([=] {
		// The chat lists may be in the middle of a change right now.
		crl::on_main(session, [=] {
			LetArrangedIn(session);
		});
	}, session->lifetime());

	using Flag = Data::PeerUpdate::Flag;
	session->changes().peerUpdates(
		Flag::IsContact | Flag::IsBlocked
	) | rpl::filter([](const Data::PeerUpdate &update) {
		return InList(update.peer);
	}) | rpl::on_next([=](const Data::PeerUpdate &update) {
		const auto peer = update.peer;
		const auto user = peer->asUser();
		if (user && user->isContact()) {
			LetIn(peer);
		} else if (peer->blockStatus() != PeerData::BlockStatus::Unknown
			&& peer->isBlocked() != IsBlockedStranger(peer)) {
			if (peer->isBlocked()) {
				SetPeerInList(session, kBlockedStrangers, peer->id, true);
				Changed(session);
			} else {
				LetIn(peer);
			}
		}
	}, session->lifetime());
}

void CheckStranger(not_null<History*> history) {
	const auto last = history->lastServerMessage();
	if (!last || !history->peer->isUser()) {
		return;
	}
	const auto session = &history->session();
	if (InList(history->peer)) {
		if (last->id > Read(session, history->peer->id).checkedId) {
			StartCheck(history, false);
		}
	} else if (Enabled(Option::LightningRod)
		&& !last->out()
		&& last->date() >= Since(session)
		&& CouldBeStranger(history)) {
		StartCheck(history, false);
	}
}

bool HoldStrangerNotification(const Data::ItemNotification &notification) {
	const auto item = notification.item;
	const auto peer = item->history()->peer;
	if (notification.type != Data::ItemNotificationType::Message
		|| item->out()
		|| !peer->isUser()) {
		return false;
	}
	auto &state = StateFor(&peer->session());
	if (state.passed.contains(item->fullId())) {
		return false;
	} else if (InList(peer) && !Enabled(Option::LightningRod)) {
		return false;
	}
	const auto i = state.checks.find(peer->id);
	if (i != end(state.checks)) {
		i->second.notifications.push_back(item->fullId());
		return true;
	}
	return IsStranger(peer);
}

void AddLetInAction(
		not_null<History*> history,
		const Ui::Menu::MenuCallback &addAction) {
	const auto peer = history->peer;
	if (IsStranger(peer) && !IsBlockedStranger(peer)) {
		addAction(
			Tr("Let in", "Впустить"),
			[=] { LetIn(peer); },
			&st::menuIconShowInChat);
	}
}

} // namespace Zengram
