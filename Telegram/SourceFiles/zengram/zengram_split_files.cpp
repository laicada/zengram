/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_split_files.h"

#include "api/api_common.h"
#include "api/api_sending.h"
#include "apiwrap.h"
#include "base/call_delayed.h"
#include "base/platform/base_platform_info.h"
#include "base/random.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "data/data_channel.h"
#include "data/data_chat_participant_status.h"
#include "data/data_document_resolver.h"
#include "data/data_groups.h"
#include "data/data_histories.h"
#include "data/data_media_types.h"
#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "platform/platform_file_utilities.h"
#include "storage/file_upload.h"
#include "storage/localimageloader.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/text/format_values.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_account.h"
#include "zengram/zengram_ghost.h"
#include "zengram/zengram_settings.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QStorageInfo>

#include <deque>

#include "styles/style_menu_icons.h"

namespace Zengram {
namespace {

using State = SplitStatus::State;

// What is kept in the file of the account.
const auto kSends = u"split_sends"_q; // By the code of the file.
const auto kLoads = u"split_loads"_q; // By the key of the group.
const auto kSaved = u"split_saved"_q; // By the key of the group: the path.

// A part of this size can be sent and received without Premium.
constexpr auto kPartSize = kFileSizeLimit;

constexpr auto kTick = crl::time(1000);
constexpr auto kStartDelay = crl::time(15 * 1000);

// Nobody hurries here, so leave some air between the parts.
constexpr auto kNextPartDelay = crl::time(5 * 1000);
constexpr auto kSearchAgain = crl::time(60 * 1000);
constexpr auto kPerSearch = 100;
constexpr auto kSearchPages = 20;

// Any message can look like a part, so don't let a chat full of them make
// too many requests.
constexpr auto kSearchPause = crl::time(1000);
constexpr auto kSearchesWaiting = 30;
constexpr auto kPerDelete = 100;

// A file is forwarded in one go, unlike the parts of the original one.
constexpr auto kForwardWindow = TimeId(60);
constexpr auto kRetryDelays = std::array{
	crl::time(10 * 1000),
	crl::time(60 * 1000),
	crl::time(5 * 60 * 1000),
	crl::time(20 * 60 * 1000),
};

using GroupKey = std::pair<PeerId, uint64>;

// Tells apart the copies of one file forwarded by one person to one chat.
struct Forward {
	PeerId peer = 0;
	uint64 original = 0;
	TimeId date = 0;

	friend inline bool operator==(
		const Forward &,
		const Forward &) = default;
};

struct Send {
	SplitPart file; // The index is not used.
	QString path;
	qint64 modified = 0;
	PeerId peer = 0;
	PeerId sendAs = 0;
	FullReplyTo replyTo;
	std::optional<bool> silent;
	TimeId scheduled = 0;
	base::flat_map<int, MsgId> sent;

	FullMsgId local; // The part that is being uploaded or sent now.
	int localIndex = 0;
	crl::time nextTry = 0;
	int fails = 0;
	bool paused = false;
	bool check = false; // Whether the sent parts are still there.
	bool checking = false;
};

struct Load {
	GroupKey key;
	SplitPart file;
	Forward forward;
	uint64 id = 0; // The same file can be cancelled and started again.
	QString path;
	bool overwrite = false; // The user agreed to it in the save dialog.
	int64 partSize = 0;
	int joined = 0;

	FullMsgId item; // The part that is being loaded now.
	crl::time nextTry = 0;
	int fails = 0;
	bool paused = false;
	bool waiting = false;
	bool joining = false;
};

struct Search {
	crl::time finished = 0;
};

struct SearchRequest {
	GroupKey key;
	QString code;
	Fn<void(bool success)> done;
};

[[nodiscard]] uint64 ComputeGroupValue(const QString &code, PeerId from) {
	const auto hash = QCryptographicHash::hash(
		(code + ' ' + QString::number(from.value)).toLatin1(),
		QCryptographicHash::Sha256);
	auto result = uint64();
	memcpy(&result, hash.constData(), sizeof(result));
	return result ? result : 1;
}

// Ids of the groups made here, to tell them from albums.
[[nodiscard]] base::flat_set<uint64> &GroupValues() {
	static auto result = base::flat_set<uint64>();
	return result;
}

[[nodiscard]] std::vector<Forward> &Forwards() {
	static auto result = std::vector<Forward>();
	return result;
}

[[nodiscard]] uint64 ForwardGroupValue(const Forward &forward) {
	return ComputeGroupValue(
		u"%1 %2"_q.arg(forward.original).arg(forward.date),
		forward.peer);
}

[[nodiscard]] Forward FindForward(
		PeerId peer,
		uint64 original,
		TimeId date) {
	auto &all = Forwards();
	const auto i = ranges::find_if(all, [&](const Forward &entry) {
		return (entry.peer == peer)
			&& (entry.original == original)
			&& (std::abs(entry.date - date) <= kForwardWindow);
	});
	if (i != end(all)) {
		return *i;
	}
	all.push_back({ peer, original, date });
	return all.back();
}

[[nodiscard]] Forward SavedForward(const QJsonObject &load) {
	return {
		PeerId(PeerIdHelper{
			load.value(u"peer"_q).toString().toULongLong(),
		}),
		load.value(u"forward"_q).toString().toULongLong(),
		load.value(u"forward_date"_q).toInt(),
	};
}

[[nodiscard]] QString KeyText(const GroupKey &key) {
	return u"%1_%2"_q.arg(key.first.value).arg(key.second, 0, 16);
}

[[nodiscard]] std::optional<SplitPart> ParsePart(
		not_null<const HistoryItem*> item) {
	const auto media = item->media();
	const auto document = media ? media->document() : nullptr;
	return (document && media->canBeGrouped())
		? ParseSplitCaption(item->originalText().text)
		: std::nullopt;
}

[[nodiscard]] QString JoiningPath(const QString &path) {
	return path + u".zgpart"_q;
}

[[nodiscard]] QString LoadingPath(const QString &path, int index) {
	return SplitPartName(JoiningPath(path), index);
}

[[nodiscard]] QString FreePath(
		const QString &path,
		Fn<bool(const QString &path)> busy) {
	if (!busy(path)) {
		return path;
	}
	const auto info = QFileInfo(path);
	const auto suffix = info.suffix();
	const auto start = info.absolutePath()
		+ '/'
		+ info.completeBaseName();
	for (auto i = 2;; ++i) {
		const auto result = start
			+ u" (%1)"_q.arg(i)
			+ (suffix.isEmpty() ? QString() : ('.' + suffix));
		if (!busy(result)) {
			return result;
		}
	}
}

[[nodiscard]] QString PartCaption(const SplitPart &part) {
	auto result = Tr("Part %1 of %2.", "Часть %1 из %2."
	).arg(part.index).arg(part.count);
	if (part.index == 1) {
		result += '\n' + Tr(
			"The whole file is %1. Zengram joins it by itself. Without Zengram: download all the parts to one folder and open the first one (.001) in 7-Zip.",
			"Весь файл: %1. Zengram соберёт его сам. Без Zengram: скачайте все части в одну папку и откройте первую (.001) в 7-Zip."
		).arg(Ui::FormatSizeText(part.total));
	}
	return result + '\n' + SplitServiceLine(part);
}

void ShowToast(const QString &text) {
	if (const auto window = Core::App().activePrimaryWindow()) {
		window->uiShow()->showToast(text);
	}
}

class Manager final : public base::has_weak_ptr {
public:
	explicit Manager(not_null<Main::Session*> session);
	~Manager();

	void addSend(
		const Ui::PreparedFile &file,
		int64 size,
		const Api::SendAction &action);
	void itemCreated(
		not_null<HistoryItem*> item,
		const SplitPart &part,
		const GroupKey &key);

	[[nodiscard]] SplitStatus status(not_null<const HistoryItem*> item);
	void shown(not_null<const HistoryItem*> item);
	void clicked(not_null<HistoryItem*> item);
	void addActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item);

