/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_rune_theme.h"

#include "apiwrap.h"
#include "base/call_delayed.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_drafts.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/notify/data_notify_settings.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "media/audio/media_audio_track.h"
#include "ui/effects/animations.h"
#include "ui/effects/ripple_animation.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/text/text.h"
#include "ui/text/text_entity.h"
#include "ui/ui_utility.h"
#include "ui/widgets/fields/input_field.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_look.h"
#include "zengram/zengram_rune_paint.h"
#include "zengram/zengram_runes.h"
#include "zengram/zengram_settings.h"

#include "styles/style_chat.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_window.h"

#include <QtGui/QAbstractTextDocumentLayout>
#include <QtGui/QTextBlock>
#include <QtGui/QTextDocument>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTextEdit>

namespace Zengram {
namespace {

using Look::Rune;
using Look::RuneEffect;
using RunePaint::Cell;
using RunePaint::Turn;

constexpr auto kBreathAfter = 60 * crl::time(1000);
constexpr auto kAppears = Turn{ .lead = 120, .toText = 420 };
constexpr auto kEdited = Turn{ .toRunes = 320, .toText = 380 };
constexpr auto kKept = Turn{ .toRunes = 320, .hold = 260, .toText = 420 };
constexpr auto kOpeningSpan = 240;
constexpr auto kOpeningLead = 60;
constexpr auto kOpeningStep = 45;
constexpr auto kOpeningMaxSteps = 16;
constexpr auto kOpeningGather = crl::time(250);
constexpr auto kOpeningWait = crl::time(3000);
constexpr auto kMaxTurnLength = 3000;
constexpr auto kMinCrumbleCells = 2;
constexpr auto kSnapshotFade = crl::time(260);
constexpr auto kFlightText = crl::time(640);
constexpr auto kTypedDuration = crl::time(600);
constexpr auto kTypedAtOnce = 3;
constexpr auto kTypedMax = 200;
constexpr auto kTypedSpread = 900;
constexpr auto kTypedStep = 30;
constexpr auto kSealDuration = crl::time(240);
constexpr auto kLargeSealDuration = crl::time(700);
constexpr auto kStoneVolume = 0.5;
constexpr auto kNearBellVolume = 0.4;

[[nodiscard]] bool Still() {
	return anim::Disabled();
}

struct TurnState {
	Turn turn;
	crl::time started = 0;
	std::unique_ptr<Ui::Text::String> old;
	std::vector<Cell> cells;
	QRect cellsFor;
	bool cellsOld = false;
};

struct Opening {
	History *history = nullptr;
	crl::time asked = 0;
	crl::time started = 0;
	int count = 0;
};

struct Flight {
	const HistoryItem *item = nullptr;
	QRect field; // Global.
};

struct FlightRequest {
	not_null<History*> history;
	TextWithTags text;
	not_null<QRect*> field;
};

struct State {
	RunePaint::Field field;
	bool oddTick = false;
	base::flat_map<
		not_null<const HistoryItem*>,
		std::unique_ptr<TurnState>> turns;
	Ui::Animations::Basic turning;
	Opening opening;
	Flight flight;
	rpl::event_stream<FlightRequest> flights;
	base::flat_map<QString, std::unique_ptr<Media::Audio::Track>> sounds;
};

[[nodiscard]] State &Instance() {
	static const auto result = new State(); // Must outlive all the widgets.
	return *result;
}

void PlaySound(const QString &name, float64 volume) {
	if (!RuneEffect(Rune::Sound)) {
		return;
	}
	auto &track = Instance().sounds[name];
	if (!track) {
		track = Media::Audio::Current().createTrack();
		track->fillFromFile(u":/sounds/%1.mp3"_q.arg(name));
	}
	const auto common = Core::App().settings().notificationsVolume() / 100.;
	track->playOnce(volume * common);
}

void UpdateTurns() {
	auto &state = Instance();
	const auto now = crl::now();
	for (auto i = begin(state.turns); i != end(state.turns);) {
		const auto item = i->first;
		const auto &entry = *i->second;
		const auto finished = Still()
			|| (now - entry.started >= RunePaint::TurnDuration(entry.turn));
		item->history()->owner().requestItemRepaint(item);
		if (finished) {
			i = state.turns.erase(i);
		} else {
			++i;
		}
	}
	if (state.turns.empty()) {
		state.turning.stop();
	}
}

void StartTurn(
		not_null<const HistoryItem*> item,
		const Turn &turn,
		std::unique_ptr<Ui::Text::String> old = nullptr,
		crl::time started = 0) {
	const auto &text = item->readableText().text;
	if (Still()
		|| item->isService()
		|| text.isEmpty()
		|| text.size() > kMaxTurnLength) {
		return;
	}
	auto &state = Instance();
	auto entry = std::make_unique<TurnState>();
	entry->turn = turn;
	entry->started = started ? started : crl::now();
	entry->old = std::move(old);
	state.turns[item] = std::move(entry);
	if (!state.turning.animating()) {
		state.turning.init(UpdateTurns);
		state.turning.start();
	}
	item->history()->owner().requestItemRepaint(item);
}

// The messages that are painted first after the chat is opened.
void CheckOpening(not_null<const HistoryItem*> item) {
	auto &opening = Instance().opening;
	if (!opening.history || opening.history != item->history()) {
		return;
	}
	const auto now = crl::now();
	if (!opening.started) {
		if (now - opening.asked > kOpeningWait) {
			opening = {};
			return;
		}
		opening.started = now;
	} else if (now - opening.started > kOpeningGather) {
		opening = {};
		return;
	}
	if (Instance().turns.contains(item)) {
		return;
	}
	const auto index = std::min(opening.count++, kOpeningMaxSteps);
	StartTurn(item, {
		.lead = kOpeningLead + index * kOpeningStep,
		.toText = kOpeningSpan,
	}, nullptr, opening.started);
}

class Falling final : public Ui::RpWidget {
public:
	explicit Falling(not_null<QWidget*> parent)
	: RpWidget(parent)
	, _animation([=] { step(); }) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
	}

