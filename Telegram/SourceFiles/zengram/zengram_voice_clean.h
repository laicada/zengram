/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace Zengram {

// Voice messages without pauses: while a message is being decoded, long
// pauses are cut down to a short one and a quiet voice is made louder.
// The file stays as it is, only the sound that goes to the speakers changes.
struct VoiceCleaning {
	bool skipPauses = false;
	bool liftQuiet = false;

	explicit operator bool() const {
		return skipPauses || liftQuiet;
	}
};

// The played sound is shorter than the message, so this turns a position
// in the played sound into a position in the message. In samples.
// Thread-safe: filled while decoding, read by the player.
class VoiceTimeline final {
public:
	// Everything from this played position on is shifted by skippedTotal.
	void add(int64_t played, int64_t skippedTotal);
	[[nodiscard]] int64_t toMessage(int64_t played) const;

private:
	struct Cut {
		int64_t played = 0;
		int64_t skippedTotal = 0;
	};
	mutable std::mutex _mutex;
	std::vector<Cut> _cuts;

};

// Takes 16 bit interleaved samples and gives them back cleaned.
class VoiceCleaner final {
public:
	VoiceCleaner(
		VoiceCleaning what,
		int frequency,
		int channels,
		int64_t startedAt,
		std::shared_ptr<VoiceTimeline> timeline);

	void push(const int16_t *data, int64_t samples);

	// No more data: gives out everything that was held back.
	void finish();
	[[nodiscard]] bool finished() const {
		return _finished;
	}

	// Everything that is ready by now, maybe nothing.
	[[nodiscard]] std::vector<int16_t> take();

private:
	struct Frame {
		std::vector<int16_t> data;
		float level = 0.; // Loudness, dB.
		float gain = 1.;
		int peak = 0;
		bool silent = false;
	};

	void addFrame(std::vector<int16_t> &&data);
	void measure(Frame &frame);
	void startWithLookahead();
	void process(Frame &&frame);
	void updateLevels(const Frame &frame);
	void updateGain(Frame &frame);
	void render(Frame &&frame, float gainTill);
	void cutPauses(Frame &&frame);
	void endPause();
	void emitFrame(const std::vector<int16_t> &data);
	void noteFloor(float level);
	[[nodiscard]] float floorLevel() const;
	[[nodiscard]] float silenceLevel() const;
	[[nodiscard]] int64_t samplesIn(const std::vector<int16_t> &data) const;

	const VoiceCleaning _what;
	const int _channels = 1;
	const int _frameSamples = 0;
	const int64_t _startedAt = 0;
	const std::shared_ptr<VoiceTimeline> _timeline;

	std::vector<int16_t> _input; // Less than a frame.
	std::vector<int16_t> _output;
	int64_t _played = 0;
	int64_t _skipped = 0;
	bool _finished = false;

	// Levels are known only after listening for a while.
	std::deque<Frame> _lookahead;
	bool _started = false;

	// High-pass filter, so that rumble isn't taken for a voice.
	float _filterCoefficient = 0.;
	float _filterInput = 0.;
	float _filterOutput = 0.;
	std::array<float, 3> _energies = { { 0.f, 0.f, 0.f } };
	int _energyIndex = 0;

	// How often each level was met lately, old ones fade away.
	std::array<float, 100> _levels = { { 0.f } };
	float _voiceLevel = 0.;
	int _voiceFrames = 0;

	std::deque<Frame> _delayed; // One frame, waits for the next gain.
	float _gain = 1.;
	float _gainFrom = 1.;

	int _silentFrames = 0;
	bool _cutting = false;
	std::vector<int16_t> _cutFrom; // Mixed with the end of the pause.
	std::deque<std::vector<int16_t>> _pause;

};

} // namespace Zengram
