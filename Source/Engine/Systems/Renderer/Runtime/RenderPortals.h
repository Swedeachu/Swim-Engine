#pragma once

#include "Engine/Systems/Renderer/GpuScene/RenderObjectFlags.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Engine
{

	// One opening as the renderer draws it. The axes are unit length and right-handed:
	// Right x Up = Normal, which points out of the surface.
	struct RenderPortal
	{
		std::array<float, 3> Position{};
		std::array<float, 3> Right{ 1, 0, 0 };
		std::array<float, 3> Up{ 0, 1, 0 };
		std::array<float, 3> Normal{ 0, 0, 1 };
		std::array<float, 2> HalfExtents{ 1, 1 };
		// The portal seen through this one (an index into RenderPortalFrame::Portals). Without
		// one the opening shows its own swirl.
		std::uint32_t Link = UINT32_MAX;
		float Open = 1.0f;	 // 0 .. 1, the opening animation.
		float Ripple = 0.0f; // 0 .. 1, fading after something passes through.
		std::array<float, 3> Color{ 1, 1, 1 };
		std::array<float, 3> Accent{ 1, 1, 1 };
		// The view groups left out of the view straight through this portal: the far-side
		// copy of the viewer's own body while it stands in the opening.
		Swim::Render::RenderObjectFlags HiddenViewGroups = Swim::Render::RenderObjectFlags::None;
	};

	// Portals (FrameRenderer::SetPortals), kept until they are set again. What is seen through
	// an opening is rendered from the camera carried across the link, at the main view's
	// projection and jitter, so it is as sharp as the rest of the frame and its motion vectors
	// are right for TAA. The exit's plane replaces the near plane. Each view is culled and
	// scissored to the part of the opening that is on screen. Main view only: reflection
	// probes and planar captures do not see portals, and the views through them have no
	// screen-space effects or particles, and only the features that ask to be in them
	// (RenderFeature::DrawsInPortals).
	struct RenderPortalFrame
	{
		std::vector<RenderPortal> Portals;
		// Portals seen through portals: how many levels, and how many views in all. An opening
		// past either limit shows its swirl.
		std::uint32_t MaxDepth = 4;
		std::uint32_t MaxViews = 8;
		// Levels past this one render at half size (the view straight through is level 1).
		std::uint32_t HalfResolutionDepth = 2;
		// Set for the frame the camera goes through a portal: the link's row-major transform.
		// The temporal history carries on across the jump instead of being dropped. Used once.
		std::optional<std::array<float, 16>> CameraWarp;
	};

} // namespace Engine