	void viewCreated(not_null<const HistoryView::Element*> view);
	void viewRemoved(not_null<const HistoryView::Element*> view);
	[[nodiscard]] bool hasView(not_null<const HistoryItem*> item) const;

private:
	[[nodiscard]] static GroupKey KeyOf(not_null<const HistoryItem*> item);

	void restore();
	void save(const Send &send);
	void save(const Load &load);
	void tick();
	void schedule();

	[[nodiscard]] Send *findSend(const QString &code, PeerId peer);
	void sendTick(Send &send);
	void checkSent(Send &send);
	void checkFirst(const QString &code, PeerId peerId, bool success);
	void sentChecked(
		const QString &code,
		PeerId peerId,
		bool success,
		bool deleted);
	[[nodiscard]] QString sendError(const Send &send) const;
	void sendNext(Send &send);
	void partSent(Send &send, int index, MsgId id);
	void sendFailed(Send &send);
	void pauseSend(Send &send, const QString &reason);
	void resumeSend(Send &send);
	void dropLocal(Send &send);
	void cancelSend(const QString &code);
	void confirmCancelSend(const QString &code);
	void itemRemoved(not_null<const HistoryItem*> item);

	void startLoad(not_null<HistoryItem*> item, bool choosePath);
	void startLoad(
		GroupKey key,
		SplitPart file,
		int64 partSize,
		const QString &path);
	[[nodiscard]] bool pathIsBusy(const QString &path) const;
	void loadTick(Load &load);
	void join(Load &load, const QString &from, int64 size, bool temporary);
	void loadFailed(Load &load);
	void pauseLoad(Load &load, const QString &reason = QString());
	void cancelLoad(GroupKey key);
	void finishLoad(GroupKey key);
	[[nodiscard]] DocumentData *loadingDocument(const Load &load) const;

	[[nodiscard]] HistoryItem *partItem(const GroupKey &key, int index) const;
	[[nodiscard]] int partsKnown(const GroupKey &key) const;
	void requestParts(
		const GroupKey &key,
		const QString &code,
		Fn<void(bool success)> done = nullptr);
	void requestNext();
	void requestPartsFrom(
		const SearchRequest &search,
		MsgId offsetId,
		int page);

	[[nodiscard]] QString savedPath(const GroupKey &key, int64 size);
	void repaint(const GroupKey &key);
	void repaint(const Send &send);
	[[nodiscard]] GroupKey keyOf(const Send &send) const;

	const not_null<Main::Session*> _session;
	std::vector<std::unique_ptr<Send>> _sends;
	base::flat_map<GroupKey, std::unique_ptr<Load>> _loads;
	base::flat_map<GroupKey, base::flat_map<int, FullMsgId>> _parts;
	base::flat_map<GroupKey, Search> _searches;
	std::deque<SearchRequest> _searchQueue;
	bool _searching = false;
	base::Timer _searchTimer;
	base::flat_map<
		not_null<const HistoryItem*>,
		base::flat_set<not_null<const HistoryView::Element*>>> _views;
	base::flat_set<QString> _copying; // Files that are being joined.
	uint64 _loadId = 0;
	base::flat_map<GroupKey, std::pair<QString, crl::time>> _savedCache;
	FullMsgId _removing;
	base::Timer _timer;
	rpl::lifetime _lifetime;

};

[[nodiscard]] base::flat_map<not_null<Main::Session*>, Manager*> &Managers() {
	static auto result = base::flat_map<
		not_null<Main::Session*>,
		Manager*>();
	return result;
}

[[nodiscard]] Manager *FindManager(not_null<Main::Session*> session) {
	const auto &all = Managers();
	const auto i = all.find(session);
	return (i != end(all)) ? i->second : nullptr;
}

Manager::Manager(not_null<Main::Session*> session)
: _session(session)
, _searchTimer([=] { requestNext(); })
, _timer([=] { tick(); }) {
	Managers().emplace(session, this);

	// So that the groups get the same keys as before, see FindForward().
	for (const auto &text : Texts(session, kLoads)) {
		const auto forward = SavedForward(
			QJsonDocument::fromJson(text.toUtf8()).object());
		if (forward.original && !ranges::contains(Forwards(), forward)) {
			Forwards().push_back(forward);
		}
	}

	const auto data = &session->data();
	data->itemIdChanged(
	) | rpl::on_next([=](const Data::Session::IdChange &change) {
		const auto old = FullMsgId(change.newId.peer, change.oldId);
		for (const auto &send : _sends) {
			if (send->local == old) {
				partSent(*send, send->localIndex, change.newId.msg);
				break;
			}
		}
		const auto item = data->message(change.newId);
		const auto part = (item && item->isRegular())
			? ParsePart(item)
			: std::nullopt;
		if (part && IsSplitGroup(item->groupId())) {
			_parts[KeyOf(item)][part->index] = change.newId;
		}
	}, _lifetime);

	data->itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		itemRemoved(item);
	}, _lifetime);

	session->uploader().documentFailed(
	) | rpl::on_next([=](const FullMsgId &id) {
		for (const auto &send : _sends) {
			if (send->local == id) {
				// Not inside of the uploader code.
				const auto code = send->file.code;
				const auto peer = send->peer;
				crl::on_main(this, [=] {
					const auto send = findSend(code, peer);
					if (send && send->local == id) {
						sendFailed(*send);
					}
				});
				break;
			}
		}
	}, _lifetime);

	data->documentLoadProgress(
	) | rpl::on_next([=](not_null<DocumentData*> document) {
		for (const auto &[key, load] : _loads) {
			if (loadingDocument(*load) == document) {
				repaint(key);
				break;
			}
		}
	}, _lifetime);

	base::call_delayed(kStartDelay, this, [=] {
		restore();
	});
}

Manager::~Manager() {
	Managers().remove(_session);
}

GroupKey Manager::KeyOf(not_null<const HistoryItem*> item) {
	return { item->history()->peer->id, item->groupId().raw() };
}

GroupKey Manager::keyOf(const Send &send) const {
	const auto from = send.sendAs
		? send.sendAs
		: PeerId(_session->userPeerId());
	for (const auto &[index, id] : send.sent) {
		// Posts and anonymous messages are from the chat itself.
		if (const auto item = _session->data().message(send.peer, id)) {
			return KeyOf(item);
		}
	}
	if (const auto item = _session->data().message(send.local)) {
		return KeyOf(item);
	}
	return { send.peer, ComputeGroupValue(send.file.code, from) };
}

void Manager::save(const Send &send) {
	auto sent = QJsonObject();
	for (const auto &[index, id] : send.sent) {
		sent.insert(QString::number(index), QString::number(id.bare));
	}
	auto object = QJsonObject{
		{ u"code"_q, send.file.code },
		{ u"count"_q, send.file.count },
		{ u"total"_q, QString::number(send.file.total) },
		{ u"path"_q, send.path },
		{ u"modified"_q, QString::number(send.modified) },
		{ u"peer"_q, QString::number(send.peer.value) },
		{ u"send_as"_q, QString::number(send.sendAs.value) },
		{ u"topic"_q, QString::number(send.replyTo.topicRootId.bare) },
		{
			u"reply_peer"_q,
			QString::number(send.replyTo.messageId.peer.value)
		},
		{
			u"reply"_q,
			QString::number(send.replyTo.messageId.msg.bare)
		},
		{
			u"sublist"_q,
			QString::number(send.replyTo.monoforumPeerId.value)
		},
		{ u"scheduled"_q, send.scheduled },
		{ u"paused"_q, send.paused },
		{ u"sent"_q, sent },
	};
	if (send.silent) {
		object.insert(u"silent"_q, *send.silent);
	}
	SetText(
		_session,
		kSends,
		send.file.code,
		QString::fromUtf8(
			QJsonDocument(object).toJson(QJsonDocument::Compact)));
}

