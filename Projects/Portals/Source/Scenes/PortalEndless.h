#pragma once

#include "Chambers/Arena.h"
#include "Scenes/PortalScene.h"

#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <vector>

namespace Portals
{

	// Chambers without end (PortalScene has the controls), no two in a row alike. M powers
	// everything in the one the player is in, and takes them to its exit when pressed again.
	// Falling into the water takes them back to its start.
	//
	//   arena     MakeArena (Arena.h) makes each on another thread while the player is in the
	//             one before: a shape, what moves one around in it, and jobs that open its
	//             exit. It has solved the very room that is built here. Every third one
	//             is a small room around one idea (MakePocket).
	//   shape     PortalEndlessBuild.cpp builds its cells, with as few and large parts as it
	//             can, so a rift finds one it fits on.
	//   contents  PortalEndlessRooms.cpp puts in its devices and jobs, its lights, and what its
	//             biome looks like, with offices and labs behind windows.
	//   loading   The chamber the player is in is there, with the one before and the one
	//             after. The next is built a few parts a step, and its way in stays shut
	//             until it is done. If it needs the room, the one before goes.
	//   signals   Every job has a colour. A trail runs from it over floors and along walls to
	//             everything it works (PortalEndlessTrails.cpp) and fills with light once it
	//             is done. A sign at the exit shows all that is needed.
	//   movers    Platforms, walkways that unfold, sentries whose bolts only push, and the
	//             suction tubes (PortalEndlessMovers.cpp).
	class PortalEndless : public PortalScene
	{

	  public:

		using PortalScene::PortalScene;

	  protected:

		const char* GetTitle() const override { return "Endless Chambers"; }

		const char* GetMusic() const override { return "endless_loop"; }

		// Where the chamber the player is in starts, facing into it.
		glm::vec3 GetSpawn() const override;

		float GetSpawnYaw() const override;

		void LoadWorld() override;

		void UpdateWorld(float dt) override;

		void ShowWorld(float dt) override;

		void LeaveWorld() override;

		void UpdateWorldSounds() override;

		const char* GetExtraControl() const override { return "M: power everything here, and again: to the exit"; }

		void HandleWorldInput(const Swim::Input::InputSystem& device) override;

		bool IsLost(const glm::vec3& center, float radius) const override;

		std::optional<float> FindWater(const glm::vec3& position) const override;

		bool IsUsable(entt::entity entity) const override;

		void Use(entt::entity entity) override;

		std::vector<std::array<float, 3>> GetUsableShape(entt::entity entity) const override;

		const char* GetBodyStepSound(Engine::BodyHandle ground) const override;

		std::optional<float> BlockShot(const glm::vec3& origin, const glm::vec3& direction, float distance) const override;

	  private:

		static constexpr std::size_t None = SIZE_MAX;

		// Positions in a chamber's own space are (x, up, how far in): its arena's, moved so its
		// way in starts at zero.

		// A straight piece of a trail, on a face along Normal.
		struct TrailPiece
		{
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
			bool Hidden = false; // Under water.
		};

		// In the world, from here on.

		struct Trail
		{
			std::size_t Source = 0;
			std::vector<TrailPiece> Pieces;
			float Before = 0.0f; // Of the trail it branches off, if it does: how long that is until there.
			float Length = 0.0f; // With that.
			bool Turns = false;	 // It starts beside that one, on the same face.
			float Front = 0.0f;
		};

		// Gel that stays, whatever is spilled on it.
		struct Pool
		{
			glm::vec3 Position{ 0.0f };
			Engine::GelKind Kind = Gel::Speed;
		};

		struct GelSource
		{
			std::uint32_t Needs = 0;
			glm::vec3 Position{ 0.0f };
			Engine::GelKind Kind = Gel::Speed;
			float Next = 0.0f;
		};

		// Goes back and forth while it has power, then to the nearer end.
		struct Platform
		{
			entt::entity Entity = entt::null;
			entt::entity Light = entt::null;
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			std::uint32_t Needs = 0;
			float At = 0.0f; // 0..1.
			float Way = 1.0f;
			float Wait = 0.0f;
			bool Moving = false;
		};

