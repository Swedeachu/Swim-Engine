#pragma once

#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/Track.h"

#include <glm/glm.hpp>

#include <functional>
#include <vector>

// Tunnels: an arched lining in the manner of the place (tiles, blasted rock, brick, steel, an
// aquarium, a red timber arcade, blue ice), its lights and fittings, and its mouths.
namespace Game::Racing
{

	TunnelStyle TunnelStyleFor(Scenery kind);

	// The lining from the road up to the flat of the ceiling: metres in from the wall, metres up, and
	// how far down the texture (MakeTunnelTextures). `halfWidth`: of the road.
	std::vector<glm::vec3> TunnelProfile(float halfWidth);

	// How far the lining of rock and ice bulges in at one point of the profile.
	float TunnelBulge(TunnelStyle style, int sample, int point);

	struct TunnelSection
	{
		glm::vec3 Position{ 0.0f }; // On the road's centre line.
		glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
		glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
		float HalfWidth = 9.0f;
		bool OpenLeft = false; // Pillars and a view instead of a wall.
		bool OpenRight = false;
		int Number = 0; // Of the bay.
	};

	inline constexpr float TunnelBay = 8.0f; // Metres; one texture repeat.
	inline constexpr float TunnelCrown = 7.0f;

	using TunnelLamp = std::function<void(const glm::vec3& position, const glm::vec3& color, float intensity, float range)>;

	// Lights, ribs, fans, pipes, doors of one bay.
	void TunnelFittings(TunnelStyle style, FlatMesh& mesh, const TunnelSection& at, const TunnelLamp& lamp);

	// The mouth: lamps round the arch, striped jambs and a lit name (may be empty) over it.
	// `at.Forward` points into the tunnel.
	void TunnelMouth(TunnelStyle style, FlatMesh& mesh, const TunnelSection& at, const std::string& name, const TunnelLamp& lamp);

} // namespace Game::Racing
