#pragma once

#include "Game/ManCat/ManCatCape.h"
#include "Game/ManCat/ManCatCity.h"
#include "Game/ManCat/ManCatInput.h"
#include "Game/ManCat/ManCatLook.h"
#include "Game/ManCat/ManCatRig.h"

#include "Game/ThemedPause.h"
#include "Engine/Systems/Audio/SceneAudio.h"
#include "Engine/Systems/Physics/Ragdoll.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/GameGraphics.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <array>
#include <deque>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace Game::ManCat
{

	// Settings the console and the menus change (shared by the scenes).
	struct Session
	{
		bool Autopilot = false;
		int StartArena = -1; // Begin beside this arena (tests, the autopilot demo).
		std::string NextScene = "ManCatMenu";
		std::string NextTitle;
		// Development: save a frame every ShotEvery seconds of play into ShotFolder (mancat_shots).
		std::string ShotFolder;
		float ShotEvery = 0.0f;
		int ShotCount = 0;
		bool HideHud = false; // mancat_hud off: only the picture (the loading screen photo).
	};

	Session& GetSession();

	// --- Characters ---------------------------------------------------------------------------

	// What every character shares: its skinned entities, pose, action clip and ragdoll.
	struct Actor
	{
		Look Kind = Look::Thug;
		entt::entity Body = entt::null;
		entt::entity Fur = entt::null;
		entt::entity Eyes = entt::null;
		entt::entity CapeEntity = entt::null;
		// Dazed: little stars whirling round the head (stunned, floored, beaten down); they
		// burst away when he is knocked out.
		std::array<entt::entity, 5> Stars{ entt::null, entt::null, entt::null, entt::null, entt::null };
		float Halo = 0.0f;		// 0..1, eased in and out.
		float HaloBurst = -1.0f; // Seconds since the stars burst (knockout); -1 when not bursting.
		float HaloSpin = 0.0f;
		glm::vec3 Position{ 0.0f }; // Feet.
		glm::vec3 Velocity{ 0.0f };
		float Yaw = 0.0f; // 0 faces -Z.
		// What is drawn chases the simulation: a facing set outright (a strike turning him to
		// his target) turns over a few frames, and a position jump faster than any movement
		// (a snap onto a target, a shove) slides out, so nothing pops. Large jumps (respawns)
		// cut straight over.
		float ShownYaw = 0.0f;
		// Foot IK: the ground under each foot relative to his own floor (sensed each frame
		// while he stands or walks), and how much the IK applies (eased to 0 in the air).
		std::array<float, 2> FootGround{ 0.0f, 0.0f };
		float FootIk = 0.0f;
		// Hand IK: one hand reaching a point in the world (a counter catching a wrist).
		glm::vec3 HandTarget{ 0.0f };
		float HandIk = 0.0f;
		bool HandLeft = true;
		glm::vec3 ShownOffset{ 0.0f };
		glm::vec3 LastLogical{ 0.0f };
		bool ShownReady = false;
		// The whole body tilted about its middle (radians): pitch nose up, roll right side up.
		// Driven through a spring, so leans swing and settle (gliding, the grapnel, sprinting).
		float Pitch = 0.0f;
		float Roll = 0.0f;
		float PitchRate = 0.0f;
		float RollRate = 0.0f;
		Pose Base;
		JointMatrices Joints{};
		Palette Skin;
		std::uint64_t Revision = 1;
		float Time = 0.0f;
		float Stride = 0.0f;
		// The action on top of the base pose.
		ClipId Action = ClipId::Count;
		float ActionTime = 0.0f;
		float ActionSpeed = 1.0f;
		float ActionHold = 0.0f; // Seconds to hold the last frame (windups).
		bool ActionMirror = false; // The clip played mirrored (a left-handed take on a right-handed move).
		Pose ActionStyle;		   // A small additive twist on the clip (each blow a little different).
		float Seed = 0.0f;		   // Per character: the idle fidgets and sway never line up across a crowd.
		// Follow-through: a spring the body's own acceleration knocks about, so arms, head and
		// chest lag behind starts, stops, turns and landings and settle after.
		glm::vec3 SwayLast{ 0.0f };
		glm::vec3 SwayVelocity{ 0.0f };
		glm::vec3 Sway{ 0.0f };
		glm::vec3 SwayRate{ 0.0f };
		bool SwayReady = false;
		float Weight = 0.0f;
		Pose ActionPose; // The last sampled action frame (blended out when it ends).
		// Smooth changes: a new base pose (a new movement state) crossfades from the pose shown
		// when it changed; a new action crossfades from the pose shown when it started.
		Pose LastPose;
		bool HasLastPose = false;
		int BaseKey = -1;
		Pose BlendFrom;
		float BlendT = 1.0f;
		float BlendLength = 0.2f;
		Pose ActionFrom;
		float ActionIn = 1.0f;
		float ActionInLength = 0.08f;
		// Physics takes over (knocked down or out); blending back when it gets up.
		std::unique_ptr<Engine::Ragdoll> Body2;
		std::array<glm::mat4, JointCount> RagdollOffset{};
		JointMatrices RagdollWorld{};
		float RagdollTime = 0.0f;
		float GetUpBlend = 0.0f; // 1 at the start of getting up, falling to 0.
		JointMatrices GetUpFrom{};
		bool Frozen = false;
		bool PoseFrozen = false; // Settled ragdoll: the palette is no longer updated.
		// The hit reaction: a spring knocked by each blow from where it came (x: pushed to the
		// body's right, y: pushed back), bending the spine, snapping the head, stepping the hips.
		glm::vec2 React{ 0.0f };
		glm::vec2 ReactRate{ 0.0f };
		float ReactTwist = 0.0f;
		float ReactTwistRate = 0.0f;
		// Where the head looks (world), and how much (0 none): thugs track the hero.
		glm::vec3 LookAt{ 0.0f };
		float LookWeight = 0.0f;
	};

	enum class EnemyState : std::uint8_t
	{
		Waiting, // Not yet aware.
		Circling,
		Approach, // Closing in to attack.
		Windup,
		Attack,
		Stagger,
		Blocking,
		Stunned,
		Frozen,
		Yanked,
		Beaten,	   // Held in a beatdown.
		Down,	   // Ragdoll; gets back up.
		GettingUp,
		Out,	   // Unconscious.
		FetchChair,
		LiftChair,
		ChairWindup,
		ChairThrow,
		Dodge,
	};

	struct Enemy : Actor
	{
		int Arena = -1;
		EnemyState State = EnemyState::Waiting;
		float Timer = 0.0f;
		float Health = 3.0f;
		float MaxHealth = 3.0f;
		float Cooldown = 2.0f;
		float Windup = 0.7f;	// Seconds the attack takes to land after it shows.
		float Orbit = 0.0f;		// Angle round the player.
		float Range = 5.0f;		// Preferred circling distance.
		int Chair = -1;			// Held or fetched.
		bool Armed = false;		// A bat or a blade.
		bool Zapped = false;
		float Flinch = 0.0f;	// Additive hit reaction.
		glm::vec3 YankFrom{ 0.0f };
		int Hits = 0;			// Times knocked down.
		float Sparks = 0.0f;	// Seconds of electric sparks left (zapped).
		float SparkClock = 0.0f;
		float Speed = 0.0f;		// Ground speed this frame (for the stride).
		bool Countered = false; // Chosen by the counter playing now.
		float Caught = 0.0f;	// Seconds a counter holds him by the wrist (frozen mid-swing).
		glm::vec3 Home{ 0.0f };	 // Where he stood when the arena filled (he loiters round it).
		glm::vec3 Wander{ 0.0f }; // Loitering: where he is strolling to.
		float WanderTimer = 0.0f;
		glm::vec3 Steer{ 0.0f };
		glm::vec3 Shove{ 0.0f }; // Knocked back by a blow: slides him and dies away (no snapping).
		float Hips = 0.0f;       // Hips turned toward the way he walks (eased).
		float Gait = 0.0f;       // 0 standing .. 1 walking (eased, so starting and stopping blend).  // Smoothed walking velocity (no jitter when the crowd shuffles).
		float LodClock = 0.0f;	  // Time banked by a far thug updated less often.
		float RagdollStill = 0.0f; // Seconds the knocked-out body has lain still on the ground.
		int Variant = 0;		   // Which of his attacks this one is (picked at the windup).
		float Stranded = 0.0f;	   // Seconds stood well above or below his fight (flung onto a roof).
		bool Alive() const { return State != EnemyState::Out; }
		bool Standing() const { return State != EnemyState::Out && State != EnemyState::Down && State != EnemyState::GettingUp; }
	};

	enum class PlayerMode : std::uint8_t
	{
		Perch,
		Ground,
		Air,
		Glide,
		Grapple,
		Climb,
		Slide,
		WallRun, // Feet on a wall: along it, or straight up it, until he kicks off.
		Fight, // A strike, counter, stun or takedown is playing.
		Dead,
	};

	enum class Gadget : std::uint8_t
	{
		Caterang = 1,
		Claw,
		Gel, // Explosive gel: thrown, it sticks; double tap while looking at it to set it off.
		Zapper,
		Ice,
	};

	struct Player : Actor
	{
		PlayerMode Mode = PlayerMode::Perch;
		float Health = 100.0f;
		int Combo = 0;
		int BestCombo = 0;
		float ComboTimer = 0.0f;   // Real seconds left before the combo drops.
		int Meter = 0;			   // Special charge (hits since the last special).
		bool Freeflow = false;
		float CritOpen = -1.0f;	   // Real time the crit window opened (-1: closed).
		bool CritQueued = false;
		float Invulnerable = 0.0f; // Seconds.
		float Lockout = 0.0f;	   // Counter spam penalty.
		float CounterBuffer = 0.0f; // Real seconds a counter press still waits for a swing to answer.
		int CounterWhiffs = 0;      // Presses that answered nothing, lately (three: a short lockout).
		float CounterWhiffClock = 0.0f;
		float RiposteUntil = -1.0f; // Real time the riposte window after a parry closes.
		int RiposteTarget = -1;     // Who the riposte goes to.
		// The fight move playing.
		int Target = -1;
		glm::vec3 LungeFrom{ 0.0f };
		glm::vec3 LungeTo{ 0.0f };
		float MoveTime = 0.0f;
		float MoveImpact = 0.2f;
		float CatchTime = 0.0f; // A counter: when his hand closes on the swinging wrist.
		bool Caught = false;	// A counter: the catch has happened.
		float MoveLength = 0.4f;
		bool Landed = false;
		bool MoveIsCrit = false;
		enum class Move : std::uint8_t
		{
			Strike,
			Counter,
			Stun,
			Takedown,
			Special,
			Evade,
			Throw,
			Hurt,
			Beatdown,
			Vault, // Over a thug's back, a hand planted on him.
			Slam,  // Up off a stunned thug and down on him.
		} Kind = Move::Strike;
		// A long freeflow leap flies in its own pose; the strike's clip starts so its blow lands
		// on arrival.
		ClipId PendingClip = ClipId::Count;
		float ClipStart = 0.0f;
		float ClipSpeed = 1.0f;
		std::array<float, 3> StunTimes{}; // Three cape stuns in quick succession: the ultra stun.
		int StunCursor = 0;
		bool UltraStun = false;
		int Special = 0;
		std::vector<int> Chain; // Nine Lives targets.
		ClipId LastClip = ClipId::Count;
		std::array<ClipId, 4> RecentClips{ ClipId::Count, ClipId::Count, ClipId::Count, ClipId::Count };
		bool StrikeMirror = false; // This strike plays on the other side (a right jab for a left one).
		Pose StrikeStyle;		   // Its own small twist: lower, more turned, the head tucked.
		// Traversal.
		glm::vec3 GrapplePoint{ 0.0f };
		glm::vec3 GrappleOutward{ 0.0f };
		float GrappleTime = 0.0f;
		bool Boost = false;
		float GrappleHeld = 0.0f; // Seconds the grapple button has been held this pull.
		bool AutoGlide = false;   // Launched by a boost: the wings open at the top of the climb.
		bool Rolled = false;      // This jump already turned into a dodge roll.
		bool WallUp = false;      // The wall run goes straight up (hit head on), not along.
		glm::vec3 WallNormal{ 0.0f }; // The wall he runs on, pointing out of it.
		glm::vec3 WallLast{ 0.0f };   // The last wall run on: not the same wall twice in one jump.
		float WallTime = 0.0f;
		int WallRuns = 0;             // Wall runs since the feet last touched the ground.
		// Off a wall (or out of a jump) straight at a thug: a flying takedown that lands on him.
		int BounceTarget = -1;
		float BounceTime = 0.0f;
		float GrappleBlocked = 0.0f; // Seconds the pull has been held up against something in the way.
		bool BounceWall = false;	 // The flying takedown came off a wall (it always knocks out).
		bool GrappleClimb = false; // Pulling up over an edge the grapnel reached (a late boost still works).
		float FlightPath = 0.0f;  // Gliding: the climb angle of the flight (radians, up positive).
		float GlideOpen = 0.0f;   // 0..1 into the wings opening.
		float LastYaw = 0.0f;
		float YawRate = 0.0f;
		float TurnRate = 0.0f;  // The facing's own angular speed (eased turns, not snaps).
		float LastSpeed = 0.0f; // Flat speed last frame, for the lean into acceleration.
		float SpeedRate = 0.0f;
		bool Pivoting = false;  // Planting to turn back the way he came.
		float Brake = 0.0f;     // 0..1: braking to a stop (the stop pose).
		glm::vec2 LeanSpine{ 0.0f }; // The spine's lean into turns (x) and acceleration (y), eased.
		float Dive = 0.0f;
		float DiveSpeed = 0.0f;
		float Bank = 0.0f;
		float SlideTime = 0.0f;
		glm::vec3 ClimbFrom{ 0.0f };
		glm::vec3 ClimbTo{ 0.0f };
		float ClimbTime = 0.0f;
		float AirTime = 0.0f;
		float StepPhase = 0.0f;
		float DeadTime = 0.0f;
		int Lives = 9;
		Perch Respawn;
		// Gadgets.
		Gadget Selected = Gadget::Caterang;
		bool Aiming = false;
		std::array<float, 6> Cooldown{};
		int QueuedStrike = -1; // After the claw's yank.
		bool HardHit = false;  // The strike knocks down (the claw's pull ends in one).
		// The beatdown: mashing strike on a stunned thug.
		std::array<float, 10> StrikeTimes{};
		int StrikeCursor = 0;
		int BeatHits = 0;
		float BeatIdle = 0.0f;
		// Score.
		int Xp = 0;
		int FightXp = 0;
		int FightHits = 0;
		int FightCounters = 0;
		int FightCrits = 0;
		int FightSpecials = 0;
		int FightGadgets = 0;
		int FightDamage = 0;
		std::vector<ClipId> FightMoves;
	};

	struct Chair
	{
		entt::entity Entity = entt::null;
		int Arena = -1;
		glm::vec3 Home{ 0.0f };
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 Spin{ 0.0f };
		enum class State : std::uint8_t
		{
			Resting,
			Carried,
			Thrown,
			Returned, // Countered back at the thrower.
			Broken,
		} Status = State::Resting;
		int Holder = -1;
		int Target = -1; // Returned: the enemy it flies at.
		float Timer = 0.0f;
	};

	struct Projectile
	{
		Gadget Kind = Gadget::Caterang;
		entt::entity Entity = entt::null;
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		int Target = -1;
		float Life = 3.0f;
		bool Lob = false;	   // Falls under gravity (spray, ice).
		bool Storm = false;	   // Caterang storm: knocks out what it hits.
		float Spin = 0.0f;
	};

	// A blob of explosive gel stuck where it landed.
	struct GelCharge
	{
		entt::entity Entity = entt::null;
		glm::vec3 Position{ 0.0f };
		glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
		float Age = 0.0f;
		float Fuse = -1.0f; // Counting down once set off.
		bool Highlighted = false;
		std::uint32_t Outline = 0;
	};

	enum class ArenaState : std::uint8_t
	{
		Empty,
		Active,
		Cleared,
	};

	// --- The game -------------------------------------------------------------------------------

	class ManCatGame : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  protected:

		friend class Autopilot;

		void CaptureMouse(bool value);

		// ManCatGame.cpp
		void BuildWorld();
		void StartSounds(bool arenaAmbience);
		void UpdateCamera(float realDt, const Controls& controls);
		void UpdateWorld(float dt, float realDt);
		void UpdateAudio(float dt, float realDt);
		void UpdateVision(float realDt);
		void ApplyScreenJuice();
		void SetSlowMotion(float scale, float realSeconds);
		void BuildPause();
		void HitStop(float realSeconds);
		void Shake(float amount);
		void Spark(const glm::vec3& at, const glm::vec3& colour, int count, float speed);
		void Dust(const glm::vec3& at, float amount); // A ring of grit kicked up (landings, slams).
		void UpdateStreaks(float realDt);			   // Air rushing past a fast glide, dive or grapnel pull.
		float streakClock = 0.0f;
		void Message(const std::string& text, float seconds, bool big = false);

		// ManCatActors.cpp
		void SpawnActor(Actor& actor, Look look, const glm::vec3& at, float yaw);
		void DestroyActor(Actor& actor);
		void PlayClip(Actor& actor, ClipId clip, float speed = 1.0f, float hold = 0.0f);
		// key: which base pose this is (a change crossfades over `blend` seconds; -1 never does).
		void AnimateActor(Actor& actor, float dt, const Pose& base, float alert, int key = -1, float blend = 0.2f);
		// Knocks the hit-reaction spring: `push` is the world direction the blow drives the body.
		static void Jolt(Actor& actor, const glm::vec3& push, float strength);
		// The floor under each foot for the foot IK, eased in (planted) or out (in the air).
		void SenseFeet(Actor& actor, bool planted, float dt);
		void ApplyPose(Actor& actor, const Pose& pose);
		void StartRagdoll(Actor& actor, const glm::vec3& impulse, float spin = 0.0f);
		void UpdateRagdoll(Actor& actor, float dt);
		void EndRagdoll(Actor& actor);
		glm::mat4 ActorWorld(const Actor& actor) const;
		glm::vec3 JointWorld(const Actor& actor, Joint joint) const;
		void UploadSkin(Actor& actor);

		// ManCatPlayer.cpp
		void UpdatePlayer(float dt, float realDt, const Controls& controls);
		void UpdateTraversal(float dt, const Controls& controls);
		void StartGrapple(const LedgeHit& ledge);
		void Land();
		void KillPlayer(const glm::vec3& push);
		void RespawnPlayer();
		glm::vec3 MoveDirection(const Controls& controls) const;
		bool InFight() const;
		void UpdatePlayerPose(float dt);
		void UpdateCape(float dt, bool teleported);
		void UpdateLean(float dt, float realDt);
		// A flying takedown: off a wall kick or out of a jump, at the thug ahead along `heading`.
		bool BeginBounce(const glm::vec3& heading, bool offWall);
		void LandBounce();
		void UpdateRope();

		// ManCatCombat.cpp
		void UpdateCombat(float dt, float realDt, const Controls& controls);
		int PickTarget(const glm::vec3& direction, float reach, bool allowDown) const;
		void BeginStrike(int target, bool crit, float minImpact = 0.0f);
		void BeginCounter();
		void BeginStun();
		void BeginEvade(const glm::vec3& direction);
		// Double tap at a thug: over his back (a hurdle), or off a stunned one and down on him
		// (the slam). False when nobody is there to vault.
		bool BeginVault(const glm::vec3& direction);
		void BeginSpecial(int which);
		void LandPlayerMove();
		void HitEnemy(int index, const glm::vec3& direction, float damage, bool crit, bool knockOut);
		void KnockDown(int index, const glm::vec3& direction, float force, bool out);
		void HurtPlayer(float damage, const glm::vec3& from);
		void AddCombo(int hits, int meter);
		void BreakCombo();
		void UpdateEnemies(float dt, float realDt);
		void UpdateEnemy(int index, float dt);
		void UpdateHalos(float dt);
		// Gadgets as things (ManCatGadgets.cpp): their models and icons, the aim.
		void EnsureGadgetArt();
		void UpdateGadgetVisuals(float dt);
		std::uint32_t GadgetIconIndex(int gadget);
		glm::vec3 AimRay() const;
		int AimAt(glm::vec3& point) const; // The thug under the crosshair (or -1), and the point aimed at.
		void ScheduleAttacks(float dt);
		void UpdateArenas();
		void SpawnArena(int arena);
		void ClearArena(int arena);
		void EndFight(int arena);
		void UpdateChairs(float dt);
		void FireGadget(Gadget gadget, int target, const glm::vec3& aimPoint);
		void UpdateProjectiles(float dt);
		void GadgetHit(Projectile& projectile, int enemy, const glm::vec3& at);
		void Burst(Gadget gadget, const glm::vec3& at);
		void Zap(int target);
		// Current crawling over a body: arcs that wind round the surface along a limb or the
		// trunk (never straight through it), `count` paths at a time.
		void ArcsOverBody(const Actor& actor, int count, float width, float life, float intensity);
		void StickGel(const glm::vec3& at, const glm::vec3& normal);
		void UpdateGel(float dt, const Controls& controls);
		void Detonate(GelCharge& gel);
		void BeginBeatdown(int target);
		int NearestEnemy(const glm::vec3& from, float range, bool standingOnly, int skip = -1) const;
		int ActiveArena() const { return activeArena; }

		// ManCatHud.cpp
		void BuildHud();
		void UpdateHud(float realDt);

		// The level.
		std::shared_ptr<const CityData> city;
		NightCity night;
		Graphics::Look look{ Graphics::Game::ManCat };
		ThemedPause pause;
		bool startWas = false;
		Engine::SceneAudio sounds;
		std::unique_ptr<Engine::VfxDirector> effects;
		std::shared_ptr<Engine::PyroVolumes> pyro;
		CharacterMaterials materials;
		std::vector<entt::entity> cityEntities;

		// The cast.
		Player player;
		Cape cape;
		Palette capeSkin;
		float capeGlide = 0.0f;
		float gustCooldown = 0.0f;
		std::vector<Enemy> enemies;
		std::vector<Chair> chairs;
		std::vector<Projectile> projectiles;
		std::vector<GelCharge> gels;
		int gelLooked = -1;
		std::vector<ArenaState> arenas;
		std::vector<float> arenaAway; // Seconds since the player left.
		std::vector<bool> arenaAnnounced; // The fight began (its banner shown, its stats reset).
		void AnnounceArena(int arenaIndex);
		int activeArena = -1;
		int clearedCount = 0;
		std::vector<int> clearedOnce;
		entt::entity rope = entt::null;
		entt::entity claw = entt::null;
		std::uint32_t ropeMaterial = 0;
		glm::vec3 ropeEnd{ 0.0f };
		float ropeShow = 0.0f;
		int clawTarget = -1;
		std::array<std::uint32_t, 6> gadgetMaterials{};
		std::array<Engine::MeshLibrary::MeshHandle, 6> gadgetMeshes{};
		bool gadgetArtReady = false;
		entt::entity heldGadget = entt::null;
		int heldKind = 0;
		float heldShow = 0.0f;
		std::array<entt::entity, 14> arcDots{};
		entt::entity aimRing = entt::null;
		std::uint32_t aimMarkMaterial = 0;
		int aimTarget = -1;
		glm::vec3 aimPoint{ 0.0f };
		float aimClock = 0.0f;
		float scanClock = 0.0f;
		float moveBlur = 0.0f; // 0..1: a blow or a fast move is on (a longer shutter for the limbs' streaks). // Seconds Cat Vision has been on (its sonar pings).
		std::array<std::uint32_t, 6> gadgetIcons{};
		Engine::MeshLibrary::MeshHandle starMesh;
		std::uint32_t starMaterial = 0;

		// Freeflow: what the next strike will be (buffered during a move), the attack scheduler.
		bool bufferedStrike = false;
		bool bufferedCrit = false;
		glm::vec3 bufferedDirection{ 0.0f };
		float attackClock = 1.0f;
		std::vector<int> countered;
		float trailClock = 0.0f;
		float shotClock = 0.0f;
		int shotsTaken = 0;

		// Controls and camera.
		ControlReader reader;
		Controls controls;
		std::shared_ptr<class Autopilot> autopilot;
		bool mouseCaptured = false;
		float cameraYaw = 0.0f;
		float cameraPitch = -0.2f;
		float cameraDistance = 4.5f;
		glm::vec3 cameraPivot{ 0.0f };
		glm::vec3 cameraFollowed{ 0.0f }; // Where the pivot's target was last frame (it is carried along with it).
		glm::vec3 cameraLagVelocity{ 0.0f };
		float cameraHold = 6.0f;		  // How far out the camera may sit (eased in front of walls, out after).
		float cameraLift = 0.0f;		  // Eased lift over rooftops and kerbs under the camera.
		glm::vec3 cameraEye{ 0.0f };
		float cameraFov = 62.0f;
		float shake = 0.0f;
		// Screen juice: speed edge blur, colour split, flashes, FOV kicks and a steady rumble
		// at speed (set by traversal and combat, applied by the camera).
		float speedFeel = 0.0f;  // 0..1 from the hero's speed.
		float zoomKick = 0.0f;   // Radial blur punch (boost, dive, launches).
		float fovKick = 0.0f;    // Degrees, decays.
		float aberrationKick = 0.0f;
		float flash = 0.0f;
		glm::vec3 flashColour{ 1.0f };
		float rumble = 0.0f;     // Continuous shake (reeling, diving), not decaying.
		float flapTimer = 0.0f;
		float swoop = 0.0f;      // Pull-out of a dive bomb.
		void Kick(float zoom, float fov, float aberration, float shakeAmount);
		void Flash(const glm::vec3& colour, float amount);
		bool cameraCut = true;
		std::optional<LedgeHit> ledge;
		float ledgeSearch = 0.0f;

		// Time.
		float realTime = 0.0f;
		float slowScale = 1.0f;
		float slowLeft = 0.0f;	 // Real seconds.
		float stopLeft = 0.0f;	 // Hit stop, real seconds.
		float appliedScale = 1.0f;

		// Cat Vision.
		bool vision = false;
		float visionBlend = 0.0f;
		std::vector<std::uint32_t> visionHandles;

		// Audio.
		Engine::SceneAudio::LoopId cityLoop = 0;
		Engine::SceneAudio::LoopId windLoop = 0;
		Engine::SceneAudio::LoopId glideLoop = 0;
		float rushLevel = 0.0f; // The air-rush loop's eased level (no jumps as speed and state change).
		Engine::SceneAudio::LoopId ambientMusic = 0;
		Engine::SceneAudio::LoopId fightMusic = 0;
		std::vector<Engine::SceneAudio::LoopId> arenaLoops;
		float fightMix = 0.0f;
		float duck = 0.0f; // Music ducked for a special.
		struct PendingSound
		{
			std::string Name;
			float Delay;
			float Volume;
			glm::vec3 Position;
			bool Positional;
		};
		std::vector<PendingSound> pending;
		float stepTimer = 0.0f;

		// HUD.
		std::shared_ptr<Swim::UI::UiDocument> hud;
		struct HudNodes
		{
			Swim::UI::UiNodeId Root, Health, HealthFill, Combo, ComboLabel, ComboBar, ComboBarFill, Freeflow, Crit, Message, SubMessage, Arena,
				Objective, Vision, Help, HelpPanel, Reticle, Ledge, Xp, Banner, BannerText, BannerDetail, Lives, Specials, Gadgets, AutoLabel;
			std::array<Swim::UI::UiNodeId, 4> Special{};
			std::array<Swim::UI::UiNodeId, 4> SpecialFill{};
			std::array<Swim::UI::UiNodeId, 4> SpecialKey{};
			std::array<Swim::UI::UiNodeId, 7> BannerLines{};
			Swim::UI::UiNodeId ArenaDetail, Legend, Hint, ComboBlock, GadgetName;
			std::array<Swim::UI::UiNodeId, 5> Gadget{};
			std::array<Swim::UI::UiNodeId, 5> GadgetFill{};
			std::array<Swim::UI::UiNodeId, 5> GadgetIcon{};
			std::vector<Swim::UI::UiNodeId> Counters;
			std::vector<std::array<Swim::UI::UiNodeId, 3>> CounterBars;
			std::vector<Swim::UI::UiNodeId> Tags;
		} nodes;
		std::string messageText;
		float messageTime = 0.0f;
		bool messageBig = false;
		float critFlash = 0.0f;
		float comboPulse = 0.0f;
		float bannerTime = 0.0f;
		bool showHelp = false;
		float helpTime = 10.0f; // The controls show for the first seconds.
		entt::entity hudCanvas = entt::null;
		float arenaBanner = 0.0f;
		std::string arenaText;

		std::mt19937 random{ 9u };

	};

} // namespace Game::ManCat
