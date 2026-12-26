/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_closed_runes.h"

#include "base/random.h"
#include "base/timer.h"
#include "base/timer_rpl.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"

namespace Zengram {
namespace {

constexpr auto kFirstRune = ushort(0x16A0);
constexpr auto kRunesCount = 64;

// The same rhythm as in the closed part of the site.
constexpr auto kFadeOut = crl::time(700);
constexpr auto kFadeIn = crl::time(1000);
constexpr auto kPauseMin = crl::time(900);
constexpr auto kPauseMax = crl::time(2100);
constexpr auto kWaveStep = crl::time(45);
constexpr auto kTextTick = crl::time(4000);

// In a text of this length some rune changes after every pause, in a
// shorter one less often, but at least after each fourth one.
constexpr auto kBusyLength = 80;
constexpr auto kQuietLength = 20;

[[nodiscard]] bool GoodForChange(ushort code) {
	// Too small or too wide ones.
	constexpr auto kSkip = std::array{
		ushort(0x16B2),
		ushort(0x16C1),
		ushort(0x16CC),
		ushort(0x16CD),
		ushort(0x16D8),
	};
	return !ranges::contains(kSkip, code);
}

[[nodiscard]] QChar OtherRune(QChar than, Fn<bool(QChar)> fits = nullptr) {
	auto good = std::vector<QChar>();
	auto fitting = std::vector<QChar>();
	for (auto i = 0; i != kRunesCount; ++i) {
		const auto ch = QChar(ushort(kFirstRune + i));
		if (ch != than && GoodForChange(ch.unicode())) {
			good.push_back(ch);
			if (fits && fits(ch)) {
				fitting.push_back(ch);
			}
		}
	}
	const auto &from = fitting.empty() ? good : fitting;
	return from[base::RandomIndex(int(from.size()))];
}

class ClosedRunes final : public Ui::RpWidget {
public:
	ClosedRunes(
		QWidget *parent,
		const QString &text,
		const style::font &font,
		const style::color &color,
		rpl::producer<> waves);

	QString accessibilityName() override;

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;

private:
	struct Rune {
		QChar now;
		QChar next; // Null while the rune is not changing.
		crl::time started = 0;
		int left = 0;
		int top = 0;
		int width = 0;
		int word = 0;
	};

	void scheduleTick();
	void tick();
	void wave();
	void change(Rune &rune, crl::time when);
	[[nodiscard]] bool advance(crl::time now);

