#pragma once

#include "Tools/Cinema/CinemaMesh.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Cinema
{

	// Materials the path tracer knows (CinemaTrace.slang).
	namespace Material
	{

		constexpr std::uint32_t Concrete = 0;
		constexpr std::uint32_t Steel = 1;
		constexpr std::uint32_t Bolt = 2;
		constexpr std::uint32_t Rubber = 3;
		constexpr std::uint32_t Porcelain = 4;
		constexpr std::uint32_t Neon = 16; // Plus the group that lights together.

	} // namespace Material

	constexpr int MaxGroups = 32;

	// A straight piece of neon tube, as a light.
	struct TubeLight
	{
		glm::vec3 A{ 0.0f };
		glm::vec3 B{ 0.0f };
		float Radius = 0.01f;
		std::uint32_t Group = 0;
	};

	struct SoftBox
	{
		glm::vec3 Center{ 0.0f };
		glm::vec3 U{ 1.0f, 0.0f, 0.0f }; // Half extents; shines towards cross(U, V).
		glm::vec3 V{ 0.0f, 1.0f, 0.0f };
		glm::vec3 Emission{ 1.0f };
	};

	struct Camera
	{
		glm::vec3 Eye{ 0.0f };
		glm::vec3 Target{ 0.0f };
		float Roll = 0.0f;		 // Degrees.
		float FieldOfView = 35.0f; // Vertical, degrees.
		float Focus = 5.0f;
		float Lens = 0.0f; // Radius, metres.
	};

	// What changes over a shot.
	struct Moment
	{
		Camera View;
		std::vector<SoftBox> SoftBoxes;
		glm::vec4 Glow[MaxGroups]{}; // Radiance of each neon group; w: whiteness of the core.
		glm::vec3 Ambient{ 0.0f };
		float Damp = 0.0f;
		float Haze = 0.0f;
		float Exposure = 1.0f;
		float Bloom = 0.1f;
		float Fade = 1.0f;
	};

	// Water that arrives: particles fly in on `Velocity` until they enter the tank.
	struct WaterParticle
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
	};

	struct Tank
	{
		glm::vec3 Low{ 0.0f }; // The wall is z = 0 and the floor y = 0.
		glm::vec3 High{ 1.0f };
		float Curb = 0.1f;		 // Holds the pool in at the open sides.
		float TimeScale = 1.0f;	 // Below 1: slow motion.
		double Start = 0.0;		 // Seconds into the shot.
		double End = 0.0;		 // The surface is kept moving until here.
	};

	struct SolidBox
	{
		glm::vec3 Low{ 0.0f };
		glm::vec3 High{ 0.0f };
	};

	class Scene
	{

	  public:
		virtual ~Scene() = default;

		virtual double Duration() const = 0;

		virtual Moment At(double time) const = 0;

		// A mass of water, `spacing` metres between particles.
		virtual std::vector<WaterParticle> Water(float spacing) const = 0;

		// Stereo at 48 kHz, interleaved.
		virtual std::vector<float> Sound() const = 0;

		Mesh Solid;
		Mesh Neon;
		std::vector<TubeLight> Tubes;
		Tank Liquid;
		std::vector<SolidBox> Blocks; // What the water flows around.
	};

} // namespace Cinema