		// Slabs that come up out of the pit, one after another, turning over.
		struct Walkway
		{
			std::vector<entt::entity> Slabs;
			std::vector<glm::vec3> Places;
			glm::vec3 Across{ 1.0f, 0.0f, 0.0f };
			glm::quat Rest{ 1.0f, 0.0f, 0.0f, 0.0f }; // How they lie.
			std::uint32_t Needs = 0;
			float Drop = 4.0f; // To where they come from.
			float Out = 0.0f; // How many slabs.
			bool On = false;
		};

		enum class SentryState : std::uint8_t
		{
			Watching,  // Its ray sweeps around. It notices who comes near that.
			Locking,   // The ray turns to the player. It takes a while, longer from afar.
			Firing,	   // Where the ray points: it can be outrun.
			Searching, // Sweeps more around where the player was. Then it has to lock on again.
			Falling,
			Dead,
		};

		// A prop with parts that follow it, and a ray to look around with.
		struct Sentry
		{
			entt::entity Entity = entt::null;
			entt::entity Eye = entt::null;
			std::array<entt::entity, 2> Arms{ entt::null, entt::null };
			entt::entity Dot = entt::null; // Where its ray ends.
			entt::entity Done = entt::null; // On its mark on the floor, which its trail leads to, once it is down.
			glm::vec3 Mark{ 0.0f };
			SentryState State = SentryState::Watching;
			float Clock = 0.0f; // Since it changed.
			float Sweep = 0.0f; // Seconds, each starts elsewhere.
			float Lock = 0.0f;	// 0..1.
			float Beat = 0.0f;	// Of its ray.
			glm::vec3 Look{ 0.0f, 0.0f, 1.0f }; // Where its ray points, and points as drawn.
			glm::vec3 Shown{ 0.0f, 0.0f, 1.0f };
			glm::vec3 Seen{ 0.0f, 0.0f, 1.0f }; // The way to the player, last it saw them.
			float NextBolt = 0.0f;
			float Open = 0.0f;
			float Flash = 0.0f;
			bool Lit = false;	 // A ray hit it in this step.
			float Heat = 0.0f;	 // At 1 it catches fire.
			float Burn = -1.0f;	 // Seconds since (negative: it does not burn), until it explodes.
			entt::entity Flames = entt::null;
			entt::entity Smoke = entt::null;
			entt::entity Blast = entt::null;
			entt::entity FireLight = entt::null;

			bool Burns() const { return Burn >= 0.0f; }
		};

		struct Bolt
		{
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			float Age = 0.0f;
		};

		struct Box
		{
			glm::vec3 Min{ 0.0f };
			glm::vec3 Max{ 0.0f };

			bool Contains(const glm::vec3& p) const
			{
				return glm::all(glm::greaterThanEqual(p, Min)) && glm::all(glm::lessThanEqual(p, Max));
			}
		};

		enum class BeamKind : std::uint8_t
		{
			Bridge,
			Stream,
			Ray,
		};

		// One straight run of a beam, between two surfaces or rifts. It goes along -Z.
		struct BeamRun
		{
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
			float Start = 0.0f; // How long the path is before it.
		};

		struct Beam
		{
			BeamKind Kind = BeamKind::Bridge;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Direction{ 0.0f, 0.0f, -1.0f };
			std::uint32_t Needs = 0;
			bool On = false;
			float Power = 0.0f; // How much of it shows.
			float Front = 0.0f; // How much of its path is there.
			bool HitsPlayer = false;
			bool HitsSomething = false;
			Engine::BodyHandle HitBody; // Of that, for a ray.
			std::vector<BeamRun> Runs; // What was there last stays, to fade out.
			std::vector<Engine::ShapeHandle> Shapes;
			std::vector<Engine::BodyHandle> Bodies;
			entt::entity Ring = entt::null;
			entt::entity SecondRing = entt::null;
			entt::entity Sparks = entt::null;
			entt::entity Glow = entt::null; // A light where a ray ends.
			// Along a bridge or stream.
			std::array<entt::entity, 6> Lights{ entt::null, entt::null, entt::null, entt::null, entt::null, entt::null };
			float Angle = 0.0f;
		};

