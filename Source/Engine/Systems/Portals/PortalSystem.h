#pragma once

#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Portals/ConvexCutter.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine
{

	class Scene;

	// An opening in a surface: +Z points out of the surface, +Y is the portal's up.
	struct Portal
	{
		bool Placed = false;
		glm::vec3 Position{ 0.0f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec2 HalfExtents{ 0.9f, 1.25f };
		std::uint32_t Link = UINT32_MAX;
		std::uint32_t Surface = UINT32_MAX; // What it is on.
		float Age = 0.0f;	 // Seconds since it was placed.
		float Ripple = 0.0f; // 1 as something passes through, decaying.

		glm::vec3 Normal() const { return Rotation * glm::vec3(0, 0, 1); }

		glm::vec3 ToLocal(const glm::vec3& world) const { return glm::conjugate(Rotation) * (world - Position); }

		glm::vec3 ToWorld(const glm::vec3& local) const { return Position + Rotation * local; }
	};

	// A rigid map from one side of a link to the other.
	struct PortalWarp
	{
		glm::mat4 Matrix{ 1.0f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };

		glm::vec3 Point(const glm::vec3& p) const { return glm::vec3(Matrix * glm::vec4(p, 1.0f)); }

		glm::vec3 Vector(const glm::vec3& v) const { return Rotation * v; }

		// This warp, then `next`.
		PortalWarp Then(const PortalWarp& next) const { return { next.Matrix * Matrix, glm::normalize(next.Rotation * Rotation) }; }
	};

	// A body reaching through a portal: its copy is drawn where Warp puts it.
	struct PortalStraddler
	{
		entt::entity Entity = entt::null;
		std::uint32_t Portal = 0;
		PortalWarp Warp;
	};

	// One stretch of a ray: up to an opening, what it hit, or its full length.
	struct PortalRayStep
	{
		float Distance = 0.0f;
		std::optional<RaycastHit> Hit;
		std::optional<std::uint32_t> Crossing; // The opening it goes on through.
	};

	struct PortalRaycastHit
	{
		RaycastHit Hit;						// Distance is the whole path's.
		PortalWarp Warp;					// From the ray's start to where it ended up.
		std::uint32_t Crossings = 0;		// Portals the ray went through.
		std::uint32_t Surface = UINT32_MAX; // The PortalSystem surface it hit, if it was one.
	};

	// Linked portals in one scene's physics world.
	//
	//   surfaces   Boxes that can be cut. The system owns their static colliders; while a
	//              linked opening reaches into one, its collider is the convex pieces around
	//              the hole (ConvexCutter), so bodies and sweeps meet a real opening. Closing
	//              the portal puts the box back.
	//   hole       What shows is an oval, but the hole is the rectangle around it and a
	//              little more: boxes have no edge to catch on, and next to a floor there is
	//              no sill. Rays meet the wall in its corners (Raycast and TraceRay; the
	//              physics world's own rays do not).
	//   travel     A dynamic body moves to the other side when its centre crosses an opening,
	//              keeping its velocity and spin relative to the portal. On its way in it is
	//              steered past the rim.
	//   contact    While a body reaches through, an echo of it (same shape and mass, no
	//              gravity) is put on the far side before each step with the matching
	//              motion. What its contacts change is mapped back onto the body before the
	//              next step, so things on both sides push on it.
	//   leaving    Before an opening moves or closes, whatever reaches into it is put in front
	//              of it. What gets caught halfway is pushed out of the side its centre is on,
	//              out of floors also aside, so it does not fall back in.
	//
	// Call FixedUpdate from the scene's FixedUpdate (it runs before the physics step), and
	// Clear from the scene's Exit, while its physics world still exists.
	class PortalSystem
	{

	  public:

		static constexpr std::uint32_t None = UINT32_MAX;
		// Echoes collide with everything except each other, and with other bodies on their
		// own layer only while they are away from the body they belong to.
		static constexpr std::uint32_t EchoLayer = 1u << 30;
		struct SurfaceDesc
		{
			glm::vec3 Center{ 0.0f };
			glm::vec3 HalfExtents{ 0.5f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
			bool AcceptsPortals = true;
			bool Paintable = true; // For whoever keeps track of paint: not used here.
		};

		explicit PortalSystem(Scene& scene) : scene(scene) {}

		PortalSystem(const PortalSystem&) = delete;

		PortalSystem& operator=(const PortalSystem&) = delete;

		std::uint32_t AddSurface(const SurfaceDesc& desc);

		// Closes any portal on it. Its index is used again by a later AddSurface.
		void RemoveSurface(std::uint32_t index);

		// A box no portal may be put in, whatever the surface (under a pressure plate, say).
		// Portals already there stay.
		std::uint32_t AddKeepOut(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation = glm::quat(1, 0, 0, 0));

		// Nothing when there is no such surface (any more). Indices are below GetSurfaceCount.
		const SurfaceDesc* GetSurface(std::uint32_t index) const
		{
			return index < surfaces.size() && surfaces[index].Used ? &surfaces[index].Desc : nullptr;
		}

		std::uint32_t GetSurfaceCount() const { return static_cast<std::uint32_t>(surfaces.size()); }

		// Whether a portal may go at this spot of a surface that otherwise refuses them
		// (because it is painted there, say): its index, then the portal's pose and size.
		std::function<bool(std::uint32_t, const glm::vec3&, const glm::quat&, const glm::vec2&)> AcceptsAt;

		// Its index is used again by a later AddKeepOut.
		void RemoveKeepOut(std::uint32_t index);

		std::uint32_t AddPortal(const glm::vec2& halfExtents);

		void Link(std::uint32_t a, std::uint32_t b);

		// Where a portal would go.
		struct Spot
		{
			std::uint32_t Surface = None;
			glm::vec3 Position{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		};

		// The nearest spot to `point` where it fits on the face of a surface that points along
		// `normal`: inside the face, beside any other portal (so one aimed at another moves to
		// the side it was aimed at), outside every keep-out and with nothing standing against
		// the face. On walls and slants its up is the world's. On floors and ceilings it follows
		// `upHint`, or the face's edges where only that fits. Aimed
		// at itself, it moves beside where it is if there is room. Nothing when the surface
		// refuses portals or has no such spot nearby.
		std::optional<Spot> FindSpot(std::uint32_t index, std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal,
			const glm::vec3& upHint) const;

		// The same, but when there is none, the nearest one on another face close by that can be
		// seen from `viewer`: the next panel, or the slanted one whose edge was hit. Something
		// that refuses portals only gives way to faces right next to `point`.
		std::optional<Spot> FindSpotNear(std::uint32_t index, std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal,
			const glm::vec3& upHint, const glm::vec3& viewer) const;

		void PlaceAt(std::uint32_t index, const Spot& spot);

		// FindSpot and PlaceAt.
		bool Place(std::uint32_t index, std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal, const glm::vec3& upHint);

		void Close(std::uint32_t index);

		std::span<const Portal> GetPortals() const { return portals; }

		void Ripple(std::uint32_t index);

		// Placed, and so is the portal it links to.
		bool IsOpen(std::uint32_t index) const;

		PortalWarp GetWarp(std::uint32_t from) const;

		// The first hole the segment enters from its front (`t`: how far along).
		std::optional<std::uint32_t> FindCrossing(const glm::vec3& from, const glm::vec3& to, float* t = nullptr) const;

		// The nearest hole a ball reaches into.
		std::optional<std::uint32_t> FindTouching(const glm::vec3& center, float radius) const;

		// A ray as far as the first opening it goes through. `direction` is a unit vector.
		PortalRayStep TraceRay(
			const glm::vec3& origin, const glm::vec3& direction, float maxDistance, CollisionLayer filter = {}) const;

		// A ray that continues through openings, or with `throughPortals` false stops at them
		// as if the surface were whole (to aim a portal at another one).
		std::optional<PortalRaycastHit> Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
			CollisionLayer filter = {}, bool throughPortals = true) const;

		void Update(float dt);

		void FixedUpdate();

		// Bodies reaching through an opening, as of the last FixedUpdate.
		std::span<const PortalStraddler> GetStraddlers() const { return straddlers; }

		// Whose part on the far side of an opening this body is (null: nobody's).
		entt::entity FindEchoOwner(BodyHandle body) const;

		// A body went through (its entity, the portal it entered). Called from FixedUpdate.
		std::function<void(entt::entity, std::uint32_t)> OnTravel;

		// An opening, as it was, that moved or closed (true), or that leads elsewhere now.
		// Whoever moves without a body has to leave it, if it closed. Called from FixedUpdate,
		// while the hole is still there.
		std::function<void(const Portal&, bool)> OnLeave;

		// Something that is carried: it is not pushed out when it stops halfway.
		std::function<bool(entt::entity)> IsCarried;

		void Clear();

		// The opening's outline in portal space: an oval.
		static bool InsideAperture(const glm::vec2& local, const glm::vec2& halfExtents);

		// The hole: where things can go through.
		static bool InsideHole(const glm::vec2& local, const glm::vec2& halfExtents);

		static glm::vec2 HoleExtents(const glm::vec2& halfExtents);

	  private:

		struct Collider
		{
			ShapeHandle Shape;
			BodyHandle Body;
		};

		struct Surface
		{
			SurfaceDesc Desc;
			std::vector<Collider> Colliders;
			bool Cut = false;
			bool Used = true;
		};

		struct Traveller
		{
			BodyHandle Body;
			glm::vec3 LastCenter{ 0.0f };
			Collider Echo;
			std::uint32_t EchoMask = 0;
			// What the echo was given before the step it is about to report on.
			PortalWarp EchoWarp;
			glm::vec3 EchoLinear{ 0.0f };
			glm::vec3 EchoAngular{ 0.0f };
			float Inside = 0.0f; // Seconds it has reached through openings.
			bool Seen = false;
		};

		PhysicsWorld* World() const;

		// `besideItself`: where it is now counts as taken.
		std::optional<Spot> Search(std::uint32_t index, std::uint32_t surface, const glm::vec3& point, const glm::vec3& normal,
			const glm::vec3& upHint, bool besideItself) const;

		// Before an opening changes: it, and the one it leads to, are remembered as they are.
		void NoteLeaving(std::uint32_t index);

		// Out of the openings that changed.
		void LeaveOpenings(PhysicsWorld& world);

		void RebuildSurfaces(PhysicsWorld& world);

		void BuildColliders(PhysicsWorld& world, std::uint32_t index);

		static void DestroyCollider(PhysicsWorld* world, Collider& collider);

		// The hole as a closed box, from `front` on.
		static std::vector<CutPlane> HoleCutter(const Portal& portal, float front);

		struct KeepOut
		{
			glm::vec3 Center{ 0.0f };
			glm::vec3 HalfExtents{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
			bool Used = true;
		};

		bool IsKeptOut(const glm::vec3& position, const glm::quat& rotation, const glm::vec2& halfExtents) const;

		// Nothing stands against a surface where a portal would go.
		bool IsFaceClear(const glm::vec3& position, const glm::quat& rotation, const glm::vec2& halfExtents) const;

		Scene& scene;
		std::vector<Surface> surfaces;
		std::vector<std::uint32_t> freeSurfaces;
		std::vector<KeepOut> keepOuts;
		std::vector<Portal> portals;
		std::unordered_map<entt::entity, Traveller> travellers;
		std::vector<PortalStraddler> straddlers;
		std::vector<std::pair<std::uint32_t, Portal>> leaving; // What changed since the last FixedUpdate, as it was.
		PhysicsMaterialHandle material;
		bool surfacesDirty = false;

	};

} // namespace Engine
