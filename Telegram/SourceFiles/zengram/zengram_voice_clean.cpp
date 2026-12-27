/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "zengram/zengram_voice_clean.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Zengram {
namespace {

// All the counts below are in frames of 10 ms.
constexpr auto kFramesPerSecond = 100;
constexpr auto kLookaheadFrames = 150;

// A long pause becomes the end of a sound, 120 ms, one mixed frame and
// 80 ms before the next sound. Shorter pauses are left as they are.
constexpr auto kKeepAfterVoice = 12;
constexpr auto kKeepBeforeVoice = 8;
constexpr auto kMinCutFrames = 3;

constexpr auto kMinLevel = -99.f;
constexpr auto kUnknownVoiceLevel = -35.f;

// Everything this close to the background noise is a pause, but only if it
// is much quieter than the voice.
constexpr auto kAboveFloor = 9.f;
constexpr auto kBelowVoiceMin = 12.f;
constexpr auto kBelowVoiceMax = 32.f;
constexpr auto kFloorShare = 0.05f;
constexpr auto kFloorFade = 0.99875f; // About 8 seconds.

// The sound that changes less than that is a noise, not a voice.
constexpr auto kNoiseSpread = 8.f;

constexpr auto kVoiceLevelSpeed = 1.f / 150;
constexpr auto kVoiceLevelSpeedUp = 1.f / 20;
constexpr auto kVoiceFramesToTrust = 20;

constexpr auto kTargetLevel = -21.f;
constexpr auto kMaxGainLevel = 18.f;
constexpr auto kPeakLimit = 0.92f * 32767.f;
constexpr auto kGainStepUp = 1.02f;

[[nodiscard]] float LevelToGain(float level) {
	return std::pow(10.f, level / 20.f);
}

} // namespace

void VoiceTimeline::add(int64_t played, int64_t skippedTotal) {
	const auto lock = std::lock_guard(_mutex);
	_cuts.push_back({ played, skippedTotal });
}

int64_t VoiceTimeline::toMessage(int64_t played) const {
	const auto lock = std::lock_guard(_mutex);
	const auto after = std::upper_bound(
		_cuts.begin(),
		_cuts.end(),
		played,
		[](int64_t value, const Cut &cut) { return value < cut.played; });
	return (after == _cuts.begin())
		? played
		: (played + std::prev(after)->skippedTotal);
}

VoiceCleaner::VoiceCleaner(
	VoiceCleaning what,
	int frequency,
	int channels,
	int64_t startedAt,
	std::shared_ptr<VoiceTimeline> timeline)
: _what(what)
, _channels(std::max(channels, 1))
, _frameSamples(std::max(frequency / kFramesPerSecond, 1))
, _startedAt(startedAt)
, _timeline(std::move(timeline))
, _filterCoefficient(1.f / (1.f + (2.f * 3.14159265f * 120.f / frequency)))
, _voiceLevel(kUnknownVoiceLevel) {
}

int64_t VoiceCleaner::samplesIn(const std::vector<int16_t> &data) const {
	return int64_t(data.size()) / _channels;
}

void VoiceCleaner::push(const int16_t *data, int64_t samples) {
	if (_finished || samples <= 0) {
		return;
	}
	const auto frameSize = size_t(_frameSamples) * _channels;
	auto left = size_t(samples) * _channels;
	while (left > 0) {
		const auto part = std::min(left, frameSize - _input.size());
		_input.insert(_input.end(), data, data + part);
		data += part;
		left -= part;
		if (_input.size() == frameSize) {
			addFrame(std::exchange(_input, {}));
		}
	}
}

void VoiceCleaner::finish() {
	if (_finished) {
		return;
	}
	if (!_input.empty()) {
		addFrame(std::exchange(_input, {}));
	}
	if (!_started) {
		startWithLookahead();
	}
	if (!_delayed.empty()) {
		auto last = std::move(_delayed.front());
		_delayed.clear();
		const auto gain = last.gain;
		render(std::move(last), gain);
	}
	// The pause at the very end isn't needed at all.
	for (const auto &data : _pause) {
		_skipped += samplesIn(data);
	}
	if (!_pause.empty() && _timeline) {
		_timeline->add(_startedAt + _played, _skipped);
	}
	_pause.clear();
	_finished = true;
}