	void add(
			QImage snapshot,
			QRect geometry,
			std::vector<RunePaint::Bit> bits) {
		_parts.push_back({
			.snapshot = std::move(snapshot),
			.geometry = geometry,
			.bits = std::move(bits),
			.started = crl::now(),
		});
		_parts.back().duration = std::max(
			crl::time(RunePaint::BitsDuration(_parts.back().bits)),
			kSnapshotFade);
		if (!_animation.animating()) {
			_animation.start();
		}
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto now = crl::now();
		const auto color = RuneColor();
		for (const auto &part : _parts) {
			const auto elapsed = now - part.started;
			if (elapsed < kSnapshotFade) {
				p.setOpacity(1. - elapsed / float64(kSnapshotFade));
				p.drawImage(part.geometry.topLeft(), part.snapshot);
				p.setOpacity(1.);
			}
			p.translate(part.geometry.topLeft());
			RunePaint::PaintBits(
				p,
				part.bits,
				int(elapsed),
				color,
				RuneUnit());
			p.translate(-part.geometry.topLeft());
		}
	}

private:
	struct Part {
		QImage snapshot;
		QRect geometry;
		std::vector<RunePaint::Bit> bits;
		crl::time started = 0;
		crl::time duration = 0;
	};

	void step() {
		const auto now = crl::now();
		_parts.erase(ranges::remove_if(_parts, [&](const Part &part) {
			return (now - part.started >= part.duration);
		}), end(_parts));
		if (_parts.empty()) {
			_animation.stop();
			hide();
			deleteLater();
		} else {
			update();
		}
	}