void Manager::save(const Load &load) {
	const auto object = QJsonObject{
		{ u"peer"_q, QString::number(load.key.first.value) },
		{ u"group"_q, QString::number(load.key.second) },
		{ u"code"_q, load.file.code },
		{ u"count"_q, load.file.count },
		{ u"total"_q, QString::number(load.file.total) },
		{ u"part"_q, QString::number(load.partSize) },
		{
			u"forward"_q,
			QString::number(load.forward.original)
		},
		{ u"forward_date"_q, load.forward.date },
		{ u"path"_q, load.path },
		{ u"overwrite"_q, load.overwrite },
		{ u"joined"_q, load.joined },
		{ u"paused"_q, load.paused },
	};
	SetText(
		_session,
		kLoads,
		KeyText(load.key),
		QString::fromUtf8(
			QJsonDocument(object).toJson(QJsonDocument::Compact)));
}

void Manager::restore() {
	const auto parse = [](const QString &text) {
		return QJsonDocument::fromJson(text.toUtf8()).object();
	};
	const auto number = [](const QJsonObject &object, const QString &key) {
		return object.value(key).toString().toLongLong();
	};
	const auto id = [](const QJsonObject &object, const QString &key) {
		return PeerId(PeerIdHelper{
			object.value(key).toString().toULongLong(),
		});
	};
	const auto file = [&](const QJsonObject &object) {
		return SplitPart{
			.code = object.value(u"code"_q).toString(),
			.index = 1,
			.count = object.value(u"count"_q).toInt(),
			.total = number(object, u"total"_q),
		};
	};
	const auto valid = [](const SplitPart &file) {
		return ParseSplitCaption(SplitServiceLine(file)) == file;
	};
	for (const auto &text : Texts(_session, kSends)) {
		const auto object = parse(text);
		auto send = std::make_unique<Send>();
		send->file = file(object);
		send->path = object.value(u"path"_q).toString();
		send->modified = number(object, u"modified"_q);
		send->peer = id(object, u"peer"_q);
		send->sendAs = id(object, u"send_as"_q);
		send->replyTo.topicRootId = number(object, u"topic"_q);
		send->replyTo.monoforumPeerId = id(object, u"sublist"_q);
		send->replyTo.messageId = FullMsgId(
			id(object, u"reply_peer"_q),
			number(object, u"reply"_q));
		send->scheduled = object.value(u"scheduled"_q).toInt();
		send->paused = object.value(u"paused"_q).toBool();
		if (const auto silent = object.value(u"silent"_q); silent.isBool()) {
			send->silent = silent.toBool();
		}
		const auto sent = object.value(u"sent"_q).toObject();
		for (auto i = sent.begin(); i != sent.end(); ++i) {
			send->sent.emplace(
				i.key().toInt(),
				MsgId(i.value().toString().toLongLong()));
		}
		// The last part could be sent right before the exit.
		send->check = true;
		if (valid(send->file)
			&& send->peer
			&& !findSend(send->file.code, send->peer)) {
			_sends.push_back(std::move(send));
		}
	}
	for (const auto &text : Texts(_session, kLoads)) {
		const auto object = parse(text);
		auto load = std::make_unique<Load>();
		load->key = {
			id(object, u"peer"_q),
			object.value(u"group"_q).toString().toULongLong(),
		};
		load->file = file(object);
		load->id = ++_loadId;
		load->overwrite = object.value(u"overwrite"_q).toBool();
		load->forward = SavedForward(object);
		load->partSize = number(object, u"part"_q);
		load->path = object.value(u"path"_q).toString();
		load->joined = object.value(u"joined"_q).toInt();
		load->paused = object.value(u"paused"_q).toBool();
		if (valid(load->file)
			&& SplitSizesFit(load->file, load->partSize)
			&& !load->path.isEmpty()) {
			const auto key = load->key;
			_loads.emplace(key, std::move(load));
		}
	}
	for (const auto &send : _sends) {
		repaint(*send);
	}
	for (const auto &[key, load] : _loads) {
		repaint(key);
	}
	schedule();
}

void Manager::schedule() {
	const auto active = ranges::any_of(_sends, [](const auto &send) {
		return !send->paused || send->check;
	}) || ranges::any_of(_loads, [](const auto &pair) {
		return !pair.second->paused;
	});
	if (!active) {
		_timer.cancel();
	} else if (!_timer.isActive()) {
		_timer.callEach(kTick);
	}
}

void Manager::tick() {
	// Both lists may be changed by a tick.
	auto codes = std::vector<std::pair<QString, PeerId>>();
	for (const auto &send : _sends) {
		codes.emplace_back(send->file.code, send->peer);
	}
	for (const auto &[code, peer] : codes) {
		if (const auto send = findSend(code, peer)) {
			sendTick(*send);
		}
	}
	auto keys = std::vector<GroupKey>();
	for (const auto &[key, load] : _loads) {
		keys.push_back(key);
	}
	for (const auto &key : keys) {
		const auto i = _loads.find(key);
		if (i != end(_loads)) {
			loadTick(*i->second);
		}
	}
	schedule();
}

// --- Sending ---

Send *Manager::findSend(const QString &code, PeerId peer) {
	const auto i = ranges::find_if(_sends, [&](const auto &send) {
		return (send->file.code == code) && (send->peer == peer);
	});
	return (i != end(_sends)) ? i->get() : nullptr;
}

void Manager::addSend(
		const Ui::PreparedFile &file,
		int64 size,
		const Api::SendAction &action) {
	const auto &options = action.options;
	auto send = std::make_unique<Send>();
	send->file = {
		.code = GenerateSplitCode(),
		.index = 1,
		.count = SplitPartsCount(size, kPartSize),
		.total = size,
	};
	send->path = file.path;
	send->modified = QFileInfo(file.path).lastModified().toMSecsSinceEpoch();
	send->peer = action.history->peer->id;
	send->sendAs = options.sendAs ? options.sendAs->id : PeerId();
	send->replyTo = action.replyTo;
	send->silent = options.silent;
	send->scheduled = options.scheduled;
	_sends.push_back(std::move(send));

	const auto raw = _sends.back().get();
	save(*raw);
	sendNext(*raw);
	schedule();
}

void Manager::sendTick(Send &send) {
	if (send.checking || (send.paused && !send.check)) {
		return;
	} else if (send.local) {
		// The upload is watched by events, but it can fail right in the
		// call that starts it. Sending the message has no events.
		const auto item = _session->data().message(send.local);
		const auto media = item ? item->media() : nullptr;
		const auto document = media ? media->document() : nullptr;
		if (!document
			|| item->hasFailed()
			|| document->status == FileUploadFailed) {
			sendFailed(send);
		}
		return;
	} else if (send.nextTry > crl::now()
		|| !_session->data().peerLoaded(send.peer)) {
		return;
	} else if (send.check) {
		checkSent(send);
	} else {
		sendNext(send);
	}
}

void Manager::checkSent(Send &send) {
	const auto code = send.file.code;
	const auto peerId = send.peer;
	send.checking = true;

	// Finds the parts that were sent, but we were closed before we knew it.
	requestParts(keyOf(send), code, crl::guard(this, [=](bool success) {
		checkFirst(code, peerId, success);
	}));
}

void Manager::checkFirst(
		const QString &code,
		PeerId peerId,
		bool success) {
	const auto send = findSend(code, peerId);
	if (!send) {
		return;
	}
	// The scheduled messages have ids of their own.
	const auto i = ranges::find_if(send->sent, [](const auto &pair) {
		return IsServerMsgId(pair.second);
	});
	if (!success || i == end(send->sent)) {
		sentChecked(code, peerId, success, false);
		return;
	}
	// The search may be late, so ask for the message itself.
	const auto peer = _session->data().peer(peerId);
	const auto channel = peer->asChannel();
	const auto done = crl::guard(this, [=](
			const MTPmessages_Messages &result) {
		_session->data().processExistingMessages(channel, result);
		const auto found = result.match([](
				const MTPDmessages_messagesNotModified &) {
			return true;
		}, [](const auto &data) {
			return ranges::any_of(data.vmessages().v, [](
					const MTPMessage &message) {
				return message.type() != mtpc_messageEmpty;
			});
		});
		sentChecked(code, peerId, true, !found);
	});
	const auto fail = crl::guard(this, [=] {
		sentChecked(code, peerId, false, false);
	});
	const auto ids = MTP_vector<MTPInputMessage>(
		1,
		MTP_inputMessageID(MTP_int(i->second.bare)));
	if (channel) {
		_session->api().request(MTPchannels_GetMessages(
			channel->inputChannel(),
			ids
		)).done(done).fail(fail).send();
	} else {
		_session->api().request(MTPmessages_GetMessages(
			ids
		)).done(done).fail(fail).send();
	}
}