std::vector<int16_t> VoiceCleaner::take() {
	return std::exchange(_output, {});
}

void VoiceCleaner::addFrame(std::vector<int16_t> &&data) {
	auto frame = Frame{ .data = std::move(data) };
	measure(frame);
	if (_started) {
		process(std::move(frame));
		return;
	}
	_lookahead.push_back(std::move(frame));
	if (_lookahead.size() >= kLookaheadFrames) {
		startWithLookahead();
	}
}

void VoiceCleaner::measure(Frame &frame) {
	const auto samples = samplesIn(frame.data);
	auto energy = 0.f;
	auto from = frame.data.data();
	for (auto i = int64_t(); i != samples; ++i) {
		auto sum = 0.f;
		for (auto j = 0; j != _channels; ++j) {
			const auto value = int(*from++);
			frame.peak = std::max(frame.peak, std::abs(value));
			sum += value / 32768.f;
		}
		const auto input = sum / _channels;
		_filterOutput = _filterCoefficient
			* (_filterOutput + input - _filterInput);
		_filterInput = input;
		energy += _filterOutput * _filterOutput;
	}
	_energies[_energyIndex] = energy / std::max(samples, int64_t(1));
	_energyIndex = (_energyIndex + 1) % int(_energies.size());

	const auto average = (_energies[0] + _energies[1] + _energies[2]) / 3.f;
	frame.level = std::max(
		10.f * std::log10(average + 1e-10f),
		kMinLevel);
}

void VoiceCleaner::startWithLookahead() {
	_started = true;

	// These levels are counted once more in process(), that's fine: all of
	// them equally, and there is something to compare the first frame with.
	auto levels = std::vector<float>();
	levels.reserve(_lookahead.size());
	for (const auto &frame : _lookahead) {
		levels.push_back(frame.level);
		noteFloor(frame.level);
	}
	if (!levels.empty()) {
		std::sort(levels.begin(), levels.end());
		const auto low = levels[levels.size() / 20];
		const auto high = levels[(levels.size() * 9) / 10];
		if (high - low < kNoiseSpread) {
			_voiceLevel = std::max(high, kUnknownVoiceLevel);
		} else {
			_voiceLevel = high;

			auto sum = 0.f;
			auto count = 0;
			const auto silence = silenceLevel();
			for (const auto level : levels) {
				if (level > silence) {
					sum += level;
					++count;
				}
			}
			if (count > 0) {
				_voiceLevel = sum / count;
				_voiceFrames = count;
			}
		}
	}
	if (_what.liftQuiet && _voiceFrames >= kVoiceFramesToTrust) {
		_gain = LevelToGain(
			std::clamp(kTargetLevel - _voiceLevel, 0.f, kMaxGainLevel));
	}
	_gainFrom = _gain;

	for (auto &frame : std::exchange(_lookahead, {})) {
		process(std::move(frame));
	}
}

void VoiceCleaner::noteFloor(float level) {
	for (auto &count : _levels) {
		count *= kFloorFade;
	}
	const auto index = std::clamp(
		int(-level),
		0,
		int(_levels.size()) - 1);
	_levels[index] += 1.f;
}

float VoiceCleaner::floorLevel() const {
	auto total = 0.f;
	for (const auto count : _levels) {
		total += count;
	}
	auto quiet = 0.f;
	for (auto i = int(_levels.size()); i != 0;) {
		quiet += _levels[--i];
		if (quiet > total * kFloorShare) {
			return -float(i);
		}
	}
	return kMinLevel;
}

float VoiceCleaner::silenceLevel() const {
	return std::clamp(
		floorLevel() + kAboveFloor,
		_voiceLevel - kBelowVoiceMax,
		_voiceLevel - kBelowVoiceMin);
}

