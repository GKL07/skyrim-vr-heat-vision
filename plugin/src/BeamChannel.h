#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>

namespace HeatVision
{
	enum class Mode { off, normal, strong };

	// One paid pulse checks for a single hit. Never catch up with a burst
	// after a pause or hitch, and never derive channel lifetime from a projectile.
	struct BeamChannel
	{
		using Clock = std::chrono::steady_clock;
		static constexpr float interval = 0.1f;
		Mode mode{ Mode::off };
		Mode lastInput{ Mode::off };
		Clock::time_point lastTime{};
		float elapsed{};
		float untilPulse{};

		static constexpr float StaminaRate(float configuredRate, bool godMode)
		{
			return godMode ? 0.0f : configuredRate;
		}

		bool Toggle(Mode input, Clock::time_point now)
		{
			// A single cast can send both the cast and self-effect notifications.
			if (input == lastInput && now - lastTime < std::chrono::milliseconds(250)) {
				return false;
			}
			lastTime = now;
			lastInput = input;
			mode = mode == input ? Mode::off : input;
			elapsed = untilPulse = 0.0f;
			return true;
		}

		bool Advance(float delta, float stamina, float costPerSecond)
		{
			if (mode == Mode::off || !std::isfinite(delta) || delta <= 0.0f) {
				return false;
			}
			delta = std::min(delta, interval);
			// Fire on the first frame. Its delta elapsed before activation.
			if (elapsed > 0.0f) {
				untilPulse -= delta;
			}
			elapsed += delta;
			if (untilPulse > 0.00001f) {
				return false;
			}
			if (costPerSecond > 0.0f && (!std::isfinite(stamina) || stamina < costPerSecond * interval)) {
				mode = Mode::off;
				return false;
			}
			untilPulse = std::min(interval, untilPulse + interval);
			return true;
		}
	};
}
