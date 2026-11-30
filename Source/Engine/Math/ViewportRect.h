#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Where the main scene is drawn inside the window: a sub-rectangle for editor monitors,
// picture-in-picture or insets, with the UI still over the whole window. The camera's aspect,
// picking rays and the renderer's scene targets all follow it.
namespace Engine
{

	// Window pixels, top-left origin.
	struct PixelRect
	{
		std::uint32_t X = 0;
		std::uint32_t Y = 0;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;

		bool operator==(const PixelRect&) const = default;
	};

	// Normalized to the window (0..1, top-left origin). The default is the whole window.
	struct ViewportRect
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Width = 1.0f;
		float Height = 1.0f;

		bool operator==(const ViewportRect&) const = default;

		// Inside the window with a positive size (non-finite values give the whole window).
		ViewportRect Clamped() const
		{
			if (!std::isfinite(X) || !std::isfinite(Y) || !std::isfinite(Width) || !std::isfinite(Height))
			{
				return {};
			}

			ViewportRect r;
			r.X = std::clamp(X, 0.0f, 1.0f);
			r.Y = std::clamp(Y, 0.0f, 1.0f);
			r.Width = std::clamp(Width, 0.0f, 1.0f - r.X);
			r.Height = std::clamp(Height, 0.0f, 1.0f - r.Y);
			return r.Width > 0.0f && r.Height > 0.0f ? r : ViewportRect{};
		}

		// The pixels it covers in a window (at least one in each direction).
		PixelRect ToPixels(std::uint32_t windowWidth, std::uint32_t windowHeight) const
		{
			const ViewportRect r = Clamped();
			const auto edge = [](float t, std::uint32_t size)
			{
				return static_cast<std::uint32_t>(std::clamp(std::lround(t * static_cast<float>(size)), 0l, static_cast<long>(size)));
			};
			PixelRect p;
			p.X = std::min(edge(r.X, windowWidth), windowWidth > 0 ? windowWidth - 1 : 0);
			p.Y = std::min(edge(r.Y, windowHeight), windowHeight > 0 ? windowHeight - 1 : 0);
			p.Width = std::max(edge(r.X + r.Width, windowWidth), p.X + 1) - p.X;
			p.Height = std::max(edge(r.Y + r.Height, windowHeight), p.Y + 1) - p.Y;
			p.Width = std::min(p.Width, windowWidth - std::min(p.X, windowWidth));
			p.Height = std::min(p.Height, windowHeight - std::min(p.Y, windowHeight));
			return p;
		}

		// Covers the whole window (the renderer then draws exactly as without a viewport).
		bool IsFull(std::uint32_t windowWidth, std::uint32_t windowHeight) const
		{
			const PixelRect p = ToPixels(windowWidth, windowHeight);
			return p.X == 0 && p.Y == 0 && p.Width == windowWidth && p.Height == windowHeight;
		}

		// Width over height of its pixels.
		float Aspect(std::uint32_t windowWidth, std::uint32_t windowHeight) const
		{
			const PixelRect p = ToPixels(windowWidth, windowHeight);
			return p.Height > 0 ? static_cast<float>(p.Width) / static_cast<float>(p.Height) : 1.0f;
		}
	};

	// Keeps the scene's render size steady while a viewport is resized, so targets and
	// temporal history are not reallocated every frame: a new size is taken once it has held
	// for SettleFrames frames (or at once when it more than doubles or halves). Meanwhile the
	// last size is scaled into the rect.
	class ViewportSizer
	{

	  public:
		static constexpr std::uint32_t SettleFrames = 8;

		std::array<std::uint32_t, 2> Update(std::uint32_t width, std::uint32_t height)
		{
			const std::array<std::uint32_t, 2> target{ std::max(width, 1u), std::max(height, 1u) };
			const auto jump = [](std::uint32_t from, std::uint32_t to)
			{
				return to > 2 * from || 2 * to < from;
			};

			if (current[0] == 0 || jump(current[0], target[0]) || jump(current[1], target[1]))
			{
				current = target;
				pendingFrames = 0;
			}
			else if (target == current)
			{
				pendingFrames = 0;
			}
			else if (target == pending)
			{
				if (++pendingFrames >= SettleFrames)
				{
					current = target;
					pendingFrames = 0;
				}
			}
			else
			{
				pending = target;
				pendingFrames = 1;
			}

			return current;
		}

		void Reset()
		{
			current = { 0, 0 };
			pending = { 0, 0 };
			pendingFrames = 0;
		}

	  private:
		std::array<std::uint32_t, 2> current{ 0, 0 };
		std::array<std::uint32_t, 2> pending{ 0, 0 };
		std::uint32_t pendingFrames = 0;
	};

} // namespace Engine
