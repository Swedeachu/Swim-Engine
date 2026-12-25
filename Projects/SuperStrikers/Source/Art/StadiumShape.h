#pragma once

#include "Sim/Rules.h"
#include "Sim/Teams.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

// What the look over a ground, the cameras in it and the tool that bakes it (Tools/Bake) have to
// agree on: where its lamps hang, what is under a roof, how far it stays clear of the pitch.
namespace SuperStrikers
{

	// A lamp bank over the pitch. The stadium builds it, MatchLook lights it.
	struct Flood
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Target{ 0.0f };
		glm::vec3 Color{ 1.0f };
		float Lux = 1.0f; // What it gives at the target.
		float Cone = 0.6f;
		bool Shadows = true;
		glm::vec2 Panel{ 1.6f, 1.0f }; // Half the bank's size.
	};

	std::vector<Flood> StadiumFloods(int stadium, const Pitch& pitch);

	// The underside of whatever keeps rain and snow off (x, z), or -1e9 under the open sky.
	float StadiumRoof(int stadium, const Pitch& pitch, float x, float z);

	bool StadiumIndoors(int stadium);

	// What MatchLook tells the ground standing under its sky: how bright the lamps over the pitch and
	// the screens are, how much snow lies. And which of its parts are a flat sheet of sea.
	struct Dressing
	{
		float Floods = 0.0f; // 0 off .. 1.
		float Night = 0.0f;	 // Street lamps, windows.
		float Screens = 1.0f;
		float Snow = 0.0f;
		float Flash = 0.0f; // Lightning.
		bool Sun = true;	// Up, so that buildings throw shadows worth drawing.
		std::vector<entt::entity> Sea;
	};

	Dressing& GroundDressing();

	// How steeply the ground on the broadcast camera's side may rise, from the touchline: anything
	// lower than this never comes between that camera and the pitch.
	inline constexpr float NearSlope = 0.31f;
	inline constexpr float NearLift = 0.4f;
	inline constexpr float CameraBack = 52.0f; // Kept clear behind the touchline.
	inline constexpr float CameraSide = 6.0f;  // And this far past either goal line.

	// The highest a camera may go: what is under a roof hangs lower.
	inline float Ceiling(int stadium) { return static_cast<StadiumId>(stadium) == StadiumId::Foundry ? 21.5f : static_cast<StadiumId>(stadium) == StadiumId::Colosseum ? 23.0f : 25.0f; }

	inline float NearLimit(const Pitch& pitch, float z) { return std::max(NearLift, NearSlope * (z - pitch.HalfWidth)); }

} // namespace SuperStrikers

namespace SuperStrikers::Grounds
{

	// The painted floor reaches this far past the lines; the goals stand on it too.
	inline constexpr float Margin = 2.4f;

	// Where the people start, from the touchline and the goal line: cameras fly inside that.
	inline constexpr float FarClear = 5.0f;
	inline constexpr float EndClear = 7.0f;

	// --- Noise ------------------------------------------------------------------------------

	float Hash(int x, int y, std::uint32_t seed);
	float Noise(float x, float y, std::uint32_t seed);
	float Fbm(float x, float y, int octaves, std::uint32_t seed); // 0..1.

	glm::vec3 Linear(const glm::vec3& srgb);

	// The colours the two sides' people wear: the away side takes its second where they are alike.
	struct Colours
	{
		glm::vec3 Main;
		glm::vec3 Second;
		glm::vec3 Accent;
	};

	Colours ColoursOf(int team, int against = -1);

} // namespace SuperStrikers::Grounds