void Manager::sentChecked(
		const QString &code,
		PeerId peerId,
		bool success,
		bool deleted) {
	const auto send = findSend(code, peerId);
	if (!send) {
		return;
	}
	send->checking = false;
	if (!success) {
		// Nothing is known, so don't send anything twice.
		send->nextTry = crl::now() + kSearchAgain;
		return;
	}
	send->check = false;
	if (deleted) {
		cancelSend(code); // The file was deleted from the chat.
	}
}

QString Manager::sendError(const Send &send) const {
	const auto peer = _session->data().peer(send.peer);
	const auto error = Data::RestrictionError(
		peer,
		ChatRestriction::SendFiles);
	return error
		? error.text
		: (!Data::CanSend(peer, ChatRestriction::SendFiles, false)
			|| peer->slowmodeApplied()
			|| peer->starsPerMessageChecked() > 0)
		? Tr(
			"Sending is paused: big files can't be sent to this chat now.",
			"Отправка на паузе: в этот чат сейчас нельзя отправлять большие файлы.")
		: QString();
}

void Manager::sendNext(Send &send) {
	auto index = 1;
	while (index <= send.file.count && send.sent.contains(index)) {
		++index;
	}
	if (index > send.file.count) {
		const auto key = keyOf(send);
		const auto code = send.file.code;
		const auto info = QFileInfo(send.path);
		if (info.isFile()
			&& (info.size() != send.file.total
				|| (info.lastModified().toMSecsSinceEpoch()
					!= send.modified))) {
			ShowToast(Tr(
				"%1 was changed while it was being sent, better send it again.",
				"Файл %1 изменился во время отправки, лучше отправить его ещё раз."
			).arg(info.fileName()));
		}
		SetText(_session, kSaved, KeyText(key), send.path);
		_savedCache.remove(key);
		SetText(_session, kSends, code, QString());
		_sends.erase(ranges::remove_if(_sends, [&](const auto &entry) {
			return entry.get() == &send;
		}), end(_sends));
		repaint(key);
		return;
	}
	const auto info = QFileInfo(send.path);
	if (!info.isFile()
		|| info.size() != send.file.total
		|| info.lastModified().toMSecsSinceEpoch() != send.modified) {
		pauseSend(send, Tr(
			"Sending is paused: the file was changed or moved.",
			"Отправка на паузе: файл изменили или переместили."));
		return;
	}

	auto part = send.file;
	part.index = index;
	const auto owner = &_session->data();
	const auto peer = owner->peer(send.peer);

	if (const auto error = sendError(send); !error.isEmpty()) {
		// Find it out before two gigabytes are uploaded, not after.
		pauseSend(send, error);
		return;
	} else if (!QFile(send.path).open(QIODevice::ReadOnly)) {
		if (send.sent.empty()) {
			pauseSend(send, Tr(
				"The file can't be opened.",
				"Файл не открывается."));
		} else {
			sendFailed(send); // Another program could lock it for a while.
		}
		return;
	}

	auto options = Api::SendOptions();
	options.sendAs = send.sendAs ? owner->peer(send.sendAs).get() : nullptr;
	options.scheduled = (send.scheduled > base::unixtime::now())
		? send.scheduled
		: 0;
	options.silent = (index > 1) ? true : send.silent; // One sound.
	ApplyGhostSchedule(options, peer, true);

	auto replyTo = send.replyTo;
	if (index > 1) {
		replyTo = FullReplyTo{
			.topicRootId = send.replyTo.topicRootId,
			.monoforumPeerId = send.replyTo.monoforumPeerId,
		};
	}
	if (replyTo.topicRootId && !replyTo.messageId) {
		replyTo.messageId = FullMsgId(send.peer, replyTo.topicRootId);
	}

	const auto id = base::RandomValue<uint64>();
	const auto name = SplitPartName(info.fileName(), index);
	const auto mime = u"application/octet-stream"_q;
	const auto size = SplitPartSize(part, kPartSize);
	auto file = std::make_shared<FilePrepareResult>(FilePrepareDescriptor{
		.id = id,
		.type = SendMediaType::File,
		.to = FileLoadTo(send.peer, options, replyTo, MsgId()),
		.caption = TextWithTags{ PartCaption(part) },
	});
	file->filepath = send.path;
	file->filename = name;
	file->filemime = mime;
	file->filesize = size;
	file->sliceOffset = int64(index - 1) * kPartSize;
	file->forceFile = true;
	file->document = MTP_document(
		MTP_flags(0),
		MTP_long(id),
		MTP_long(0),
		MTP_bytes(),
		MTP_int(base::unixtime::now()),
		MTP_string(mime),
		MTP_long(size),
		MTP_vector<MTPPhotoSize>(1, MTP_photoSizeEmpty(MTP_string())),
		MTPVector<MTPVideoSize>(),
		MTP_int(_session->mainDcId()),
		MTP_vector<MTPDocumentAttribute>(
			1,
			MTP_documentAttributeFilename(MTP_string(name))));

	// The local message finds this entry by itself, see itemCreated().
	const auto code = send.file.code;
	const auto peerId = send.peer;
	send.localIndex = index;
	Api::SendConfirmedFile(_session, file);
	const auto still = findSend(code, peerId);
	if (still && !still->local && !still->sent.contains(index)) {
		sendFailed(*still);
	}
}

void Manager::partSent(Send &send, int index, MsgId id) {
	send.sent[index] = id;
	if (send.localIndex == index) {
		send.local = FullMsgId();
		send.localIndex = 0;
	}
	send.fails = 0;
	send.nextTry = crl::now() + kNextPartDelay;
	save(send);
	repaint(send);
}

void Manager::dropLocal(Send &send) {
	const auto id = base::take(send.local);
	send.localIndex = 0;
	if (!id) {
		return;
	}
	_session->uploader().cancel(id);
	if (const auto item = _session->data().message(id)) {
		const auto history = item->history();
		_removing = id;
		_session->data().destroyMessageWithCacheCleanup(item);
		_removing = FullMsgId();
		history->requestChatListMessage();
		_session->data().sendHistoryChangeNotifications();
	}
}

void Manager::sendFailed(Send &send) {
	dropLocal(send);
	if (send.fails >= int(kRetryDelays.size())) {
		pauseSend(send, Tr(
			"Sending of a big file is paused because of errors.",
			"Отправка большого файла на паузе из-за ошибок."));
		return;
	}
	send.nextTry = crl::now() + kRetryDelays[send.fails++];
	send.check = true;
	repaint(send);
	schedule();
}

void Manager::pauseSend(Send &send, const QString &reason) {
	send.paused = true;
	dropLocal(send);
	save(send);
	repaint(send);
	if (!reason.isEmpty()) {
		const auto code = send.file.code;
		if (send.sent.empty()) {
			// There is nothing in the chat to continue it from.
			cancelSend(code);
			ShowToast(Tr(
				"The file was not sent.",
				"Файл не отправлен."));
		} else {
			ShowToast(reason);
		}
	}
}

void Manager::resumeSend(Send &send) {
	send.paused = false;
	send.fails = 0;
	send.nextTry = 0;
	send.check = true;
	save(send);
	repaint(send);
	schedule();
}

void Manager::cancelSend(const QString &code) {
	const auto i = ranges::find_if(_sends, [&](const auto &send) {
		return (send->file.code == code);
	});
	if (i == end(_sends)) {
		return;
	}
	const auto send = std::move(*i);
	_sends.erase(i);
	SetText(_session, kSends, code, QString());
	dropLocal(*send);
}