	std::vector<Part> _parts;
	Ui::Animations::Basic _animation;

};

[[nodiscard]] not_null<Falling*> FallingOver(not_null<QWidget*> window) {
	static auto current = QPointer<Falling>();
	if (!current || current->isHidden() || current->parentWidget() != window) {
		current = Ui::CreateChild<Falling>(window.get());
	}
	current->setGeometry(window->rect());
	current->show();
	current->raise();
	return current.data();
}

// Covers each new letter with the background of the field and a rune, then
// both fade away.
class TypedRunes final : public Ui::RpWidget {
public:
	TypedRunes(
		QWidget *parent,
		not_null<Ui::InputField*> field,
		const style::color &bg)
	: RpWidget(parent)
	, _field(field)
	, _bg(bg)
	, _animation([=] { step(); }) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		const auto viewport = field->rawTextEdit()->viewport();
		const auto resize = [=] {
			setGeometry(viewport->rect());
		};
		resize();
		field->sizeValue() | rpl::on_next([=](QSize) {
			crl::on_main(this, resize);
		}, lifetime());
		// The viewport moves its children when it is scrolled.
		for (const auto bar : {
			field->rawTextEdit()->verticalScrollBar(),
			field->rawTextEdit()->horizontalScrollBar(),
		}) {
			QObject::connect(bar, &QScrollBar::valueChanged, this, [=] {
				crl::on_main(this, resize);
			});
		}
		QObject::connect(
			field->rawTextEdit()->document(),
			&QTextDocument::contentsChange,
			this,
			[=] { changed(); });
		hide();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto edit = _field->rawTextEdit();
		const auto shift = QPointF(
			-edit->horizontalScrollBar()->value(),
			-edit->verticalScrollBar()->value());
		const auto now = crl::now();
		const auto color = RuneColor();
		for (const auto &letter : _letters) {
			const auto passed = now - letter.started;
			if (passed >= kTypedDuration) {
				continue;
			}
			const auto rect = letterRect(letter.position);
			if (rect.isEmpty()) {
				continue;
			}
			const auto part = std::clamp(
				passed / float64(kTypedDuration),
				0.,
				1.);
			const auto cell = rect.translated(shift);
			const auto cover = (part < 0.45) ? 1. : ((1. - part) / 0.55);
			p.setOpacity(cover);
			p.fillRect(cell, _bg);
			p.setOpacity(1.);
			if (passed >= 0) {
				RunePaint::Paint(p, {
					.rune = letter.rune,
					.center = cell.center(),
					.height = cell.height() * 0.6,
					.opacity = cover,
					.glow = (1. - part * 0.6),
				}, color);
			}
		}
	}

private:
	struct Letter {
		int position = 0;
		int rune = 0;
		crl::time started = 0;
	};

	[[nodiscard]] QRectF letterRect(int position) const {
		const auto document = _field->rawTextEdit()->document();
		const auto block = document->findBlock(position);
		const auto layout = block.isValid() ? block.layout() : nullptr;
		if (!layout) {
			return QRectF();
		}
		const auto inside = position - block.position();
		const auto line = layout->lineForTextPosition(inside);
		if (!line.isValid()) {
			return QRectF();
		}
		const auto from = line.cursorToX(inside);
		const auto till = line.cursorToX(inside + 1);
		const auto top = document->documentLayout()->blockBoundingRect(
			block).topLeft();
		return QRectF(
			top.x() + std::min(from, till),
			top.y() + line.y(),
			std::abs(till - from),
			line.height());
	}

	void changed() {
		const auto document = _field->rawTextEdit()->document();
		const auto was = std::exchange(_text, document->toRawText());
		if (was == _text) {
			return; // Only the formatting.
		}
		const auto common = int(std::min(was.size(), _text.size()));
		auto from = 0;
		while (from < common && was[from] == _text[from]) {
			++from;
		}
		auto tail = 0;
		while (tail < common - from
			&& was[was.size() - 1 - tail] == _text[_text.size() - 1 - tail]) {
			++tail;
		}
		const auto removed = int(was.size()) - from - tail;
		const auto added = int(_text.size()) - from - tail;
		_letters.erase(ranges::remove_if(_letters, [&](const Letter &letter) {
			return (letter.position >= from)
				&& (letter.position < from + removed);
		}), end(_letters));
		for (auto &letter : _letters) {
			if (letter.position >= from) {
				letter.position += added - removed;
			}
		}

		// A draft that is put into the field at once is not typed.
		const auto typed = (added <= kTypedAtOnce)
			|| (!removed && !was.isEmpty() && added <= kTypedMax);
		if (!RuneEffect(Rune::Typing)
			|| Still()
			|| !_field->isVisible()
			|| !added
			|| !typed) {
			return;
		}
		const auto now = crl::now();
		const auto step = std::min(kTypedStep, kTypedSpread / added);
		for (auto i = 0; i != added; ++i) {
			const auto ch = _text[from + i];
			if (!ch.isLetterOrNumber()) {
				continue;
			}
			_letters.push_back({
				.position = from + i,
				.rune = RunePaint::RuneFor(
					RunePaint::Mix(ch.unicode(), ++_seed)),
				.started = now + i * step,
			});
		}
		if (!_letters.empty() && !_animation.animating()) {
			show();
			raise();
			_animation.start();
		}
	}