	const QString _text;
	const style::font _font;
	const style::color _color;
	std::vector<Rune> _runes;
	base::Timer _timer;
	Ui::Animations::Basic _animation;

};

ClosedRunes::ClosedRunes(
	QWidget *parent,
	const QString &text,
	const style::font &font,
	const style::color &color,
	rpl::producer<> waves)
: RpWidget(parent)
, _text(text)
, _font(font)
, _color(color)
, _timer([=] { tick(); }) {
	auto word = 0;
	for (const auto ch : text) {
		if (ch == ' ') {
			++word;
		} else {
			_runes.push_back({
				.now = ch,
				.width = _font->width(ch),
				.word = word,
			});
		}
	}
	_animation.init([=](crl::time now) {
		const auto active = advance(now);
		update();
		return active;
	});
	if (waves) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
	} else {
		waves = events() | rpl::filter([](not_null<QEvent*> e) {
			return (e->type() == QEvent::Enter)
				|| (e->type() == QEvent::MouseButtonPress);
		}) | rpl::to_empty;
	}
	std::move(waves) | rpl::on_next([=] {
		wave();
	}, lifetime());
	scheduleTick();
}

QString ClosedRunes::accessibilityName() {
	return _text;
}

int ClosedRunes::resizeGetHeight(int newWidth) {
	auto left = 0;
	auto top = 0;
	for (auto i = begin(_runes); i != end(_runes);) {
		const auto till = std::find_if(i, end(_runes), [&](const Rune &rune) {
			return (rune.word != i->word);
		});
		auto width = 0;
		for (auto j = i; j != till; ++j) {
			width += j->width;
		}
		if (left > 0 && left + width > newWidth) {
			left = 0;
			top += _font->height;
		}
		for (; i != till; ++i) {
			i->left = left;
			i->top = top;
			left += i->width;
		}
		left += _font->spacew;
	}
	return top + _font->height;
}

void ClosedRunes::scheduleTick() {
	_timer.callOnce(
		kPauseMin + base::RandomIndex(int(kPauseMax - kPauseMin) + 1));
}

void ClosedRunes::tick() {
	scheduleTick();

	const auto count = int(_runes.size());
	if (!count
		|| anim::Disabled()
		|| !isVisible()
		|| !window()->isActiveWindow()
		|| (base::RandomIndex(kBusyLength)
			>= std::max(count, kQuietLength))) {
		return;
	}
	change(_runes[base::RandomIndex(count)], crl::now());
}

void ClosedRunes::wave() {
	if (anim::Disabled()) {
		return;
	}
	auto when = crl::now();
	for (auto &rune : _runes) {
		change(rune, when);
		when += kWaveStep;
	}
}

void ClosedRunes::change(Rune &rune, crl::time when) {
	if (!rune.next.isNull()) {
		return;
	}
	// The width is of the very first rune here, so the text stays even.
	rune.next = OtherRune(rune.now, [&](QChar ch) {
		const auto width = _font->width(ch);
		return (width >= rune.width * 0.62) && (width <= rune.width * 1.12);
	});
	rune.started = when;
	if (!_animation.animating()) {
		_animation.start();
	}
}

bool ClosedRunes::advance(crl::time now) {
	auto active = false;
	for (auto &rune : _runes) {
		if (rune.next.isNull()) {
			continue;
		} else if (anim::Disabled()
			|| now - rune.started >= kFadeOut + kFadeIn) {
			rune.now = base::take(rune.next);
		} else {
			active = true;
		}
	}
	return active;
}

void ClosedRunes::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.setFont(_font);
	p.setPen(_color);
	const auto now = crl::now();
	const auto paint = [&](const Rune &rune, QChar ch, float64 opacity) {
		if (opacity <= 0.) {
			return;
		}
		p.setOpacity(opacity);
		p.drawText(
			rune.left + (rune.width - _font->width(ch)) / 2,
			rune.top + _font->ascent,
			QString(ch));
	};
	for (const auto &rune : _runes) {
		const auto passed = rune.next.isNull() ? 0 : (now - rune.started);
		if (passed < kFadeOut) {
			const auto t = std::max(passed / float64(kFadeOut), 0.);
			paint(rune, rune.now, 1. - t * t);
		} else {
			const auto t = std::min(
				(passed - kFadeOut) / float64(kFadeIn),
				1.);
			paint(rune, rune.next, 1. - (1. - t) * (1. - t));
		}
	}
}

} // namespace

object_ptr<Ui::RpWidget> MakeClosedRunes(
		QWidget *parent,
		const QString &text,
		const style::font &font,
		const style::color &color,
		rpl::producer<> waves) {
	return object_ptr<ClosedRunes>(
		parent,
		text,
		font,
		color,
		std::move(waves));
}

rpl::producer<QString> ClosedRunesValue(const QString &text) {
	return [=](auto consumer) {
		auto lifetime = rpl::lifetime();
		const auto current = lifetime.make_state<QString>(text);
		consumer.put_next_copy(*current);
		base::timer_each(kTextTick) | rpl::on_next([=] {
			if (current->isEmpty() || anim::Disabled()) {
				return;
			}
			auto &ch = (*current)[base::RandomIndex(int(current->size()))];
			if (ch != ' ') {
				ch = OtherRune(ch);
				consumer.put_next_copy(*current);
			}
		}, lifetime);
		return lifetime;
	};
}

} // namespace Zengram