void Manager::confirmCancelSend(const QString &code) {
	const auto window = Core::App().activePrimaryWindow();
	if (!window) {
		return;
	}
	window->uiShow()->showBox(Ui::MakeConfirmBox({
		.text = Tr(
			"Stop sending and delete the parts that are already sent?",
			"Остановить отправку и удалить уже отправленные части?"),
		.confirmed = crl::guard(this, [=](Fn<void()> close) {
			close();
			const auto i = ranges::find_if(_sends, [&](const auto &send) {
				return (send->file.code == code);
			});
			if (i == end(_sends)) {
				return;
			}
			const auto owner = &_session->data();
			const auto peerId = (*i)->peer;
			auto ids = MessageIdsList();
			auto unloaded = QVector<MTPint>();
			auto lost = false;
			for (const auto &[index, id] : (*i)->sent) {
				const auto fullId = FullMsgId(peerId, id);
				if (owner->message(fullId)) {
					ids.push_back(fullId);
				} else if (IsServerMsgId(id)) {
					unloaded.push_back(MTP_int(id.bare));
				} else {
					lost = true;
				}
			}
			cancelSend(code);
			if (!ids.empty()) {
				owner->histories().deleteMessages(ids, true);
				owner->sendHistoryChangeNotifications();
			}
			const auto history = owner->history(peerId);
			for (auto j = 0; j < unloaded.size(); j += kPerDelete) {
				owner->histories().deleteMessages(
					history,
					unloaded.mid(j, kPerDelete),
					true);
			}
			if (lost) {
				ShowToast(Tr(
					"Some parts could be left in the scheduled messages, delete them there.",
					"Часть файла могла остаться в отложенных сообщениях, удалите её там."));
			}
		}),
		.confirmText = Tr("Delete", "Удалить"),
	}));
}

void Manager::itemRemoved(not_null<const HistoryItem*> item) {
	const auto id = item->fullId();
	if (IsSplitGroup(item->groupId())) {
		const auto i = _parts.find(KeyOf(item));
		if (i != end(_parts)) {
			for (auto j = begin(i->second); j != end(i->second); ++j) {
				if (j->second == id) {
					// There can be another copy of the same part.
					const auto index = j->first;
					const auto group = _session->data().groups().find(item);
					const auto another = [&]() -> HistoryItem* {
						for (const auto &entry : group
							? group->items
							: HistoryItemsList()) {
							const auto part = (entry != item)
								&& entry->isRegular()
								? ParsePart(entry)
								: std::nullopt;
							if (part && part->index == index) {
								return entry;
							}
						}
						return nullptr;
					}();
					if (another) {
						j->second = another->fullId();
					} else {
						i->second.erase(j);
					}
					break;
				}
			}
			if (i->second.empty()) {
				_parts.erase(i);
			}
		}
	}
	if (id == _removing) {
		return;
	}
	for (const auto &send : _sends) {
		if (send->local == id) {
			// The user cancelled this part or deleted the whole file. If
			// the first parts are still there, it can be continued.
			const auto code = send->file.code;
			const auto peer = send->peer;
			crl::on_main(this, [=] {
				const auto send = findSend(code, peer);
				if (!send || send->local != id) {
					return;
				}
				_session->uploader().cancel(id);
				send->local = FullMsgId();
				send->localIndex = 0;
				if (send->sent.empty()) {
					cancelSend(code);
				} else {
					pauseSend(*send, QString());
				}
			});
			return;
		} else if (send->peer == id.peer
			&& ranges::contains(
				send->sent,
				id.msg,
				[](const auto &pair) { return pair.second; })) {
			// Either deleted or just unloaded from the memory.
			send->check = true;
			schedule();
			return;
		}
	}
}

void Manager::itemCreated(
		not_null<HistoryItem*> item,
		const SplitPart &part,
		const GroupKey &key) {
	const auto regular = item->isRegular();
	if (regular) {
		auto &id = _parts[key][part.index];
		if (!id || !_session->data().message(id)) {
			id = item->fullId();
		}
	}
	if (!item->out() && !item->isPost()) {
		return;
	}
	const auto send = findSend(part.code, key.first);
	if (!send) {
		return;
	} else if (item->isSending()) {
		if (send->localIndex == part.index && !send->local) {
			send->local = item->fullId();
		}
	} else if (regular
		&& !item->Has<HistoryMessageForwarded>()) {
		const auto i = send->sent.find(part.index);
		if (i == end(send->sent)) {
			partSent(*send, part.index, item->id);
		} else if (!IsServerMsgId(i->second)) {
			i->second = item->id; // It was scheduled and is sent now.
			save(*send);
		}
	}
}

// --- Downloading ---

HistoryItem *Manager::partItem(const GroupKey &key, int index) const {
	const auto i = _parts.find(key);
	if (i == end(_parts)) {
		return nullptr;
	}
	const auto j = i->second.find(index);
	return (j != end(i->second))
		? _session->data().message(j->second)
		: nullptr;
}

int Manager::partsKnown(const GroupKey &key) const {
	const auto i = _parts.find(key);
	return (i != end(_parts)) ? int(i->second.size()) : 0;
}

void Manager::requestParts(
		const GroupKey &key,
		const QString &code,
		Fn<void(bool success)> done) {
	const auto same = [&](const SearchRequest &entry) {
		return (entry.key == key);
	};
	if (!done && ranges::any_of(_searchQueue, same)) {
		return;
	}
	_searches[key];
	if (done) {
		// Something waits for it, unlike a file that was just seen.
		_searchQueue.push_front({ key, code, std::move(done) });
	} else {
		_searchQueue.push_back({ key, code });
	}
	if (!_searching && !_searchTimer.isActive()) {
		_searchTimer.callOnce(0);
	}
}

void Manager::requestNext() {
	if (_searching || _searchQueue.empty()) {
		return;
	}
	const auto search = std::move(_searchQueue.front());
	_searchQueue.pop_front();
	if (!_session->data().peerLoaded(search.key.first)) {
		_searches[search.key].finished = crl::now();
		if (!_searchQueue.empty()) {
			_searchTimer.callOnce(0);
		}
		if (search.done) {
			search.done(false);
		}
		return;
	}
	_searching = true;
	requestPartsFrom(search, 0, 0);
}

void Manager::requestPartsFrom(
		const SearchRequest &search,
		MsgId offsetId,
		int page) {
	const auto finish = [=](bool success) {
		_searches[search.key].finished = crl::now();
		_searching = false;
		_searchTimer.callOnce(kSearchPause);
		repaint(search.key);
		if (search.done) {
			search.done(success);
		}
	};
	const auto peer = _session->data().peer(search.key.first);
	_session->api().request(MTPmessages_Search(
		MTP_flags(0),
		peer->input(),
		MTP_string(search.code),
		MTP_inputPeerEmpty(),
		MTPInputPeer(), // saved_peer_id
		MTPVector<MTPReaction>(), // saved_reaction
		MTPint(), // top_msg_id
		MTP_inputMessagesFilterDocument(),
		MTP_int(0), // min_date
		MTP_int(0), // max_date
		MTP_int(offsetId),
		MTP_int(0), // add_offset
		MTP_int(kPerSearch),
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done(crl::guard(this, [=](const MTPmessages_Messages &result) {
		_session->data().processExistingMessages(
			peer->asChannel(),
			result);
		auto count = 0;
		auto minId = MsgId();
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			for (const auto &message : data.vmessages().v) {
				const auto id = IdFromMessage(message);
				minId = minId ? std::min(minId, id) : id;
				++count;
			}
		});
		if (count == kPerSearch
			&& minId != offsetId
			&& page + 1 < kSearchPages) {
			requestPartsFrom(search, minId, page + 1);
		} else {
			// The parts that were found register themselves on the main
			// queue, let them do it first.
			crl::on_main(this, [=] { finish(true); });
		}
	})).fail(crl::guard(this, [=](const MTP::Error &) {
		finish(false);
	})).send();
}

