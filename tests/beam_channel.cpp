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