void VoiceCleaner::updateLevels(const Frame &frame) {
	if (frame.silent) {
		return;
	}
	const auto speed = (frame.level > _voiceLevel + 6.f)
		? kVoiceLevelSpeedUp
		: kVoiceLevelSpeed;
	_voiceLevel += (frame.level - _voiceLevel) * speed;
	++_voiceFrames;
}

void VoiceCleaner::updateGain(Frame &frame) {
	const auto level = (_voiceFrames >= kVoiceFramesToTrust)
		? std::clamp(kTargetLevel - _voiceLevel, 0.f, kMaxGainLevel)
		: 0.f;
	const auto limit = std::max(
		kPeakLimit / std::max(frame.peak, 1),
		1.f);
	_gain = std::min({ LevelToGain(level), _gain * kGainStepUp, limit });
	frame.gain = _gain;
}

void VoiceCleaner::process(Frame &&frame) {
	noteFloor(frame.level);
	frame.silent = (frame.level < silenceLevel());
	updateLevels(frame);
	if (_what.liftQuiet) {
		updateGain(frame);
	}
	if (!_delayed.empty()) {
		auto previous = std::move(_delayed.front());
		_delayed.clear();

		// Never louder than any of the two frames allows.
		const auto till = std::min(previous.gain, frame.gain);
		render(std::move(previous), till);
	}
	_delayed.push_back(std::move(frame));
}

void VoiceCleaner::render(Frame &&frame, float gainTill) {
	const auto gainFrom = std::exchange(_gainFrom, gainTill);
	if (gainFrom != 1.f || gainTill != 1.f) {
		const auto samples = samplesIn(frame.data);
		auto to = frame.data.data();
		for (auto i = int64_t(); i != samples; ++i) {
			const auto gain = gainFrom
				+ (gainTill - gainFrom) * (float(i) / samples);
			for (auto j = 0; j != _channels; ++j) {
				*to = int16_t(std::clamp(
					std::lround(*to * gain),
					-32768L,
					32767L));
				++to;
			}
		}
	}
	if (_what.skipPauses) {
		cutPauses(std::move(frame));
	} else {
		emitFrame(frame.data);
	}
}

void VoiceCleaner::cutPauses(Frame &&frame) {
	if (!frame.silent) {
		endPause();
		emitFrame(frame.data);
		return;
	} else if (++_silentFrames <= kKeepAfterVoice) {
		emitFrame(frame.data);
		return;
	}
	_pause.push_back(std::move(frame.data));

	constexpr auto kKeep = kKeepBeforeVoice + 1;
	if (!_cutting && _pause.size() >= kKeep + kMinCutFrames) {
		_cutting = true;
		_cutFrom = _pause.front();
	}
	while (_cutting && _pause.size() > kKeep) {
		_skipped += samplesIn(_pause.front());
		_pause.pop_front();
	}
}

void VoiceCleaner::endPause() {
	_silentFrames = 0;
	if (std::exchange(_cutting, false)) {
		if (_timeline) {
			_timeline->add(_startedAt + _played, _skipped);
		}
		// Go smoothly from the beginning of the pause to its end.
		auto &data = _pause.front();
		const auto samples = std::min(samplesIn(data), samplesIn(_cutFrom));
		for (auto i = int64_t(); i != samples; ++i) {
			const auto ratio = float(i) / samples;
			for (auto j = 0; j != _channels; ++j) {
				const auto index = i * _channels + j;
				data[index] = int16_t(std::lround(
					_cutFrom[index] * (1.f - ratio) + data[index] * ratio));
			}
		}
	}
	for (const auto &data : _pause) {
		emitFrame(data);
	}
	_pause.clear();
}

void VoiceCleaner::emitFrame(const std::vector<int16_t> &data) {
	_output.insert(_output.end(), data.begin(), data.end());
	_played += samplesIn(data);
}

} // namespace Zengram