void Manager::startLoad(not_null<HistoryItem*> item, bool choosePath) {
	const auto file = ParsePart(item);
	if (!file) {
		return;
	} else if (!item->allowsMediaDownloadControls()) {
		ShowToast(Tr(
			"Saving is forbidden in this chat.",
			"В этом чате сохранять файлы запрещено."));
		return;
	}
	const auto key = KeyOf(item);

	// Any part but the last one tells the size of the parts.
	const auto partSize = [=]() -> int64 {
		const auto i = _parts.find(key);
		if (i != end(_parts)) {
			for (const auto &[index, id] : i->second) {
				const auto item = _session->data().message(id);
				const auto media = item ? item->media() : nullptr;
				const auto document = media ? media->document() : nullptr;
				if (index < file->count && document) {
					return document->size;
				}
			}
		}
		return 0;
	}();
	if (!partSize) {
		requestParts(key, file->code);
		ShowToast(Tr(
			"Looking for the other parts, try again in a moment.",
			"Ищу остальные части, попробуйте через пару секунд."));
		return;
	} else if (!SplitSizesFit(*file, partSize)) {
		ShowToast(Tr(
			"The parts of this file don't fit together.",
			"Части этого файла не подходят друг к другу."));
		return;
	}

	const auto name = SplitFileName(item);
	const auto weak = base::make_weak(this);
	const auto session = _session;
	// The dialog runs its own event loop, see DocumentSaveClickHandler.
	InvokeQueued(qApp, crl::guard(this, [=] {
		const auto path = FileNameForSave(
			session,
			tr::lng_save_file(tr::now),
			FileDialog::AllFilesFilter(),
			u"file"_q,
			name,
			choosePath,
			QDir());
		const auto strong = weak.get();
		if (strong && !path.isEmpty()) {
			strong->startLoad(key, *file, partSize, path);
		}
	}));
}

void Manager::startLoad(
		GroupKey key,
		SplitPart file,
		int64 partSize,
		const QString &path) {
	if (_loads.contains(key)) {
		return;
	}
	const auto free = FreePath(path, [&](const QString &candidate) {
		return pathIsBusy(candidate)
			|| (candidate != path && QFileInfo::exists(candidate));
	});

	// Each part is first loaded near the file and then appended to it.
	const auto storage = QStorageInfo(QFileInfo(path).absolutePath());
	const auto needed = file.total + partSize;
	if (storage.isValid() && storage.bytesAvailable() < needed) {
		ShowToast(Tr(
			"Not enough space on the disk: %1 is needed.",
			"На диске не хватает места: нужно %1."
		).arg(Ui::FormatSizeText(needed)));
		return;
	}
	auto load = std::make_unique<Load>();
	load->key = key;
	load->file = file;
	const auto &forwards = Forwards();
	const auto i = ranges::find_if(forwards, [&](const Forward &forward) {
		return (forward.peer == key.first)
			&& (ForwardGroupValue(forward) == key.second);
	});
	if (i != end(forwards)) {
		load->forward = *i;
	}
	load->id = ++_loadId;
	load->partSize = partSize;
	load->path = free;

	// If it is there already, it was chosen in the save dialog.
	load->overwrite = (free == path) && QFileInfo::exists(path);
	save(*load);
	const auto raw = load.get();
	_loads.emplace(key, std::move(load));
	loadTick(*raw);
	repaint(key);
	schedule();
}

bool Manager::pathIsBusy(const QString &path) const {
	const auto joining = JoiningPath(path);
	return QFileInfo::exists(joining)
		|| _copying.contains(joining)
		|| ranges::any_of(_loads, [&](const auto &pair) {
			return !pair.second->path.compare(path, Qt::CaseInsensitive);
		});
}

DocumentData *Manager::loadingDocument(const Load &load) const {
	const auto item = _session->data().message(load.item);
	const auto media = item ? item->media() : nullptr;
	return media ? media->document() : nullptr;
}

void Manager::loadTick(Load &load) {
	if (load.paused || load.joining) {
		return;
	} else if (load.joined == load.file.count) {
		finishLoad(load.key);
		return;
	}
	const auto index = load.joined + 1;
	const auto temporary = LoadingPath(load.path, index);
	auto part = load.file;
	part.index = index;
	const auto size = SplitPartSize(part, load.partSize);

	if (load.item) {
		const auto document = loadingDocument(load);
		if (document && document->loading()) {
			return;
		}
		load.item = FullMsgId();
		if (QFileInfo(temporary).size() == size) {
			join(load, temporary, size, true);
		} else if (document && document->cancelled()) {
			pauseLoad(load); // From the list of downloads, for example.
		} else {
			loadFailed(load);
		}
		return;
	} else if (load.nextTry > crl::now()) {
		return;
	}

	const auto item = partItem(load.key, index);
	const auto media = item ? item->media() : nullptr;
	const auto document = media ? media->document() : nullptr;
	if (!document) {
		if (!load.waiting) {
			load.waiting = true;
			repaint(load.key);
		}
		const auto &search = _searches[load.key];
		if (!search.finished
			|| (search.finished + kSearchAgain < crl::now())) {
			requestParts(load.key, load.file.code);
		}
		return;
	}
	if (load.waiting) {
		load.waiting = false;
		repaint(load.key);
	}
	if (document->size != size) {
		pauseLoad(load, Tr(
			"The parts of this file don't fit together.",
			"Части этого файла не подходят друг к другу."));
		return;
	}
	const auto existing = document->filepath(true);
	if (!existing.isEmpty() && QFileInfo(existing).size() == size) {
		join(load, existing, size, (existing == temporary));
		return;
	} else if (document->loading()) {
		return; // Someone downloads this part separately.
	}
	load.item = item->fullId();
	document->save(item->fullId(), temporary, LoadFromCloudOrLocal, false);
	repaint(load.key);
}

void Manager::join(
		Load &load,
		const QString &from,
		int64 size,
		bool temporary) {
	load.joining = true;
	repaint(load.key);

	const auto key = load.key;
	const auto id = load.id;
	const auto to = JoiningPath(load.path);
	const auto offset = load.joined * load.partSize;
	const auto weak = base::make_weak(this);
	_copying.emplace(to);
	crl::async([=] {
		const auto success = AppendSplitPart(from, to, offset, size, temporary);
		crl::on_main(weak, [=] {
			const auto strong = weak.get();
			strong->_copying.remove(to);
			const auto i = strong->_loads.find(key);
			if (i == end(strong->_loads) || i->second->id != id) {
				// Cancelled while the part was being copied.
				QFile::remove(to);
				return;
			}
			auto &load = *i->second;
			load.joining = false;
			if (success) {
				++load.joined;
				load.fails = 0;
				strong->save(load);
				strong->loadTick(load);
			} else if (QFileInfo(to).size() < offset) {
				load.joined = 0;
				strong->pauseLoad(load, Tr(
					"The unfinished file is gone, downloading starts over.",
					"Недокачанный файл пропал, загрузка начнётся сначала."));
			} else {
				strong->pauseLoad(load, Tr(
					"Could not write the file. Check the space on the disk.",
					"Не удалось записать файл. Проверьте место на диске."));
			}
			strong->repaint(key);
		});
	});
}

void Manager::loadFailed(Load &load) {
	if (load.fails >= int(kRetryDelays.size())) {
		pauseLoad(load, Tr(
			"Downloading of a big file is paused because of errors.",
			"Загрузка большого файла на паузе из-за ошибок."));
		return;
	}
	load.nextTry = crl::now() + kRetryDelays[load.fails++];
	repaint(load.key);
}

void Manager::pauseLoad(Load &load, const QString &reason) {
	load.paused = true;
	load.waiting = false;
	const auto document = load.item ? loadingDocument(load) : nullptr;
	load.item = FullMsgId();
	if (document) {
		document->cancel();
	}
	save(load);
	repaint(load.key);
	if (!reason.isEmpty()) {
		ShowToast(reason);
	}
}

void Manager::cancelLoad(GroupKey key) {
	const auto i = _loads.find(key);
	if (i == end(_loads)) {
		return;
	}
	const auto load = std::move(i->second);
	_loads.erase(i);
	SetText(_session, kLoads, KeyText(key), QString());
	const auto document = load->item ? loadingDocument(*load) : nullptr;
	if (document) {
		document->cancel();
	}
	QFile::remove(LoadingPath(load->path, load->joined + 1));
	if (!load->joining) { // Otherwise it is removed after copying.
		QFile::remove(JoiningPath(load->path));
	}
	repaint(key);
}

