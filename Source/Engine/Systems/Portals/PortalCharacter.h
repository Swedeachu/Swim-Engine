#pragma once

#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Portals/PortalSystem.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Engine
{

	class Scene;

	// What standing on something, or running into it, does.
	enum class SurfaceFeel : std::uint8_t
	{
		Plain,
		Fast,
		Bouncy,
	};

	// A first-person body that lives in linked space: an upright capsule moved with sweeps
	// (collide and slide) on both sides of an opening it stands in.
	//
	//   crossing   The capsule moves to the other side when its centre crosses, and keeps its
	//              whole velocity relative to the portal. It stays upright; what the view
	//              needs to stay continuous (a tilt, a shift of the eye) eases out after,
	//              by the smaller of a roll (same aim) and a pitch over the top.
	//   crouching  The capsule gets shorter: the feet stay put on the ground and come up in
	//              the air. It stands up again only where there is room.
	//   guiding    Heading for an opening, the body drifts sideways just enough to fit
	//              through, unless the player steers away. Falling fast and looking down, or
	//              rising fast under one, it lines up from much further off. Touching the rim slides it in
	//              instead of stopping it.
	//   feel       Something fast takes it up to three times its walking speed, and lets go
	//              of it slowly. Something bouncy throws it back as fast as it came, off
	//              floors at least high enough for a tall ledge and off walls a little up as
	//              well. A jump from it counts as a bounce; crouching takes the bounce out of it.
	//   flying     Where the view points, through everything (ToggleFlight).
	//   eye        The eye crosses on its own, a little before or after the body. While they
	//              are on different sides, GetEyeWarp carries body space to eye space.
	class PortalCharacter
	{

	  public:

		static constexpr float Radius = 0.34f;
		static constexpr float StandHalfHeight = 0.56f; // Of the cylinder between the caps.
		static constexpr float CrouchHalfHeight = 0.2f;
		static constexpr float EyeAboveCap = 0.12f;
		static constexpr float StandFootOffset = Radius + StandHalfHeight; // The centre above the feet.
		static constexpr float StandEyeHeight = StandHalfHeight + EyeAboveCap; // Above the centre.
		static constexpr float Reach = 3.6f;
		static constexpr float LiftSeconds = 0.34f; // Of the hop something makes when picked up.

		struct Input
		{
			glm::vec2 Move{ 0.0f }; // x right, y ahead.
			bool JumpHeld = false;
			bool Crouch = false; // Flying: down.
		};

		// What happened since the last TakeEvents, for sounds and feedback.
		struct Events
		{
			bool Jumped = false;
			float Landed = 0.0f; // Speed of the hardest landing, m/s.
			float Bumped = 0.0f; // Speed into a wall or a prop.
			float Bounced = 0.0f; // Speed of the last bounce off something bouncy.
			float Walked = 0.0f; // Metres on the ground.
			std::optional<std::uint32_t> Entered; // The last portal gone through.
		};

		PortalCharacter(Scene& scene, PortalSystem& portals) : scene(scene), portals(portals) {}

		// The collision layers things are on. Echoes have their own (PortalSystem::EchoLayer).
		struct LayerSet
		{
			std::uint32_t World = 1u;	// Solid, and blocks the view.
			std::uint32_t Props = 2u;	// Can be pushed and picked up.
			std::uint32_t Through = 4u; // Solid, but seen and reached through.
		};

		LayerSet Layers;

		// Velocity of what the body stands on (moving platforms).
		std::function<glm::vec3(BodyHandle)> GroundVelocity;

		// Of a PortalSystem surface at this point, where it faces along the normal.
		std::function<SurfaceFeel(std::uint32_t, const glm::vec3&, const glm::vec3&)> FindFeel;

		// Of a body which is no such surface.
		std::function<SurfaceFeel(BodyHandle)> FindBodyFeel;

		void Spawn(const glm::vec3& feet, float yawDegrees);

		// Degrees.
		void Look(float yaw, float pitch);

		void Jump() { jumpBuffer = 0.12f; }

		void ToggleFlight();

		bool IsFlying() const { return flying; }

		// After PortalSystem::FixedUpdate.
		void FixedUpdate(float dt, const Input& input);

		// The view between fixed steps (`alpha`: 0 the last one's start, 1 its end).
		void UpdateView(float dt, float alpha);

		// What the view points at within reach.
		struct Target
		{
			entt::entity Entity = entt::null;
			bool Movable = false;
			bool ThroughPortal = false;
		};

		std::optional<Target> FindTarget() const;

		// Picks up what the view points at (also through openings), or lets go. What is held
		// hops up, squares itself to the view and follows it.
		void ToggleHold();

		// Seconds since it was picked up.
		float GetHoldTime() const { return holdTime; }

		// Thrown: nothing but steering changes the arc until it lands.
		void Launch(const glm::vec3& value);

		// Carried by rising air, toward this vertical speed. Once per fixed step.
		void Lift(float speed, float dt);

		// Held by a carrying stream: no gravity, along at its speed, and drawn to its middle.
		// Steering moves across it, less the more the view is along it, and can leave it
		// sideways or down. Not by going up: past a little above the middle that does
		// nothing, and jumping never does. Once per fixed step, before FixedUpdate.
		struct Stream
		{
			glm::vec3 Velocity{ 0.0f };
			glm::vec3 Axis{ 0.0f, 0.0f, 1.0f };
			glm::vec3 ToMiddle{ 0.0f }; // From the body, across the stream.
		};

		void Carry(const Stream& stream) { carry = stream; }

		// Taken there in this step, through everything, at the velocity that takes. Once per
		// fixed step, before FixedUpdate.
		void Ride(const glm::vec3& to) { ride = to; }

		// Adds to the velocity.
		void Shove(const glm::vec3& change) { velocity += change; }

		// Out of a portal that moved or closed around the body, or with `closed` false a push out
		// of one that leads elsewhere now (PortalSystem::OnLeave).
		void Leave(const Portal& rift, bool closed);

		// How fast it will be after each AheadStep from now on, as long as it falls freely,
		// through any portals on the way. Ends where it hits something, or after `steps`.
		struct Forecast
		{
			std::vector<float> Speeds;
			bool Lands = false;
		};

		static constexpr float AheadStep = 1.0f / 30.0f;

		Forecast LookAhead(int steps) const;

		void Release() { held = entt::null; }

		entt::entity GetHeld() const { return held; }

		const glm::vec3& GetCenter() const { return center; }

		const glm::vec3& GetVelocity() const { return velocity; }

		bool IsGrounded() const { return grounded; }

		// The centre above the feet, and the eye above the centre, as tall as it is now.
		float GetFootOffset() const { return Radius + halfHeight; }

		float GetEyeHeight() const { return halfHeight + EyeAboveCap; }

		glm::vec3 GetFeet() const { return center - glm::vec3(0.0f, GetFootOffset(), 0.0f); }

		// 0 standing, 1 crouched, as drawn.
		float GetCrouch() const { return (StandHalfHeight - viewHalfHeight) / (StandHalfHeight - CrouchHalfHeight); }

		// The PortalSystem surface stood on (None: something else).
		std::uint32_t GetGroundSurface() const { return groundSurface; }

		BodyHandle GetGroundBody() const { return groundBody; }

		Events TakeEvents();

		float GetYaw() const { return yaw; }

		float GetPitch() const { return pitch; }

		// The drawn pose.
		glm::vec3 GetViewFeet() const { return viewCenter - glm::vec3(0.0f, Radius + viewHalfHeight, 0.0f); }

		const glm::vec3& GetEye() const { return eye; }

		const glm::quat& GetEyeRotation() const { return eyeRotation; }

		// The portal between the body and the eye, when they are on different sides.
		std::optional<std::uint32_t> GetEyePortal() const { return eyePortal; }

		// The opening the body reaches into.
		std::optional<std::uint32_t> GetTouching() const { return portals.FindTouching(viewCenter, Radius + viewHalfHeight); }

		// How the eye was carried through openings since the last call (nothing: it was not).
		std::optional<glm::mat4> TakeEyeWarp();

	  private:

		struct Contact
		{
			float Distance = 0.0f;
			glm::vec3 Normal{ 0.0f, 1.0f, 0.0f }; // In the body's space.
			BodyHandle Body;
			glm::quat ToHit{ 1.0f, 0.0f, 0.0f, 0.0f }; // Body space to where the body it hit is.
			std::uint32_t Surface = PortalSystem::None;
		};

		static ShapeDesc Capsule(float halfHeight, float shrink = 0.0f);

		// Gets shorter or taller, as far as there is room.
		void UpdateHeight(float dt, bool crouch);

		// The whole capsule here, and the part of it past an opening on the other side.
		std::optional<Contact> Sweep(const glm::vec3& direction, float distance, std::uint32_t mask) const;

		// Moves freely, through any opening on the way (true, and `rest` is carried along).
		bool Translate(const glm::vec3& step, glm::vec3* rest);

		void Teleport(std::uint32_t portal);

		// The nearest point to `point`, along the portal's plane, where the standing capsule's
		// outline is inside the opening.
		glm::vec3 FitInside(const Portal& portal, const glm::vec3& point) const;

		// Lines the body up with the opening it is heading for or standing in.
		void Guide(float dt, const glm::vec3& wish);

		// Caught on a rim: moves a little toward where it fits. False: it did not help.
		bool SlipIn(const glm::vec3& direction);

		// A short move that stops at whatever is in the way and goes through nothing.
		void Nudge(const glm::vec3& step);

		// Above a floor opening there is nothing to stand on, whatever the rim says.
		bool IsOverFloorOpening() const;

		// The eye, `shift` and `tilt` as they are now, ease to nothing from here.
		void StartEase();

		void Slide(glm::vec3 delta);

		// Out of what closed in on the body, but never through a wall: only to where can be
		// seen from the last place it was free.
		void Unstick();

		void Push(const Contact& contact, float speed);

		void MoveHeld(float dt);

		glm::quat ViewRotation() const;

		std::uint32_t SolidLayers() const { return Layers.World | Layers.Through; }

		Scene& scene;
		PortalSystem& portals;

		glm::vec3 center{ 0.0f };
		glm::vec3 previousCenter{ 0.0f }; // Carried along with every crossing.
		glm::vec3 freeCenter{ 0.0f }; // Where nothing was in the body last, on its side of any portal.
		glm::vec3 velocity{ 0.0f };
		float halfHeight = StandHalfHeight;
		float previousHalfHeight = StandHalfHeight;
		float viewHalfHeight = StandHalfHeight;
		std::optional<Stream> carry; // This step.
		std::optional<glm::vec3> ride; // This step.
		float yaw = 0.0f;
		float pitch = 0.0f;
		bool grounded = false;
		bool flying = false;
		float coyote = 0.0f;
		float jumpBuffer = 0.0f;
		std::uint32_t mask = 0;

		// Left over from crossings, easing to nothing.
		glm::quat tilt{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 shift{ 0.0f };
		glm::quat tiltFrom{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 shiftFrom{ 0.0f };
		float easeTime = 0.0f;
		float easeDuration = 0.25f;

		std::uint32_t groundSurface = PortalSystem::None;
		BodyHandle groundBody;
		SurfaceFeel groundFeel = SurfaceFeel::Plain;
		float glide = 0.0f; // Seconds that the speed from something fast still lasts.
		bool bounced = false; // Off a wall, this step.
		bool launched = false;
		Events events;

		glm::vec3 viewCenter{ 0.0f };
		glm::vec3 eye{ 0.0f };
		glm::quat eyeRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		std::optional<std::uint32_t> eyePortal;
		glm::mat4 bodyToEye{ 1.0f };
		glm::mat4 bodyWarp{ 1.0f }; // Crossings of the body since the last view.
		std::optional<glm::mat4> eyeWarp;

		entt::entity held = entt::null;
		float holdTime = 0.0f;
		glm::quat holdRotation{ 1.0f, 0.0f, 0.0f, 0.0f }; // Relative to the heading.

	};

} // namespace Engine
