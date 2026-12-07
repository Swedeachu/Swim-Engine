#pragma once

#include "Game/Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Top-down pictures of a track: the HUD minimap and the track previews of the menu and tools.
namespace Game::Racing
{

	struct TrackImage
	{
		int Width = 0;
		int Height = 0;
		std::vector<std::uint8_t> Rgba;
	};

	struct TrackMapOptions
	{
		int Size = 512;
		bool Background = true;	 // Off: transparent around the roads (minimap).
		bool RacingLine = false; // Draw the AI's racing line, coloured by its speed.
		bool Details = true;	 // Start line, tunnels, jumps.
		float RoadScale = 1.0f;	 // Roads drawn wider (small maps).
	};

	// Where a world point lands on the map (pixels), for the same options.
	struct TrackMapTransform
	{
		glm::vec2 Min{ 0.0f };
		float Scale = 1.0f;
		int Size = 512;

		glm::vec2 ToPixel(const glm::vec3& world) const;
	};

	TrackMapTransform MakeTrackMapTransform(const Track& track, int size);

	TrackImage RenderTrackMap(const Track& track, const TrackMapOptions& options);

	// A binary PPM or PNG writer free of engine code is not needed: tools use the engine's
	// PNG encoder. This writes a PPM (RGB) for quick looks.
	bool WritePpm(const TrackImage& image, const char* path);

} // namespace Game::Racing