void Manager::finishLoad(GroupKey key) {
	const auto i = _loads.find(key);
	Assert(i != end(_loads));

	auto &load = *i->second;
	const auto from = JoiningPath(load.path);
	auto path = load.path;
	if (QFileInfo(from).size() != load.file.total) {
		load.joined = 0;
		pauseLoad(load, Tr(
			"The file was joined with an error, download it again.",
			"Файл собрался с ошибкой, скачайте его ещё раз."));
		return;
	}
	auto old = QString();
	if (QFileInfo::exists(path)) {
		if (load.overwrite) {
			old = FreePath(path + u".zgold"_q, [](const QString &path) {
				return QFileInfo::exists(path);
			});
			if (!QFile::rename(path, old)) {
				pauseLoad(load, Tr(
					"Could not write the file, it is open in another program.",
					"Не удалось записать файл, он открыт в другой программе."));
				return;
			}
		} else {
			// It appeared here while the parts were being downloaded.
			path = FreePath(path, [](const QString &path) {
				return QFileInfo::exists(path);
			});
		}
	}
	if (!QFile::rename(from, path)) {
		if (!old.isEmpty()) {
			QFile::rename(old, path);
		}
		pauseLoad(load, Tr(
			"Could not write the file.",
			"Не удалось записать файл."));
		return;
	}
	if (!old.isEmpty()) {
		QFile::remove(old);
	}
	Platform::File::PostprocessDownloaded(QFileInfo(path).absoluteFilePath());
	_loads.erase(i);
	SetText(_session, kLoads, KeyText(key), QString());
	SetText(_session, kSaved, KeyText(key), path);
	_savedCache.remove(key);
	repaint(key);
	ShowToast(Tr("%1 is downloaded.", "Файл %1 скачан.").arg(
		QFileInfo(path).fileName()));
}

QString Manager::savedPath(const GroupKey &key, int64 size) {
	// This is asked on each repaint, don't touch the disk that often.
	constexpr auto kCheckEach = crl::time(5000);
	const auto now = crl::now();
	const auto i = _savedCache.find(key);
	if (i != end(_savedCache) && i->second.second > now) {
		return i->second.first;
	}
	auto path = Text(_session, kSaved, KeyText(key));
	if (!path.isEmpty()) {
		const auto info = QFileInfo(path);
		if (!info.isFile() || info.size() != size) {
			path = QString();
		}
	}
	_savedCache[key] = { path, now + kCheckEach };
	return path;
}

// --- Interface ---

void Manager::viewCreated(not_null<const HistoryView::Element*> view) {
	const auto item = view->data();
	_views[item].emplace(view);

	const auto group = _session->data().groups().find(item);
	if (!group) {
		return;
	}
	const auto first = group->items.front();
	if (first == item
		|| (hasView(first) && first->id < item->id)
		|| !ranges::contains(group->items, item)) {
		return;
	}
	// The file is shown at this part from now on. Not right here, because
	// this view is still being created.
	crl::on_main(this, [=, id = item->fullId()] {
		if (const auto item = _session->data().message(id)) {
			_session->data().groups().refreshMessage(item);
		}
	});
}

void Manager::viewRemoved(not_null<const HistoryView::Element*> view) {
	const auto i = _views.find(view->data());
	if (i != end(_views)) {
		i->second.remove(view);
		if (!i->second.empty()) {
			return;
		}
		_views.erase(i);
	}
	const auto group = _session->data().groups().find(view->data());
	if (!group || group->items.front() != view->data()) {
		return;
	}
	// The other parts are still on the screen: show the file at one of
	// them. Not right here, because this view is being destroyed.
	const auto another = ranges::find_if(group->items, [&](
			not_null<HistoryItem*> item) {
		return hasView(item);
	});
	if (another != end(group->items)) {
		crl::on_main(this, [=, id = (*another)->fullId()] {
			if (const auto item = _session->data().message(id)) {
				_session->data().groups().refreshMessage(item);
			}
		});
	}
}

bool Manager::hasView(not_null<const HistoryItem*> item) const {
	return _views.contains(item);
}

SplitStatus Manager::status(not_null<const HistoryItem*> item) {
	const auto part = ParsePart(item);
	if (!part) {
		return {};
	}
	const auto key = KeyOf(item);
	auto result = SplitStatus{
		.total = part->total,
		.count = part->count,
	};
	if (const auto send = findSend(part->code, key.first)) {
		const auto local = _session->data().message(send->local);
		const auto media = local ? local->media() : nullptr;
		const auto document = media ? media->document() : nullptr;
		const auto current = (document && document->uploading())
			? int64(document->uploadingData->offset)
			: 0;
		result.state = send->paused ? State::SendPaused : State::Sending;
		result.done = std::min(
			int64(send->sent.size()) * kPartSize + current,
			result.total);
		result.part = std::min(int(send->sent.size()) + 1, result.count);
		return result;
	}
	const auto i = _loads.find(key);
	if (i != end(_loads)) {
		const auto &load = *i->second;
		const auto document = load.item ? loadingDocument(load) : nullptr;
		result.state = load.paused
			? State::LoadPaused
			: load.joining
			? State::Joining
			: load.waiting
			? State::LoadWaiting
			: State::Loading;
		result.done = std::min(
			load.joined * load.partSize
				+ (document ? document->loadOffset() : 0),
			result.total);
		result.part = std::min(load.joined + 1, result.count);
		return result;
	}
	if (!savedPath(key, part->total).isEmpty()) {
		result.state = State::Saved;
		return result;
	}
	const auto j = _searches.find(key);
	const auto known = partsKnown(key);
	if (known >= part->count || (j != end(_searches) && j->second.finished)) {
		result.known = known;
	}
	return result;
}

void Manager::shown(not_null<const HistoryItem*> item) {
	const auto part = ParsePart(item);
	if (!part || !item->isRegular()) {
		return;
	}
	const auto key = KeyOf(item);
	if (partsKnown(key) < part->count
		&& !_searches.contains(key)
		&& (_searchQueue.size() < kSearchesWaiting)
		&& !findSend(part->code, key.first)) {
		requestParts(key, part->code);
	}
}

void Manager::clicked(not_null<HistoryItem*> item) {
	const auto part = ParsePart(item);
	if (!part) {
		return;
	}
	const auto key = KeyOf(item);
	const auto send = findSend(part->code, key.first);
	const auto i = _loads.find(key);
	const auto load = (i != end(_loads)) ? i->second.get() : nullptr;
	switch (status(item).state) {
	case State::Ready: startLoad(item, false); break;
	case State::Loading:
	case State::LoadWaiting: pauseLoad(*load); break;
	case State::LoadPaused: {
		load->paused = false;
		load->fails = 0;
		load->nextTry = 0;
		save(*load);
		repaint(key);
		schedule();
	} break;
	case State::Joining: break;
	case State::Saved: {
		const auto window = Core::App().activePrimaryWindow();
		const auto controller = window
			? window->sessionController()
			: nullptr;
		if (controller) {
			Data::LaunchWithWarning(
				controller->uiShow(),
				savedPath(key, part->total),
				item);
		}
	} break;
	case State::Sending: {
		if (send->sent.empty()) {
			confirmCancelSend(send->file.code);
		} else {
			pauseSend(*send, QString());
		}
	} break;
	case State::SendPaused: resumeSend(*send); break;
	}
}