		// Half sizes along two axes.
		struct Field
		{
			glm::vec3 Center{ 0.0f };
			glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
			glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
			float Flare = 0.0f; // 1 as something dissolves in it, decaying.
		};

		struct Plate
		{
			entt::entity Entity = entt::null;
			entt::entity Ring = entt::null;
			glm::vec3 Position{ 0.0f };
			std::size_t Source = None;
			bool Pressed = false;
			float Sink = 0.0f;
		};

		// Works its source, or its dispenser.
		struct Button
		{
			entt::entity Stand = entt::null;
			entt::entity Cap = entt::null;
			glm::vec3 Position{ 0.0f };
			std::size_t Source = None;
			std::size_t Dispenser = None;
			float Press = 0.0f;
			float Sink = 0.0f;
		};

		// Makes a cube, and gets rid of the last one unless that is in use: it lies on a plate or
		// in a basket. The blades open, the cube drops out of the tube, the next one slides down and the
		// blades close.
		struct Dispenser
		{
			glm::vec3 Position{ 0.0f }; // The middle of its blades.
			std::uint32_t Needs = 0;
			entt::entity Made = entt::null;
			std::vector<entt::entity> InUse; // Those that were left where they are.
			entt::entity Next = entt::null; // The one in the tube.
			std::array<entt::entity, 6> Blades{};
			float Clock = -1.0f; // Seconds since it started (negative: it waits).
			float Missing = 0.0f;
			bool Dropped = false;
			bool Fed = false;
			bool Closed = true;
		};

		struct Receiver
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Normal{ 0.0f, 0.0f, 1.0f };
			std::size_t Source = None;
			entt::entity Ring = entt::null;
			entt::entity Lens = entt::null;
			float SinceHit = 100.0f;
			bool Lit = false;
			float Heat = 0.0f;
			float Angle = 0.0f;
		};

		enum class DoorKind : std::uint8_t
		{
			Entry,
			Exit,
		};

		// Two halves that slide into the wall.
		struct Door
		{
			DoorKind Kind = DoorKind::Entry;
			std::array<entt::entity, 2> Halves{};
			glm::vec3 Position{ 0.0f };
			glm::vec3 Across{ 1.0f, 0.0f, 0.0f };
			std::uint32_t Needs = 0;
			float Open = 0.0f;
			bool Opening = false;
		};

		// One signal of a sign.
		struct Lamp
		{
			entt::entity Off = entt::null;
			entt::entity On = entt::null;
			glm::vec3 Position{ 0.0f };
			std::size_t Source = 0;
			bool Lit = false;
		};

