#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace Engine
{

	// Two particles held at a distance.
	struct ClothLink
	{
		std::uint32_t A = 0;
		std::uint32_t B = 0;
		float Length = 0.0f;
		float Stretch = 1.0f;  // 0..1: how much of a stretch each iteration takes back.
		float Compress = 1.0f; // The same when it is shorter; 0 for a cord, which only ever pulls.
	};

	struct ClothSheetDesc
	{
		std::vector<glm::vec3> Points;
		std::vector<float> InverseMasses; // 1 / kg; 0 pins the particle. Empty: 1 / ParticleMass each.
		std::vector<ClothLink> Links;
		float ParticleMass = 0.01f;
	};

	struct ClothSettings
	{
		glm::vec3 Gravity{ 0.0f, -9.81f, 0.0f };
		float Step = 1.0f / 240.0f; // Longest substep; Update divides its time evenly.
		int MaxSteps = 24;			// An Update never takes more.
		int Iterations = 4;			// Of every constraint, each substep.
		float Damping = 0.6f;		// Share of the speed lost a second (as a rate).
		float AirDrag = 1.2f;		// How fast the cloth takes on the wind's speed (1 / s).
		float Friction = 0.35f;		// Against what it lies on, 0..1.
		float MaxSpeed = 80.0f;
		// No particle gets farther from the pin nearest along the links than this many times
		// that way (long-range limits: what makes a net stop a ball whatever the iterations).
		// 0: no limit, for a net something unstoppable stretches: the strain spreads over it.
		float Reach = 1.02f;
		// Asleep once nothing moved farther than SleepDistance in SleepTime seconds.
		float SleepDistance = 0.0015f;
		float SleepTime = 0.4f;
	};

	// Moves from Position by Velocity over the Update, swept: no speed gets it past the cloth
	// unseen. Mass 0: nothing stops it (its path is somebody else's) and the cloth is carried
	// along. With a mass the cloth and the sphere push each other, and Update moves it:
	// Position and Velocity are its new ones (gravity on it is the caller's).
	struct ClothSphere
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		float Radius = 0.1f;
		float Mass = 0.0f;
		// Share of the sliding over it that is stopped, 0..1. A net pulled hard over a ball
		// nothing stops needs most of it, or its strings part and slip round the ball.
		float Grip = 0.5f;
		// Not zero: the way the cloth lies from the sphere, a unit vector. What is on its other
		// side is let through: a ball coming back out of a net does not take strings along.
		glm::vec3 Side{ 0.0f };
		glm::vec3 Impulse{ 0.0f }; // Out, N s: what the cloth gave it (Mass 0: would have given).
		int Contacts = 0;		   // Out: particles touched, summed over the substeps.
	};

	// Between A and B, each end moving over the Update.
	struct ClothCapsule
	{
		glm::vec3 A{ 0.0f };
		glm::vec3 B{ 0.0f };
		glm::vec3 VelocityA{ 0.0f };
		glm::vec3 VelocityB{ 0.0f };
		float Radius = 0.1f;
	};

	// Everything with dot(Normal, p) < Distance is solid.
	struct ClothPlane
	{
		glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
		float Distance = 0.0f;
	};

	struct ClothBox
	{
		glm::vec3 Center{ 0.0f };
		glm::vec3 HalfExtents{ 0.5f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	};

	struct ClothColliders
	{
		std::span<ClothSphere> Spheres;
		std::span<const ClothCapsule> Capsules;
		std::span<const ClothPlane> Planes;
		std::span<const ClothBox> Boxes;
	};

	// Cloth or netting: particles and links of any shape, solved by position (small substeps,
	// a few passes each) on the CPU. Same calls, same result. It sleeps when it hangs still,
	// and then an Update costs only the look at what might touch it.
	class ClothSheet
	{

	  public:

		ClothSheet() = default;

		// Throws std::invalid_argument for a link to a missing particle, a wrong number of
		// masses or anything not finite. The points are the shape Reset goes back to.
		explicit ClothSheet(ClothSheetDesc desc);

		// A sheet of columns x rows particles, `point` giving each one's place (row by row).
		// Diagonals hold it square; without them it is a net's mesh.
		static ClothSheetDesc MakeGrid(int columns, int rows, const std::function<glm::vec3(int column, int row)>& point, bool diagonals = true,
			float particleMass = 0.01f);

		ClothSettings Settings;

		// The air's speed at a place (gusts included); called for a few particles a step. Empty:
		// still air. A wind keeps it awake only as far as it moves the cloth.
		std::function<glm::vec3(const glm::vec3& position)> Wind;

		// Advances by dt with the colliders moving over that time. False while it sleeps.
		bool Update(float dt, const ClothColliders& colliders);

		bool Update(float dt) { return Update(dt, {}); }

		// Moves a pinned particle (or teleports a free one).
		void SetPosition(std::uint32_t particle, const glm::vec3& position);

		void SetPinned(std::uint32_t particle, bool pinned);

		void Push(std::uint32_t particle, const glm::vec3& impulse);

		void Wake();

		// Back to the first shape, still.
		void Reset();

		// The shape as it is now becomes the one Reset goes back to (after letting it settle).
		void KeepAsRest();

		bool IsAwake() const { return awake; }

		std::uint32_t GetCount() const { return static_cast<std::uint32_t>(positions.size()); }

		std::span<const glm::vec3> GetPositions() const { return positions; }

		std::span<const glm::vec3> GetVelocities() const { return velocities; }

		std::span<const glm::vec3> GetRestPositions() const { return rest; }

		std::span<const ClothLink> GetLinks() const { return links; }

		bool IsPinned(std::uint32_t particle) const { return inverseMasses[particle] == 0.0f; }

		// Counts the Updates that moved something: draw again when it changed.
		std::uint64_t GetRevision() const { return revision; }

		// The longest any link is, over its length.
		float GetMaxStretch() const;

	  private:

		// A particle (A == B) or the middle of a link against a sphere: a ball wider than a
		// net's mesh is held by the strings, not only by the knots.
		struct Contact
		{
			std::uint32_t A = 0;
			std::uint32_t B = 0;
			std::uint32_t Sphere = 0;
			glm::vec3 Normal{ 0.0f }; // From the sphere to the point where they met.
			glm::vec3 Hold{ 0.0f };	  // There, from the sphere's middle.
		};

		struct Moving
		{
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			float InverseMass = 0.0f;
		};

		void Substep(float h, const ClothColliders& colliders, float startTime);
		void FindSphereContacts(std::span<const ClothSphere> spheres);
		void SolveLinks(bool backwards);
		void SolveReach();
		void SolveSpheres(std::span<ClothSphere> spheres, float h, bool last);
		void SolveSolids(const ClothColliders& colliders, float time);
		void FindReach();
		void FindBounds();
		bool Touched(const ClothColliders& colliders, float dt) const;

		std::vector<glm::vec3> positions;
		std::vector<glm::vec3> before; // At the start of the substep.
		std::vector<glm::vec3> velocities;
		std::vector<glm::vec3> rest;
		std::vector<glm::vec3> air; // The wind at each particle, taken once an Update.
		std::vector<float> inverseMasses;
		std::vector<float> freeMasses; // What a pinned particle weighs once let go.
		std::vector<ClothLink> links;
		std::vector<std::uint32_t> reachPins; // The pin nearest along the links; UINT32_MAX: none.
		std::vector<float> reachLengths;
		std::vector<std::uint8_t> touching; // Rubs against something this substep.
		std::vector<Contact> contacts;
		std::vector<Moving> moving;
		std::vector<glm::vec3> checkpoint; // For sleeping.
		float checkpointAge = 0.0f;
		glm::vec3 low{ 0.0f };
		glm::vec3 high{ 0.0f };
		bool awake = true;
		bool reachDirty = false;
		std::uint64_t revision = 0;

	};

} // namespace Engine
