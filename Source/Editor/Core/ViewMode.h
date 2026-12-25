#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

namespace SwimEditor
{

	// How much room the picture gets.
	enum class ViewMode : std::uint8_t
	{
		Normal,		// A panel among the others.
		Maximized,	// The whole window under the menu and the toolbar.
		FullScreen, // The picture alone, over the screen.
	};

	inline constexpr std::string_view ViewModeNames[] = { "Normal", "Maximized", "Full Screen" };

	inline std::string_view ToString(ViewMode mode) { return ViewModeNames[static_cast<std::size_t>(mode)]; }

	inline std::optional<ViewMode> ReadViewMode(std::string_view name)
	{
		for (std::size_t i = 0; i < std::size(ViewModeNames); ++i)
		{
			if (ViewModeNames[i] == name)
			{
				return static_cast<ViewMode>(i);
			}
		}

		return std::nullopt;
	}

	// Which mode is on, and where leaving it leads.
	class ViewModes
	{

	  public:

		ViewMode Get() const { return mode; }

		bool IsFull() const { return mode == ViewMode::FullScreen; }

		void Set(ViewMode wanted)
		{
			under = wanted == ViewMode::FullScreen && mode != wanted ? mode : under;
			mode = wanted;
		}

		// One step back: out of the full screen to what it was opened from.
		void Leave() { mode = IsFull() ? under : ViewMode::Normal; }

		void Toggle(ViewMode which) { mode == which ? Leave() : Set(which); }

		// Normal leaves the view as it is.
		void PlayStarted(ViewMode wanted)
		{
			before = IsFull() ? under : mode;
			changedByPlay = wanted != ViewMode::Normal && wanted != mode;

			if (changedByPlay)
			{
				Set(wanted);
			}
		}

		// Never stays in the full screen. A panel that somebody enlarged while playing stays large.
		void PlayStopped()
		{
			if (IsFull())
			{
				Leave();
			}

			if (changedByPlay)
			{
				mode = before;
			}

			changedByPlay = false;
		}

	  private:

		ViewMode mode = ViewMode::Normal;
		ViewMode under = ViewMode::Normal;	// The full screen's.
		ViewMode before = ViewMode::Normal; // The play's.
		bool changedByPlay = false;

	};

	// The sign that says which key leads out: it comes, stays a moment and goes.
	class ViewNotice
	{

	  public:

		static constexpr double Stay = 3.0;
		static constexpr double Fade = 0.3;

		void Show(double now) { until = now + Fade + Stay; }

		void Hide()
		{
			until = -1.0;
			strength = 0.0f;
		}

		// `wanted`: also now, for the pointer is at the top edge.
		void Update(double now, double delta, bool wanted)
		{
			if (wanted)
			{
				until = std::max(until, now + 0.6); // Not gone at once when the pointer slips off.
			}

			const float step = static_cast<float>(delta / Fade);
			strength = std::clamp(strength + (now < until ? step : -step), 0.0f, 1.0f);
		}

		float GetStrength() const { return strength; }

	  private:

		double until = -1.0;
		float strength = 0.0f;

	};

} // namespace SwimEditor
