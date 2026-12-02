#pragma once

#include "Engine/Systems/Portals/PortalSystem.h"
#include "Engine/Systems/Renderer/Features/GelSurfaces.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Engine
{

	// No gel, or one of three kinds (1 .. 3). What each does is up to the game.
	enum class GelKind : std::uint8_t
	{
		None,
	};

	// Gel in flight, and the coat it leaves on the surfaces of a PortalSystem.
	//
	//   blobs   They fall, go through open portals (and leave them at some speed at least),
	//           ride carrying streams as far as those go and burst on what they hit. Droplets fly off, which
	//           leave nothing. They are soft: each stretches and squashes on a damped
	//           spring, stirred by the air, by what speeds it up and by other blobs. Large
	//           ones swing slower. Near ones of a kind pull on each other, in a way that
	//           leaves the path of them all as it is.
	//   coat    Each face of a surface that was hit has a grid of cells, each with one kind of
	//           gel and an amount. It works from a certain amount on. Another kind wears the
	//           old one off first. A burst reaches every face around it that faces it, so the
	//           coat goes on around corners. Surfaces that were removed lose theirs.
	class GelField
	{

	  public:

		explicit GelField(PortalSystem& portals) : portals(portals) {}

		GelField(const GelField&) = delete;

		GelField& operator=(const GelField&) = delete;

		// Once per fixed step, after PortalSystem's.
		void FixedUpdate(float dt);

		void Spray(const glm::vec3& position, const glm::vec3& velocity, GelKind kind, float radius);

		// `amount` at its middle, where 1 coats fully.
		void Splat(const glm::vec3& position, GelKind kind, float radius, float amount);

		// What works at this point of a surface, on the face along the normal.
		GelKind Find(std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal) const;

		// Whether it covers (nearly) all of an oval there, such as a portal's.
		bool Covers(GelKind kind, std::uint32_t surface, const glm::vec3& position, const glm::quat& rotation,
			const glm::vec2& halfExtents) const;

		// Sets what is drawn. `alpha`: how far between the last two steps.
		void Show(GelSurfaces& surfaces, float alpha, float time);

		void Clear();

		// Of each kind (linear).
		std::array<glm::vec3, 3> Colors{ glm::vec3(0.8f), glm::vec3(0.8f), glm::vec3(0.8f) };

		// What blobs burst on. Add PortalSystem::EchoLayer for what reaches through a portal.
		CollisionLayer Collision;

		// The velocity a carrying stream gives things there.
		std::function<std::optional<glm::vec3>(const glm::vec3&)> CarryAt;

		// Something between these points destroys gel.
		std::function<bool(const glm::vec3&, const glm::vec3&)> Destroys;

		std::function<void(const glm::vec3&, GelKind)> OnSplat;

		// A blob that burst on a body that is no surface.
		struct BodyHit
		{
			BodyHandle Body; // It may be an echo.
			GelKind Kind = GelKind::None;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Normal{ 0.0f, 1.0f, 0.0f }; // Of the body there, toward where the blob came from.
			glm::vec3 Velocity{ 0.0f };			   // Of the blob.
			float Size = 1.0f;					   // Its volume, where a usual blob's is 1.
		};

		// So that what it hits can be pushed or coated at once.
		std::function<void(const BodyHit&)> OnBody;

	  private:

		struct Blob
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Last{ 0.0f }; // A step ago, on this side of what it went through.
			glm::vec3 Velocity{ 0.0f };
			std::optional<glm::vec3> Shown; // A frame ago.
			glm::mat3 Stretch{ 0.0f }; // As in GelSurfaces::Blob, and how fast it changes.
			glm::mat3 StretchSpeed{ 0.0f };
			float Phase = 0.0f;
			float Radius = 0.15f;
			float Age = 0.0f;
			GelKind Kind = GelKind::None;
			bool Droplet = false;
			bool Gone = false;
		};

		struct Sheet
		{
			glm::vec3 SurfaceCenter{ 0.0f }; // To tell when its surface was replaced.
			glm::vec3 SurfaceHalf{ 0.0f };
			glm::vec3 Origin{ 0.0f };
			glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
			glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
			glm::vec3 Normal{ 0.0f, 0.0f, 1.0f };
			glm::vec2 Size{ 0.0f };
			glm::ivec2 Cells{ 0 };
			glm::ivec2 First{ 0 }; // Of the cells with anything in them.
			glm::ivec2 Last{ -1 };
			std::vector<std::uint8_t> Values; // As in GelSurfaces.
		};

		static std::uint32_t FaceOf(const PortalSystem::SurfaceDesc& desc, const glm::vec3& normal);

		static Sheet MakeSheet(const PortalSystem::SurfaceDesc& desc, std::uint32_t face);

		static bool Matches(const Sheet& sheet, const PortalSystem::SurfaceDesc* desc);

		const Sheet* FindSheet(std::uint32_t surface, const glm::vec3& normal) const;

		static GelKind ValueAt(const Sheet& sheet, const glm::vec3& point);

		// What a symmetric matrix without a trace is made of at random.
		glm::mat3 RandomStretch();

		// Blobs of a kind pull on each other.
		void PullTogether(float dt);

		// Its shape. `jolt`: how much its velocity changed, other than by falling.
		void Wobble(Blob& blob, const glm::vec3& jolt, float dt);

		void Move(Blob& blob, float dt);

		void Burst(const Blob& blob, const glm::vec3& position, const glm::vec3& normal);

		PortalSystem& portals;
		std::unordered_map<std::uint64_t, Sheet> sheets; // By surface and face.
		std::vector<Blob> blobs;
		std::vector<Blob> droplets; // New this step.

	};

} // namespace Engine
