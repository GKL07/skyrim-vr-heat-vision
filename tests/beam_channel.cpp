#include "BeamChannel.h"
#include <cassert>
#include <limits>

using namespace HeatVision;
using namespace std::chrono_literals;

int main()
{
	const auto start = BeamChannel::Clock::now();
	BeamChannel channel;
	assert(!channel.Advance(0.02f, 100, 12));
	assert(channel.Toggle(Mode::normal, start));
	assert(!channel.Toggle(Mode::normal, start + 20ms));
	assert(channel.mode == Mode::normal);
	assert(channel.Advance(0.01f, 100, 12));
	assert(!channel.Advance(0.0f, 100, 12));
	assert(!channel.Advance(std::numeric_limits<float>::quiet_NaN(), 100, 12));
	assert(channel.Toggle(Mode::strong, start + 500ms));
	assert(channel.mode == Mode::strong);
	assert(channel.Advance(0.01f, 2.4f, 24));
	assert(!channel.Advance(0.1f, 0.0f, 24));
	assert(channel.mode == Mode::off);
	assert(!channel.Advance(1.0f, 100, 24));  // Regeneration must not restart the spell.
	assert(channel.Toggle(Mode::normal, start + 1s));
	assert(channel.Toggle(Mode::normal, start + 2s));
	assert(channel.mode == Mode::off);
	assert(channel.Toggle(Mode::normal, start + 3s));
	assert(!channel.Advance(0.02f, 1, 12));
	assert(channel.mode == Mode::off);
	// Both spells can start empty, stay on through regeneration and resume
	// their configured cost immediately when god mode is turned off.
	for (const Mode mode : { Mode::normal, Mode::strong }) {
		BeamChannel beam;
		const float rate = mode == Mode::normal ? 12.0f : 24.0f;
		const float freeRate = BeamChannel::StaminaRate(rate, true);
		const float paidRate = BeamChannel::StaminaRate(rate, false);
		assert(freeRate == 0.0f && paidRate == rate);
		assert(beam.Toggle(mode, start));
		assert(beam.Advance(0.01f, 0, freeRate));
		assert(beam.Advance(0.1f, -1, freeRate));
		assert(beam.Advance(0.1f, 100, paidRate));
		assert(beam.Advance(0.1f, 0, freeRate));
		assert(beam.mode == mode);
		assert(!beam.Advance(0.1f, 0, paidRate));
		assert(beam.mode == Mode::off);
		assert(!beam.Advance(0.1f, 0, freeRate));
	}
	for (const int fps : { 30, 45, 60, 72, 90, 120, 144 }) {
		BeamChannel sustained;
		sustained.Toggle(Mode::normal, start);
		int pulses = 0;
		for (int frame = 0; frame < 10 * fps; ++frame) {
			pulses += sustained.Advance(1.0f / fps, 200, 12);
		}
		assert(pulses == 100);
		assert(sustained.Advance(2.0f, 200, 12));
		assert(!sustained.Advance(0.001f, 200, 12));
	}
}