void Manager::addActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item) {
	const auto part = ParsePart(item);
	if (!part) {
		return;
	}
	const auto key = KeyOf(item);
	const auto id = item->fullId();
	const auto click = crl::guard(this, [=] {
		if (const auto item = _session->data().message(id)) {
			clicked(item);
		}
	});
	const auto pause = Tr("Pause", "Пауза");
	const auto proceed = Tr("Continue", "Продолжить");
	const auto addCancelLoad = [&] {
		menu->addAction(
			tr::lng_context_cancel_download(tr::now),
			crl::guard(this, [=] { cancelLoad(key); }),
			&st::menuIconCancel);
	};
	const auto addCancelSend = [&] {
		menu->addAction(
			Tr("Cancel sending", "Отменить отправку"),
			crl::guard(this, [=, code = part->code] {
				confirmCancelSend(code);
			}),
			&st::menuIconCancel);
	};
	const auto state = status(item).state;
	switch (state) {
	case State::Ready: {
		menu->addAction(
			Tr("Save the whole file as...", "Сохранить файл целиком как..."),
			crl::guard(this, [=] {
				if (const auto item = _session->data().message(id)) {
					startLoad(item, true);
				}
			}),
			&st::menuIconDownload);
	} break;
	case State::Loading:
	case State::LoadWaiting:
	case State::LoadPaused: {
		menu->addAction(
			(state == State::LoadPaused) ? proceed : pause,
			click,
			(state == State::LoadPaused)
				? &st::menuIconDownload
				: &st::menuIconBlock);
		addCancelLoad();
	} break;
	case State::Joining: addCancelLoad(); break;
	case State::Saved: {
		menu->addAction(
			(Platform::IsMac()
				? tr::lng_context_show_in_finder(tr::now)
				: tr::lng_context_show_in_folder(tr::now)),
			crl::guard(this, [=, total = part->total] {
				const auto saved = savedPath(key, total);
				if (!saved.isEmpty()) {
					File::ShowInFolder(saved);
				}
			}),
			&st::menuIconShowInFolder);
	} break;
	case State::Sending:
	case State::SendPaused: {
		const auto send = findSend(part->code, key.first);
		if (!send->sent.empty()) {
			menu->addAction(
				(state == State::SendPaused) ? proceed : pause,
				click,
				(state == State::SendPaused)
					? &st::menuIconDownload
					: &st::menuIconBlock);
		}
		addCancelSend();
	} break;
	}
}

void Manager::repaint(const GroupKey &key) {
	const auto i = _parts.find(key);
	if (i == end(_parts)) {
		return;
	}
	for (const auto &[index, id] : i->second) {
		if (const auto item = _session->data().message(id)) {
			// Repaints the leader of the group.
			_session->data().requestItemRepaint(item);
			return;
		}
	}
}

void Manager::repaint(const Send &send) {
	if (const auto item = _session->data().message(send.local)) {
		_session->data().requestItemRepaint(item);
	} else {
		repaint(keyOf(send));
	}
}

} // namespace

void StartSplitFiles(not_null<Main::Session*> session) {
	session->lifetime().make_state<Manager>(session);
}

void SendSplitFiles(Ui::PreparedList &list, const Api::SendAction &action) {
	const auto peer = action.history->peer;
	const auto session = &peer->session();
	const auto limit = session->premium()
		? kFileSizePremiumLimit
		: kFileSizeLimit;
	const auto manager = FindManager(session);
	if (!manager || !Enabled(Option::SplitFiles)) {
		return;
	}
	const auto &options = action.options;
	const auto error = [&](const Ui::PreparedFile &file, int64 size) {
		return peer->slowmodeApplied()
			? Tr(
				"Files over the limit can't be sent here because of slow mode.",
				"Файл больше предела здесь не отправить: включён медленный режим.")
			: (peer->starsPerMessageChecked() > 0)
			? Tr(
				"Files over the limit can't be sent here: each part would be paid.",
				"Файл больше предела здесь не отправить: платить пришлось бы за каждую часть.")
			: (options.shortcutId
				|| options.welcomeTemplate
				|| options.price
				|| options.suggest
				|| options.scheduleRepeatPeriod
				|| file.ttlSeconds
				|| action.replaceMediaOf)
			? Tr(
				"Files over the limit can't be sent this way.",
				"Файл больше предела так не отправить.")
			: (SplitPartsCount(size, kPartSize) > kSplitMaxParts)
			? Tr("This file is too big.", "Этот файл слишком большой.")
			: QString();
	};
	auto big = std::vector<Ui::PreparedFile>();
	for (auto i = begin(list.files); i != end(list.files);) {
		if (!i->path.isEmpty() && QFileInfo(i->path).size() > limit) {
			big.push_back(std::move(*i));
			i = list.files.erase(i);
		} else {
			++i;
		}
	}
	for (auto &file : big) {
		const auto size = QFileInfo(file.path).size();
		if (const auto text = error(file, size); !text.isEmpty()) {
			ShowToast(text);
			continue;
		}
		if (!file.caption.text.isEmpty()) {
			// The parts have captions of their own.
			auto message = Api::MessageToSend(action);
			message.action.clearDraft = false;
			message.textWithTags = std::move(file.caption);
			session->api().sendMessage(std::move(message));
		}
		manager->addSend(file, size, action);
	}
}

MessageGroupId SplitGroupFor(not_null<HistoryItem*> item) {
	if (item->isAdminLogEntry()
		|| !(item->isRegular() || item->isScheduled() || item->isSending())) {
		return {};
	}
	const auto part = ParsePart(item);
	if (!part) {
		return {};
	}
	// A code can be copied by someone else, but not the sender.
	const auto original = ComputeGroupValue(part->code, item->from()->id);
	const auto peer = item->history()->peer;
	const auto value = item->Has<HistoryMessageForwarded>()
		? ForwardGroupValue(FindForward(peer->id, original, item->date()))
		: original;
	GroupValues().emplace(value);
	const auto manager = FindManager(&peer->session());
	if (!manager) {
	} else if (item->isSending()) {
		// This one is waited for right in sendNext().
		manager->itemCreated(item, *part, { peer->id, value });
	} else {
		// The message is not registered yet.
		crl::on_main(manager, [=, id = item->fullId()] {
			if (const auto item = peer->owner().message(id)) {
				manager->itemCreated(item, *part, { peer->id, value });
			}
		});
	}
	return MessageGroupId::FromRaw(peer->id, value, item->isScheduled());
}

bool IsSplitGroup(const MessageGroupId &groupId) {
	return !groupId.empty() && GroupValues().contains(groupId.raw());
}

void SplitViewCreated(not_null<const HistoryView::Element*> view) {
	const auto item = view->data();
	if (!IsSplitGroup(item->groupId())) {
		return;
	} else if (const auto manager = FindManager(&item->history()->session())) {
		manager->viewCreated(view);
	}
}

void SplitViewRemoved(not_null<const HistoryView::Element*> view) {
	const auto item = view->data();
	if (!IsSplitGroup(item->groupId())) {
		return;
	} else if (const auto manager = FindManager(&item->history()->session())) {
		manager->viewRemoved(view);
	}
}

bool SplitHasView(not_null<const HistoryItem*> item) {
	const auto manager = FindManager(&item->history()->session());
	return manager && manager->hasView(item);
}

bool IsSplitPart(not_null<const HistoryItem*> item) {
	return IsSplitGroup(item->groupId());
}

QString SplitFileName(not_null<const HistoryItem*> item) {
	const auto part = ParsePart(item);
	const auto media = item->media();
	const auto document = media ? media->document() : nullptr;
	return !document
		? QString()
		: part
		? SplitWholeName(document->filename(), part->index)
		: document->filename();
}

bool IsSplitContinuation(not_null<const HistoryItem*> item) {
	const auto part = IsSplitPart(item) ? ParsePart(item) : std::nullopt;
	return part && (part->index > 1);
}

SplitStatus ComputeSplitStatus(not_null<const HistoryItem*> item) {
	const auto manager = FindManager(&item->history()->session());
	return manager ? manager->status(item) : SplitStatus();
}

void SplitFileShown(not_null<const HistoryItem*> item) {
	if (const auto manager = FindManager(&item->history()->session())) {
		manager->shown(item);
	}
}

void SplitFileClicked(not_null<HistoryItem*> item) {
	if (const auto manager = FindManager(&item->history()->session())) {
		manager->clicked(item);
	}
}

void AddSplitFileActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item) {
	if (!IsSplitPart(item)) {
		return;
	} else if (const auto manager = FindManager(&item->history()->session())) {
		manager->addActions(menu, item);
	}
}

} // namespace Zengram
