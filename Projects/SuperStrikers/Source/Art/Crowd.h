#pragma once

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	struct ModelKit;
} // namespace Engine

// The people in a ground: a few hundred to a few thousand of them. Four stand in one mesh, spread
// over four metres of a row with another four between them; there are a few such casts, each in
// the same handful of poses. A group hops and sways as one thing and is handed another pose's
// mesh when it does something else, so that a full stand costs little more than its triangles.
namespace SuperStrikers::Grounds
{

	enum class FanPose : std::uint8_t
	{
		Idle,
		Shifted, // The weight on the other leg.
		ClapOpen,
		ClapShut,
		ArmsUp,
		Fist,
		Scarf,	  // Held up tight over the head.
		Despair,  // Hands on the head.
		Count,
	};

	inline constexpr int FanCasts = 5;
	inline constexpr int FanDetails = 3; // 0 a few centimetres of the picture, 1 across the pitch, 2 at arm's length.
	inline constexpr float FanNear = 13.0f; // Metres, for a lens of 42 degrees.
	inline constexpr float FanMiddle = 24.0f;
	inline constexpr float FanLot = 4.2f; // Metres of a row one group (and the one between it) fills.

	// Its node in Models/Crowd/Fans.glb: origin at the middle of its row at the feet, looking to +z.
	std::string FanMeshName(int cast, int half, FanPose pose, int detail);

	// A row of people from `From` to `To`, where their feet go.
	struct FanRow
	{
		glm::vec3 From{ 0.0f };
		glm::vec3 To{ 0.0f };
		glm::vec2 Facing{ 0.0f, 1.0f }; // x and z.
		float Fill = 1.0f;				// Share of the places taken.
		int Side = -1;					// 0 home, 1 away, -1 by where along the pitch they stand.
	};

	class Crowd
	{

	  public:

		// How many may stand here; the rest of the rows' places stay empty.
		static constexpr int MostFans = 5200;

		// The groups for a ground's rows: no scene needed.
		void Arrange(const std::vector<FanRow>& rows, std::uint32_t seed);

		std::size_t GetGroupCount() const { return groups.size(); }

		int GetFanCount() const { return static_cast<int>(groups.size()) * 4; }

		// The next few of them. True when all stand.
		bool Spawn(Engine::Scene& scene, const Engine::ModelKit* kit, const std::array<std::uint32_t, 2>& materials, int most);

		// excitement 0..1; cheering: the side that has just scored, or -1.
		void Update(Engine::Scene& scene, float dt, float excitement, int cheering);

		// Where the picture is taken from, and how wide the lens is: who is near is modelled in full.
		void Look(const glm::vec3& from, float fovDegrees);

		void Destroy(Engine::Scene& scene);

	  private:

		enum class Mood : std::uint8_t
		{
			Calm,
			Clap,
			Bounce,
			Scarves,
			Cheer,
			Gloom,
		};

		struct Group
		{
			glm::vec3 At{ 0.0f };
			float Yaw = 0.0f;
			std::uint8_t Cast = 0;
			std::uint8_t Half = 0;
			std::uint8_t Side = 0;
			std::uint8_t Detail = 0;
			std::uint8_t Shown = 0; // FanPose.
			Mood Now = Mood::Calm;
			float Until = 0.0f;
			float Phase = 0.0f;
			float Keen = 0.5f; // How easily it gets carried away.
			float Along = 0.0f; // -1..1 round the ground, for a wave.
			entt::entity Entity = entt::null;
		};

		void Choose(Group& group, float excitement, int cheering);

		std::vector<Group> groups;
		std::vector<std::array<Engine::MeshLibrary::MeshHandle, static_cast<std::size_t>(FanPose::Count)>> meshes; // By cast, half, detail.
		std::array<std::uint32_t, 2> materials{};
		std::size_t spawned = 0;
		std::uint32_t random = 1;
		std::uint32_t frame = 0;
		glm::vec3 eye{ 0.0f, 14.0f, 40.0f };
		float zoom = 1.0f;
		float time = 0.0f;
		float wave = -10.0f; // Seconds since one set off.
		float nextWave = 40.0f;
		int cheeringBefore = -1;
	};

} // namespace SuperStrikers::Grounds
