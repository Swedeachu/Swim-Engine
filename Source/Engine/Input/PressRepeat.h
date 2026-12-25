#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

// What games ask of the buttons they read themselves. Named actions that a person can bind anew are
// in ActionMap.
namespace Swim::Input
{

	// A stick or trigger whose rest is not quite zero: nothing up to `zone`, then from zero again.
	inline float ApplyDeadzone(float value, float zone)
	{
		const float size = std::abs(value);
		return size <= zone ? 0.0f : std::copysign((size - zone) / (1.0f - zone), value);
	}

	// Which of `Count` buttons went down just now. The first `Repeating` of them (the directions of a
	// menu) count again and again while they are held.
	template <std::size_t Count, std::size_t Repeating = 0>
	class PressRepeat
	{

	  public:

		static constexpr float Delay = 0.38f; // Seconds until the first repeat.
		static constexpr float Rate = 0.085f; // And between the others.

		using Buttons = std::array<bool, Count>;

		// Once per frame, with unscaled time. `counts`: false for a press that is not meant for whoever
		// asks (a key still down from the screen before). True when anything was pressed anew.
		bool Update(const Buttons& now, float dt, bool counts = true)
		{
			bool any = false;
			ClearPresses();

			for (std::size_t i = 0; i < Count; ++i)
			{
				if (now[i] && !down[i])
				{
					pressed[i] = counts;
					any = any || counts;
					held[i] = 0.0f;
				}
				else if (now[i] && i < Repeating)
				{
					const float before = held[i];
					held[i] += dt;
					pressed[i] = counts && held[i] > Delay && std::floor((held[i] - Delay) / Rate) != std::floor(std::max(before - Delay, -Rate) / Rate);
				}
			}

			down = now;
			return any;
		}

		// A frame that is somebody else's: nothing is pressed, but what is down stays known.
		void ClearPresses() { pressed.fill(false); }

		// The same, and what is down when it goes on is pressed anew.
		void Clear()
		{
			down.fill(false);
			pressed.fill(false);
		}

		bool IsDown(std::size_t button) const { return down[button]; }

		bool WasPressed(std::size_t button) const { return pressed[button]; }

	  private:

		Buttons down{};
		Buttons pressed{};
		std::array<float, Count> held{};

	};

} // namespace Swim::Input