	void step() {
		const auto now = crl::now();
		_letters.erase(ranges::remove_if(_letters, [&](const Letter &letter) {
			return (now - letter.started >= kTypedDuration);
		}), end(_letters));
		if (_letters.empty()) {
			_animation.stop();
			hide();
		} else {
			update();
		}
	}

	const not_null<Ui::InputField*> _field;
	const style::color _bg;
	std::vector<Letter> _letters;
	Ui::Animations::Basic _animation;
	QString _text;
	uint32 _seed = 0;

};

class LargeSeal final : public Ui::AbstractButton {
public:
	LargeSeal(
		QWidget *parent,
		RunePaint::Seal seal,
		bool closed,
		const QString &text)
	: AbstractButton(parent)
	, _seal(seal)
	, _closed(closed)
	, _text(text) {
		setClickedCallback([=] { hideAnimated(); });
		_shown.start([=] { update(); }, 0., 1., st::slideWrapDuration);
		_drawn.start([=] { update(); }, 0., 1., kLargeSealDuration);
		setAccessibleName(text);
		show();
		raise();
		setFocus();
	}

protected:
	void keyPressEvent(QKeyEvent *e) override {
		if (e->key() == Qt::Key_Escape) {
			hideAnimated();
		} else {
			AbstractButton::keyPressEvent(e);
		}
	}
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		p.setOpacity(_shown.value(_hiding ? 0. : 1.));
		auto bg = st::windowBg->c;
		bg.setAlphaF(0.95);
		p.fillRect(e->rect(), bg);

		const auto unit = RuneUnit();
		const auto size = std::min({
			240. * unit,
			width() * 0.6,
			height() * 0.6,
		});
		const auto center = QPointF(
			width() / 2.,
			height() / 2. - 24. * unit);
		const auto color = _closed ? RuneColor() : st::windowSubTextFg->c;
		const auto drawn = _drawn.value(1.);
		RunePaint::PaintSealRing(
			p,
			center,
			size * 0.44,
			_seal,
			color,
			(1. - drawn) * 0.5);
		RunePaint::PaintSeal(
			p,
			QRectF(
				center.x() - size * 0.2,
				center.y() - size * 0.3,
				size * 0.4,
				size * 0.6),
			_seal,
			color,
			_closed ? 1. : 0.,
			drawn);
		p.setFont(st::normalFont);
		p.setPen(st::windowFg);
		const auto textWidth = std::min(
			int(360 * unit),
			width() - 2 * st::boxRowPadding.left());
		p.drawText(
			QRect(
				(width() - textWidth) / 2,
				int(center.y() + size / 2. + 12. * unit),
				textWidth,
				height()),
			Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
			_text);
	}

private:
	void hideAnimated() {
		if (_hiding) {
			return;
		}
		_hiding = true;
		_shown.start([=] {
			update();
			if (!_shown.animating()) {
				hide();
				deleteLater();
			}
		}, 1., 0., st::slideWrapDuration);
	}

	const RunePaint::Seal _seal;
	const bool _closed = false;
	const QString _text;
	Ui::Animations::Simple _shown;
	Ui::Animations::Simple _drawn;
	bool _hiding = false;

};

[[nodiscard]] RunePaint::Seal SealOf(not_null<PeerData*> peer) {
	return RunePaint::SealFor(
		peerToUser(peer->id).bare,
		peer->session().userId().bare);
}

} // namespace

void StartRuneTheme(not_null<Main::Session*> session) {
	session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		auto &state = Instance();
		state.turns.remove(item);
		if (state.flight.item == item) {
			state.flight = {};
		}
	}, session->lifetime());

	session->api().sendActions(
	) | rpl::on_next([=] {
		PlaySound(u"rune_stone"_q, kStoneVolume);
	}, session->lifetime());

	session->lifetime().add([=] {
		auto &state = Instance();
		state.opening = {};
		state.flight = {};
		// No track may outlive the audio instance, others are made again.
		state.sounds.clear();
		for (auto i = begin(state.turns); i != end(state.turns);) {
			if (&i->first->history()->session() == session) {
				i = state.turns.erase(i);
			} else {
				++i;
			}
		}
	});
}

QColor RuneColor() {
	return st::windowActiveTextFg->c;
}

float64 RuneUnit() {
	return style::ConvertScale(100) / 100.;
}