		struct Pad
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Target{ 0.0f };
			entt::entity Flap = entt::null;
			entt::entity Arrows = entt::null;
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f }; // +Z is the way it throws.
			float Size = 1.0f;
			float Value = 0.0f;
		};

		struct Updraft
		{
			glm::vec3 Position{ 0.0f };
			float Radius = 1.4f;
			float Top = 5.0f;
			entt::entity Air = entt::null;
			std::uint32_t Needs = 0;
		};

		// Pulls in what is in front of its mouth, also through rifts. That rides through its
		// tube, and is thrown out of the other end, which blows everything else away.
		struct Vent
		{
			// What is on its way through.
			struct Rider
			{
				entt::entity Entity = entt::null; // Null: the player.
				float Along = 0.0f;
				float Speed = 0.0f;
				glm::vec3 Offset{ 0.0f }; // From the middle, fading.
			};

			glm::vec3 Mouth{ 0.0f };
			glm::vec3 Normal{ 0.0f, 0.0f, 1.0f };
			glm::vec3 Out{ 0.0f }; // Where they are let go.
			glm::vec3 OutNormal{ 0.0f, 0.0f, 1.0f };
			glm::vec3 Throw{ 0.0f };
			std::vector<glm::vec3> Route; // The middle of the tube, up to there, with round corners,
			std::vector<float> Lengths;	  // and how far along each of its points is.
			std::vector<Rider> Riders;
			std::vector<entt::entity> Pulses; // Rings of light that run along it.
			std::vector<Engine::BodyHandle> Bodies;
			std::vector<Engine::ShapeHandle> Shapes;
			std::uint32_t Needs = 0;
			float Power = 0.0f;
			float Gulp = 0.0f; // 1 as something goes in or out, decaying.
			float Angle = 0.0f;
			float Flow = 0.0f; // Of its pulses, m.
			float PlayerWaits = 0.0f;
			std::vector<std::pair<entt::entity, float>> Thrown; // It leaves these alone for so long.
			std::vector<glm::vec3> Rifts; // It pulls in through these.
			entt::entity InDust = entt::null;
			entt::entity OutDust = entt::null;
			entt::entity Fan = entt::null;
			entt::entity OutFan = entt::null;

			// Where the tube is that far along, and which way it goes there.
			std::pair<glm::vec3, glm::vec3> PointAt(float along) const;
		};

		// Done once there is a cube in it.
		struct Basket
		{
			glm::vec3 Position{ 0.0f };
			std::size_t Source = None;
		};

		// Done once all of them are down.
		struct Squad
		{
			std::vector<std::size_t> Sentries;
			std::size_t Source = None;
		};

		struct Chamber
		{
			int Index = 0;
			Arena Plan;
			std::mt19937 Random;
			std::uint32_t Turn = 0; // Bits: mirror x, mirror z, swap them.
			glm::vec3 Origin{ 0.0f };
			glm::vec3 Shift{ 0.0f }; // From its arena's positions to its own.
			glm::vec3 Exit{ 0.0f };	 // The far end of its way out, and which way that goes.
			int ExitWay = 2;
			Box Bounds;
			std::uint32_t Signals = 0;
			std::uint32_t Pressed = 0;
			bool Helped = false;
			bool Solved = false;
			bool Ready = false;
			std::vector<Part> Waiting; // Still to be built, in the world,
			std::vector<std::optional<std::uint32_t>> WaitingMaterials;
			std::vector<std::function<void()>> Finishing; // and what is to be done after.
			std::vector<entt::entity> Entities;
			std::vector<entt::entity> Lights; // Also in Entities.
			std::vector<std::uint32_t> Surfaces;
			std::vector<std::string> Meshes;
			std::vector<std::uint32_t> KeepOuts;
			float Water = 0.0f; // Its height in the world.
			entt::entity Air = entt::null; // What floats in it, around the player.
			std::vector<Beam> Beams;
			std::vector<Field> Fields;
			std::vector<Plate> Plates;
			std::vector<Button> Buttons;
			std::vector<Dispenser> Dispensers;
			std::vector<Receiver> Receivers;
			std::vector<Door> Doors;
			std::vector<Lamp> Lamps;
			std::vector<Pad> Pads;
			std::vector<Updraft> Updrafts;
			std::vector<Trail> Trails;
			std::vector<Pool> Pools;
			std::vector<Vent> Vents;
			std::vector<Basket> Baskets;
			std::vector<Squad> Squads;
			std::vector<GelSource> GelSources;
			std::vector<Platform> Platforms;
			std::vector<Walkway> Walkways;
			std::vector<Sentry> Sentries;

			bool IsOn(std::uint32_t needs) const { return Helped || (needs & ~Signals) == 0; }
		};

		// Something loose that devices act on, as of this step.
		struct Loose
		{
			entt::entity Entity = entt::null;
			Engine::BodyHandle Body;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			float Size = 0.5f; // Half its height.
			float Mass = 1.0f;
		};

		// PortalEndless.cpp.
		// Clears everything away and has the loader make and build the first one.
		void StartOver();

		// Every third one, between the large ones.
		bool IsPocket(int index) const { return (index + (pocketFirst ? 2 : 0)) % 3 == 2; }

		// On another thread.
		void MakeNext(int index);

		void StopMaking();

		// Ambient light, and what floats around the player, as the biome has them.
		void UpdateMood(float dt);

		// False: it has no place (PutInPlace), and was not added.
		bool AddChamber(Arena&& plan, int index, bool force);

		// Builds up to this many parts.
		void BuildSome(Chamber& chamber, std::size_t count);

		void RemoveChamber(int index);

		bool HasRift(const Chamber& chamber) const;

		// Adds chambers ahead, and takes away old ones without rifts. Those with one go on as
		// ever, however far away.
		void Stream();

		// The chambers' doors, sources, devices and beams, for one step.
		void UpdateChamber(Chamber& chamber, std::vector<Loose>& loose, float dt);

		void UpdateSources(Chamber& chamber, const std::vector<Loose>& loose, float dt);

		void UpdateDoors(Chamber& chamber, float dt);

		void UpdateDispenser(Chamber& chamber, Dispenser& dispenser, float dt);

		// Lies on a plate or in a basket.
		bool IsInUse(const Chamber& chamber, entt::entity cube) const;

		void UpdateMovers(Chamber& chamber, std::vector<Loose>& loose, float dt);

		void UpdateFields(Chamber& chamber, float dt);

		void UpdateBeam(Chamber& chamber, Beam& beam, std::vector<Loose>& loose, float dt);

		// Straight on until something stops it, also through rifts.
		std::vector<BeamRun> Trace(Beam& beam) const;

		// What a stream that is on does there.
		static std::optional<Engine::PortalCharacter::Stream> CarriedBy(const Beam& beam, const glm::vec3& position);

		std::optional<Engine::PortalCharacter::Stream> FindStream(const glm::vec3& position) const;

		void CarryAlong(const Beam& beam, std::vector<Loose>& loose, float dt);

		void ClearBridge(Beam& beam);

		void RemovePropOf(entt::entity entity, bool dissolve);

		void SolveChamber();

		// Says which planned spots no rift can be placed at, and which flights hit something.
		void CheckChamber() const;

		// Past its way in, or beside it.
		static bool IsInside(const Chamber& chamber, const glm::vec3& position);

		Chamber* FindChamber(const glm::vec3& position);

		void ShowBeam(Beam& beam, float dt);

		void ShowBolts(float dt);

		// PortalEndlessBuild.cpp; from BuildDevices on PortalEndlessRooms.cpp, and from Place on
		// PortalEndlessDevices.cpp.

		static glm::vec3 Turned(const Chamber& chamber, glm::vec3 v);

		// A direction, and a position, of the chamber's own space in the world.
		static glm::vec3 Along(const Chamber& chamber, const glm::vec3& v) { return Turned(chamber, { v.x, v.y, -v.z }); }

		static glm::vec3 At(const Chamber& chamber, const glm::vec3& p) { return chamber.Origin + Along(chamber, p); }

		// The other way around.
		static glm::vec3 ToLocal(const Chamber& chamber, const glm::vec3& position);

		static float Roll(Chamber& chamber, float low, float high);

		static glm::vec3 FromArena(const Chamber& chamber, const glm::vec3& p) { return p + chamber.Shift; }

		// Turns it so it goes on from where the last one ends. What is in its way is removed.
		// False: that has a rift in it, and it is not forced.
		bool PutInPlace(Chamber& chamber, bool force);

		void BuildChamber(Chamber& chamber);

		// Walls, floors and ceilings.
		void BuildCells(Chamber& chamber);

		void BuildWalls(Chamber& chamber, int way);

		void BuildFloors(Chamber& chamber, bool ceilings);

		// From the middle of a doorway's foot, out along a direction of the arena.
		void BuildPassage(Chamber& chamber, const glm::vec3& foot, int way, float length);

		void BuildDevices(Chamber& chamber);

		void BuildJobs(Chamber& chamber);

		void BuildSlant(Chamber& chamber, const glm::ivec2& cell, int way);

		// Behind a window.
		void BuildRoom(Chamber& chamber, const glm::vec3& middle, int way);

		void BuildLights(Chamber& chamber);

		void BuildScenery(Chamber& chamber);

		// A box given along and across a direction of the arena, from a point.
		void WayBlock(Chamber& chamber, PartKind kind, const glm::vec3& from, int way, const glm::vec3& min, const glm::vec3& max,
			std::optional<std::uint32_t> material = std::nullopt);

		// Of the chamber's biome.
		std::optional<std::uint32_t> PaneMaterial(const Chamber& chamber, PartKind kind) const;

		void Block(Chamber& chamber, PartKind kind, const glm::vec3& min, const glm::vec3& max,
			std::optional<std::uint32_t> material = std::nullopt);

		// A box with its own axes (the third is across the first two).
		void TurnedBlock(Chamber& chamber, PartKind kind, const glm::vec3& center, const glm::vec3& half, const glm::vec3& first,
			const glm::vec3& second);

		entt::entity Place(Chamber& chamber, const std::string& name, Engine::MeshLibrary::MeshHandle mesh, std::uint32_t material,
			const glm::vec3& position, const glm::vec3& scale, const glm::vec3& facing = glm::vec3(0.0f, 1.0f, 0.0f));

		// A model of Models/Fittings, whose +Y is to be `up` and whose +X `across`. `signal`: in place of
		// its material Signal.
		entt::entity PlaceFitting(Chamber& chamber, const std::string& name, std::string_view fitting, const glm::vec3& position,
			std::optional<std::uint32_t> signal = std::nullopt, const glm::vec3& up = glm::vec3(0.0f, 1.0f, 0.0f),
			const glm::vec3& across = glm::vec3(1.0f, 0.0f, 0.0f), const glm::vec3& scale = glm::vec3(1.0f));

		// An upright pipe that hangs from a flange, with another at every joint.
		void PlacePipe(Chamber& chamber, const std::string& name, const glm::vec3& foot, float top, float width);

		entt::entity PlaceEmitter(
			Chamber& chamber, const std::string& name, const Swim::Render::ParticleEmitterDesc& desc, const glm::vec3& position, bool emitting);

		void PlaceLight(Chamber& chamber, Engine::LightKind kind, const glm::vec3& position, const glm::vec3& color, float intensity,
			float range, bool shadows);

		static Box ToWorld(const Chamber& chamber, const glm::vec3& min, const glm::vec3& max);

		void AddKeepOut(Chamber& chamber, const glm::vec3& position, float size);

		// A ring on the floor.
		entt::entity AddMark(Chamber& chamber, const glm::vec3& position, float size, const glm::vec3& color, float brightness);

		void AddPlate(Chamber& chamber, const glm::vec3& position, std::size_t source);

		void AddButton(Chamber& chamber, const glm::vec3& position, std::size_t source, std::size_t dispenser, const glm::vec3& color);

		void AddDispenser(Chamber& chamber, const glm::vec3& position, float ceiling, const glm::vec3& button, std::uint32_t needs);

		// Gives half a door its collider, or takes it away.
		void SetDoorSolid(entt::entity half, bool solid);

		void AddDoor(Chamber& chamber, DoorKind kind, const glm::vec3& position, bool alongX, std::uint32_t needs);

		// On a face along `normal`: a shape for each signal, lit while it is on.
		void AddSign(Chamber& chamber, const glm::vec3& position, const glm::vec3& across, const glm::vec3& normal, std::uint32_t needs);

		void AddField(Chamber& chamber, const glm::vec3& position, const glm::vec3& across, float halfWidth, float height);

		void AddBeam(Chamber& chamber, BeamKind kind, const glm::vec3& position, const glm::vec3& direction, std::uint32_t needs);

		void AddReceiver(Chamber& chamber, const glm::vec3& position, const glm::vec3& normal, std::size_t source);

		void AddPad(Chamber& chamber, const glm::vec3& position, float size, const glm::vec3& target);

		// Its nozzle is over `position`, on the floor.
		void AddGelSource(Chamber& chamber, const glm::vec3& position, float ceiling, Engine::GelKind kind, std::uint32_t needs);

		void AddUpdraft(Chamber& chamber, const glm::vec3& position, float radius, float top, std::uint32_t needs);

		// Or a whole cube, which can hold a plate down.
		void AddToy(Chamber& chamber, const glm::vec3& position, bool cube);

		void AddVent(Chamber& chamber, const Arena::Device& device);

		// The tube between its ends, which one can look and shoot rifts through.
		void AddTube(Chamber& chamber, Vent& vent, const Arena::Device& device);

		void AddBasket(Chamber& chamber, const glm::vec3& position, std::size_t source);

		std::uint32_t Glow(const glm::vec3& color, float brightness = 4.5f) const;

		std::uint32_t Steel() const;

		// A cube that can be carried. Returns its index in `props`.
		std::size_t AddCube(const glm::vec3& position);

		static glm::vec3 SignalColor(std::size_t source);

		// PortalEndlessTrails.cpp.

		// From every job to all that needs it.
		void BuildTrails(Chamber& chamber);

		void UpdateTrails(Chamber& chamber, float dt);

		// PortalEndlessMovers.cpp.

		void AddPlatform(Chamber& chamber, const glm::vec3& from, const glm::vec3& to, std::uint32_t needs);

		void AddWalkway(Chamber& chamber, const glm::vec3& from, const glm::vec3& to, std::uint32_t needs);

		void AddSentry(Chamber& chamber, const glm::vec3& position, const glm::vec3& facing, std::size_t source);

		void UpdatePlatforms(Chamber& chamber, float dt);

		void UpdateWalkways(Chamber& chamber, float dt);

		void UpdateSentry(Sentry& sentry, float dt);

		// What rays do to them, all of them: they catch fire, and explode a little later.
		void UpdateFires(float dt);

		// Throws what is near, and sets fire to sentries right beside it. Removes it.
		void Explode(Sentry& sentry);

		// Which way a sentry would have to aim, when it sees the player, also through a rift, and
		// how far away they are.
		struct Aim
		{
			glm::vec3 Direction{ 0.0f, 0.0f, 1.0f };
			float Distance = 0.0f;
		};

		std::optional<Aim> FindAim(const glm::vec3& eye, const glm::vec3& forward) const;

		// Straight on, also through rifts, to what is in the way or the player.
		struct Shot
		{
			std::vector<std::pair<glm::vec3, glm::vec3>> Runs;
			bool HitsPlayer = false;
		};

		Shot TraceShot(const glm::vec3& from, const glm::vec3& along, float length) const;

		// A thin ray of light, for this frame.
		void ShowRay(const glm::vec3& from, const glm::vec3& to, float radius, const glm::vec3& accent, float strength, float flow);

		void FireBolt(Sentry& sentry, const glm::vec3& muzzle, const glm::vec3& direction);

		void UpdateGelSource(GelSource& source, bool hasRift, float dt);

		void UpdateVents(Chamber& chamber, std::vector<Loose>& loose, float dt);

		// Moves what is in its tube.
		void UpdateRiders(Vent& vent, std::vector<Loose>& loose, float dt);

		// Baskets and squads.
		void UpdateJobs(Chamber& chamber, const std::vector<Loose>& loose);

		void FinishJob(Chamber& chamber, std::size_t source, const glm::vec3& position);

		void ShowMovers(Chamber& chamber, float dt);

		glm::vec3 GetGroundVelocity(Engine::BodyHandle ground) const override;

		std::map<int, Chamber> chambers;
		std::map<std::string, int> partMeshes; // How many parts use each: the last one takes it along.
		int current = 0;
		std::uint32_t misfits = 0; // Plans for the next one that had no place.
		int solved = 0;
		std::uint32_t seed = 0;
		std::uint32_t firstDifficulty = 0;
		std::optional<std::uint32_t> firstSeed; // Asked for by a command, like `rebuild`.
		bool rebuild = false;
		std::deque<Arena::Traits> history;	// Of the last large chambers,
		std::deque<Arena::Puzzle> pockets;	// and what the last small ones were about.
		bool pocketFirst = false;
		Swim::Jobs::BackgroundTask<Arena> making; // What comes next.
		int makingIndex = -1;
		float poolsAt = 0.0f;
		bool moodSet = false;
		std::vector<Bolt> bolts;
		std::unique_ptr<Engine::VfxDirector> effects;
		float worldTime = 0.0f;
		float sizzleAt = 0.0f;
		float fieldAt = 0.0f;
		Engine::SceneAudio::LoopId updraftLoop = 0;
		Engine::SceneAudio::LoopId bridgeLoop = 0;
		Engine::SceneAudio::LoopId streamLoop = 0;
		Engine::SceneAudio::LoopId rayLoop = 0;
		Engine::SceneAudio::LoopId fieldLoop = 0;
		Engine::SceneAudio::LoopId hazardLoop = 0;
		Engine::SceneAudio::LoopId gelLoop = 0;
		Engine::SceneAudio::LoopId platformLoop = 0;
		Engine::SceneAudio::LoopId ventLoop = 0;
		Engine::PhysicsMaterialHandle bridgeMaterial;

	};

} // namespace Portals