bool RuneFieldAnimated() {
	return (RuneEffect(Rune::Field)
		|| RuneEffect(Rune::Wave)
		|| RuneEffect(Rune::Breathing))
		&& !Still()
		&& !PowerSaving::On(PowerSaving::kChatBackground);
}

bool RuneFieldTick() {
	auto &state = Instance();
	const auto now = crl::now();
	if (!RuneFieldAnimated()) {
		state.field.clear();
		return false;
	}
	state.field.breathe(
		(RuneEffect(Rune::Breathing)
			&& (now - Core::App().lastNonIdleTime() > kBreathAfter)),
		now);
	state.oddTick = !state.oddTick; // Runes flash slowly by themselves.
	return state.field.fast(now)
		|| (state.oddTick && RuneEffect(Rune::Field));
}

void PaintRuneField(QPainter &p, QSize fill, QRect clip) {
	const auto shown = RuneEffect(Rune::Field);
	const auto animated = RuneFieldAnimated();
	if (!shown && !animated) {
		return;
	}
	const auto now = animated ? crl::now() : crl::time(0);
	auto &field = Instance().field;
	if (!shown && !field.fast(now)) {
		return;
	}
	field.paint(
		p,
		fill,
		clip.intersected(QRect(QPoint(), fill)),
		RuneColor(),
		shown ? (Look::Current().runeFieldLight / 100.) : 0.,
		RuneUnit(),
		now);
}

void RuneLight(
		not_null<Window::SessionController*> controller,
		not_null<QWidget*> widget,
		QPointF center) {
	if (!RuneEffect(Rune::Wave) || !RuneFieldAnimated()) {
		return;
	}
	const auto content = controller->content();
	Instance().field.light(
		QSize(widget->width(), content->height()),
		center - QPointF(0, content->backgroundFromY()),
		crl::now());
}

void RuneLightEverywhere() {
	if (RuneEffect(Rune::Wave) && RuneFieldAnimated()) {
		Instance().field.light(QSize(), QPointF(), crl::now());
	}
}

void RuneMessageAppears(not_null<HistoryItem*> item, bool watched) {
	if (item->isService() || item->isScheduled()) {
		return;
	}
	if (RuneEffect(Rune::Messages)) {
		StartTurn(item, kAppears);
	}
	const auto history = item->history();
	if (watched
		&& !item->out()
		&& !history->owner().notifySettings().isMuted(history->peer)
		&& Core::App().settings().soundNotify()) {
		// The usual notification is not shown over an open chat.
		PlaySound(u"rune_bell"_q, kNearBellVolume);
	}
}

void RuneMessageEdited(not_null<HistoryItem*> item, const QString &newText) {
	const auto &was = item->readableText();
	if (!RuneEffect(Rune::Events)
		|| Still()
		|| item->isService()
		|| !item->mainView()
		|| was.text.isEmpty()
		|| was.text.size() > kMaxTurnLength
		|| item->originalText().text == newText) {
		return;
	}
	auto old = std::make_unique<Ui::Text::String>(st::msgMinWidth);
	old->setText(st::messageTextStyle, was.text, TextParseOptions{
		TextParseMultiline,
		0,
		0,
		Qt::LayoutDirectionAuto,
	});
	StartTurn(item, kEdited, std::move(old));
}

void RuneMessageKept(not_null<HistoryItem*> item) {
	if (RuneEffect(Rune::Events) && item->mainView()) {
		StartTurn(item, kKept);
	}
}

void RuneChatOpened(not_null<History*> history) {
	Instance().opening = (RuneEffect(Rune::Opening) && !Still())
		? Opening{ .history = history, .asked = crl::now() }
		: Opening();
}

bool RuneMessageTurns(not_null<const HistoryItem*> item) {
	return Instance().turns.contains(item);
}

bool PaintRuneMessage(
		QPainter &p,
		not_null<const HistoryItem*> item,
		QRect text,
		Fn<void(QPainter&, bool)> paint) {
	if (!Look::RuneTheme()) {
		return false;
	}
	CheckOpening(item);
	auto &turns = Instance().turns;
	const auto i = turns.find(item);
	if (i == end(turns)) {
		return false;
	}
	auto &entry = *i->second;
	const auto elapsed = int(crl::now() - entry.started);
	if (elapsed >= RunePaint::TurnDuration(entry.turn)) {
		return false; // It is removed in the next frame.
	}
	const auto old = entry.old
		&& RunePaint::TurnShowsOld(entry.turn, elapsed);
	const auto pen = p.pen();
	const auto draw = [&](QPainter &q, bool whole) {
		if (old) {
			q.setPen(pen);
			entry.old->draw(q, {
				.position = text.topLeft(),
				.availableWidth = text.width(),
			});
		} else {
			paint(q, whole);
		}
	};
	if (entry.cells.empty()
		|| entry.cellsOld != old
		|| entry.cellsFor != text) {
		entry.cells = RunePaint::ScanText([&](QPainter &q) {
			draw(q, true);
		}, QSize(text.x() + text.width(), text.y() + text.height()));
		entry.cellsFor = text;
		entry.cellsOld = old;
	}
	RunePaint::PaintTurn(
		p,
		entry.cells,
		entry.turn,
		elapsed,
		RuneColor(),
		[&](QPainter &q) { draw(q, false); });
	return true;
}

bool RuneCrumbles() {
	return RuneEffect(Rune::Events) && !Still();
}

bool RuneCrumble(
		not_null<QWidget*> window,
		not_null<const HistoryItem*> item,
		QRect geometry,
		Fn<void(QPainter&)> paint) {
	if (!RuneCrumbles()
		|| item->isService()
		|| item->readableText().text.isEmpty()) {
		return false;
	}
	const auto ratio = style::DevicePixelRatio();
	auto image = QImage(
		geometry.size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	const auto cells = RunePaint::ScanText(paint, geometry.size(), &image);
	const auto runes = ranges::count_if(cells, [](const Cell &cell) {
		return cell.rune >= 0;
	});
	if (runes < kMinCrumbleCells) {
		return false;
	}
	const auto &flight = Instance().flight;
	const auto flies = (flight.item == item.get()) && !flight.field.isEmpty();
	auto bits = flies
		? RunePaint::FlyingBits(
			cells,
			QRect(
				window->mapFromGlobal(flight.field.topLeft())
					- geometry.topLeft(),
				flight.field.size()),
			RuneUnit())
		: RunePaint::CrumbleBits(cells, RuneUnit());
	FallingOver(window)->add(std::move(image), geometry, std::move(bits));
	return true;
}

bool RuneFlies(not_null<const HistoryItem*> item) {
	return (Instance().flight.item == item.get());
}

void RuneFlightStarts(not_null<HistoryItem*> item) {
	if (!RuneCrumbles() || item->readableText().text.isEmpty()) {
		return;
	}
	const auto &text = item->readableText();
	auto &state = Instance();
	auto field = QRect();
	state.flights.fire({
		.history = item->history(),
		.text = {
			text.text,
			TextUtilities::ConvertEntitiesToTextTags(text.entities),
		},
		.field = &field,
	});
	state.flight = { .item = item, .field = field };
}

void RuneFlightEnds() {
	Instance().flight = {};
}

namespace {

void AppendLine(TextWithTags &to, const TextWithTags &line) {
	if (line.text.isEmpty()) {
		return;
	} else if (!to.text.isEmpty()) {
		to.text.append('\n');
	}
	const auto shift = int(to.text.size());
	to.text.append(line.text);
	for (auto tag : line.tags) {
		tag.offset += shift;
		to.tags.push_back(tag);
	}
}

} // namespace

void SetupRuneFlights(
		not_null<QWidget*> widget,
		Fn<History*()> history,
		Fn<Ui::InputField*()> field,
		Fn<void(TextWithTags)> setText) {
	// Several messages can be undone at once, their texts land together.
	const auto lifetime = Ui::CreateChild<rpl::lifetime>(widget.get());
	const auto landing = lifetime->make_state<std::vector<TextWithTags>>();
	Instance().flights.events(
	) | rpl::on_next([=](const FlightRequest &request) {
		const auto raw = field();
		if (request.history != history()
			|| !raw
			|| !raw->isVisible()
			|| !raw->empty()
			|| !request.field->isEmpty()) {
			return;
		}
		*request.field = QRect(
			raw->mapToGlobal(QPoint()),
			raw->size());
		landing->push_back(request.text);
		if (landing->size() > 1) {
			return;
		}
		const auto expected = request.history;
		const auto session = base::make_weak(&expected->session());
		base::call_delayed(kFlightText, widget, [=] {
			auto text = TextWithTags();
			for (const auto &part : base::take(*landing)) {
				AppendLine(text, part);
			}
			const auto now = field();
			if (now && history() == expected) {
				// Something could be typed already.
				AppendLine(text, now->getTextWithTags());
				setText(text);
			} else if (session) {
				// Another chat is opened, keep the text as a draft here.
				auto reply = FullReplyTo();
				auto suggest = SuggestOptions();
				auto webpage = Data::WebPageDraft();
				const auto draft = expected->localDraft(MsgId(), PeerId());
				if (draft) {
					reply = draft->reply;
					suggest = draft->suggest;
					webpage = draft->webpage;
					AppendLine(text, draft->textWithTags);
				}
				const auto end = int(text.text.size());
				expected->setLocalDraft(std::make_unique<Data::Draft>(
					text,
					reply,
					suggest,
					MessageCursor(end, end, Ui::kQFixedMax),
					webpage));
			}
		});
	}, *lifetime);
}

void SetupRuneTyping(
		not_null<Ui::InputField*> field,
		const style::color &bg) {
	Ui::CreateChild<TypedRunes>(
		field->rawTextEdit()->viewport(),
		field,
		bg);
}

bool RuneSealShown(PeerData *peer) {
	const auto user = peer ? peer->asUser() : nullptr;
	return user
		&& RuneEffect(Rune::Seal)
		&& !user->isSelf()
		&& !user->isBot()
		&& !user->isInaccessible()
		&& RunesAvailable(peer);
}

RuneSealButton::RuneSealButton(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RippleButton(parent, st::topBarSearch.ripple)
, _controller(controller) {
	resize(st::topBarSearch.width, st::topBarSearch.height);
	setAccessibleName(Tr("Chat seal", "Печать чата"));
	setClickedCallback([=] { showLarge(); });
}

void RuneSealButton::setPeer(PeerData *peer) {
	if (_peer == peer) {
		return;
	}
	_peer = peer;
	_peerLifetime.destroy();
	_closing.stop();
	if (!peer) {
		return;
	}
	_closed = RunesOn(peer);
	RunesOnValue(peer) | rpl::on_next([=](bool closed) {
		if (_closed != closed) {
			_closed = closed;
			_closing.start(
				[=] { update(); },
				closed ? 0. : 1.,
				closed ? 1. : 0.,
				kSealDuration);
		}
	}, _peerLifetime);
	update();
}

void RuneSealButton::paintEvent(QPaintEvent *e) {
	if (!_peer) {
		return;
	}
	auto p = QPainter(this);
	paintRipple(p, st::topBarSearch.rippleAreaPosition, nullptr);
	const auto closed = _closing.value(_closed ? 1. : 0.);
	const auto height = 26. * RuneUnit();
	RunePaint::PaintSeal(
		p,
		QRectF(
			(width() - height) / 2.,
			(this->height() - height) / 2.,
			height,
			height),
		SealOf(_peer),
		anim::color(
			isOver() ? st::menuIconFgOver : st::menuIconFg,
			st::windowActiveTextFg,
			closed),
		closed);
}

QImage RuneSealButton::prepareRippleMask() const {
	return Ui::RippleAnimation::EllipseMask(
		QSize(st::topBarSearch.rippleAreaSize, st::topBarSearch.rippleAreaSize));
}

QPoint RuneSealButton::prepareRippleStartPosition() const {
	const auto result = mapFromGlobal(QCursor::pos())
		- st::topBarSearch.rippleAreaPosition;
	const auto rect = QRect(
		QPoint(),
		QSize(st::topBarSearch.rippleAreaSize, st::topBarSearch.rippleAreaSize));
	return rect.contains(result) ? result : DisabledRippleStartPosition();
}

void RuneSealButton::showLarge() {
	if (!_peer) {
		return;
	}
	const auto window = _controller->widget()->bodyWidget();
	const auto seal = Ui::CreateChild<LargeSeal>(
		window,
		SealOf(_peer),
		_closed,
		Tr("The seal of this chat: your rune and the rune of %1 on one "
			"stave. The other side sees the same one in Zengram.",
			"Печать этой переписки: ваша руна и руна собеседника на одном "
			"стволе. %1 видит в Zengram такую же.").arg(_peer->shortName()));
	window->sizeValue() | rpl::on_next([=](QSize size) {
		seal->setGeometry(QRect(QPoint(), size));
	}, seal->lifetime());
}

} // namespace Zengram
