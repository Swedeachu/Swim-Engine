#pragma once

#include "Sim/SimMath.h"

#include <array>
#include <cstdint>
#include <vector>

// What a match looks like from outside: a snapshot of every tick (all that is drawn, live, in a
// replay or on another channel, comes from one of these) and the events between them.
namespace SuperStrikers
{

	inline constexpr int MaxPerTeam = 11; // The keeper included.
	inline constexpr int MaxPlayers = MaxPerTeam * 2;
	inline constexpr int PowerSlots = 2;
	inline constexpr int MaxHazards = 24;
	inline constexpr int TeamCount = 12;
	inline constexpr int StadiumCount = 5;

	enum class Role : std::uint8_t
	{
		Keeper,
		Captain,
		Minion,
	};

	// What a player's body is doing. ActionTime runs from 0 to ActionLength; Contact (a share of
	// it) is when the foot meets the ball, the tackle bites or the dive is at full stretch.
	enum class Action : std::uint8_t
	{
		Move,		// Standing, jogging, running, sprinting, by the velocity; dribbling with HasBall.
		Jockey,		// Side-on and low, facing the ball.
		ShortPass,	// Side foot.
		LongPass,	// Lobs, crosses, switches: laces, leaning back.
		Shot,		// Laces, full swing.
		Finesse,	// Curled with the inside.
		Chip,
		Volley,		// First time, ball at knee to chest height.
		Header,
		BicycleKick,
		Trap,		// First touch: chest, thigh or sole by the ball's height.
		Skill,		// Variant: SkillMove.
		StandTackle,
		SlideTackle,
		BigHit,		// A shoulder charge meant to hurt.
		Stumble,	// Knocked off balance, stays up.
		KnockDown,	// Thrown off the feet, on the ground, until GetUp.
		GetUp,
		ChargeShot, // Winding up with the ball at the feet, held.
		SuperCharge, // The super strike's meter is up: rising off the ground, wreathed in it.
		SuperStrike, // And struck.
		Ability,	// A captain's own move (Variant: AbilityKind).
		UsePower,	// Throws or triggers a power-up (Variant: PowerUp).
		Stunned,	// Dizzy, electrified.
		Frozen,		// In a block of ice.
		Floating,	// Lifted off the pitch, helpless.
		KeeperReady, // On the toes, arms out.
		KeeperDive,	// Variant 0 low, 1 middle, 2 high; Lean its direction (-1 the keeper's left, 1 right).
		KeeperCatch, // Standing save, into the hands.
		KeeperSmother, // At the feet of an attacker.
		KeeperHold,	// The ball in the hands.
		KeeperThrow,
		KeeperPunt,
		KeeperBeaten, // On the ground watching it go in.
		ThrowInHold, // Ball overhead at the line.
		ThrowIn,
		SetPieceWait, // Over a dead ball.
		Celebrate,	// Variant: which dance.
		Dejected,
		Protest,	// At the referee after a card.
		Off,		// Sent off or in the sin bin: beside the pitch.
		Agony,		// Fouled: on the ground, making the most of it. Variant: which act.
		WarmUp,		// Before the match: stretching and hopping about. Variant: which exercise.
		Count
	};

	// Variants of actions that have more than one way of doing them.
	inline constexpr int VolleyScissors = 1; // Side-on, both legs off the ground.
	inline constexpr int VolleyScorpion = 2; // The ball behind the back, met with the heels.
	inline constexpr int HeaderDiving = 1;	 // Full length, low.
	inline constexpr int CelebrationCount = 14;
	inline constexpr float SuperSwing = 1.30f;	 // Seconds of Action::SuperStrike, from the wind-up to the landing,
	inline constexpr float SuperContact = 0.45f; // and when in them the foot is at the ball.
	inline constexpr int RageCount = 8;		 // Action::Dejected: 0 plain sorrow, the rest temper.
	inline constexpr int ProtestCount = 4;
	inline constexpr int AgonyCount = 3;
	inline constexpr int WarmUpCount = 7;

	// The walk-on, in seconds: the ground, a look at one of each side getting warm, the two captains, and
	// everybody running to their places.
	inline constexpr float WalkOnGround = 3.4f;
	inline constexpr float WalkOnWarm = 2.4f;	 // Each of two.
	inline constexpr float WalkOnCaptain = 1.9f; // Each of two.
	inline constexpr float WalkOnCaptains = WalkOnGround + 2.0f * WalkOnWarm;
	inline constexpr float WalkOnPlaces = WalkOnCaptains + 2.0f * WalkOnCaptain;
	inline constexpr float WalkOnSeconds = WalkOnPlaces + 2.6f;

	enum class SkillMove : std::uint8_t
	{
		None,
		StepOver,	 // Flick sideways on the run.
		BodyFeint,
		DragBack,	 // Back: the sole pulls it behind.
		Roulette,	 // A full turn over the ball.
		ElasticoOut, // Outside then snapped inside.
		HeelFlick,	 // Forward: past the defender with the heel.
		Rainbow,	 // Over both heads.
		Nutmeg,		 // Between the legs, collected behind.
		BallRoll,
		FakeShot,
		HeelToHeel,
		Scoop,		 // Lifts it over a slide tackle.
		WallPop,	 // Off the boards and past.
		AroundWorld, // Standing: juggling show.
		SombreroFlick,
		Count
	};

	enum class PowerUp : std::uint8_t
	{
		None,
		NitroBoots,	  // The whole team, faster for a while.
		GreaseSlick,  // Slippery puddles where the other side is.
		PowderKeg,	  // A barrel rolled upfield: whoever is near when it blows flies.
		SeekerCans,	  // Spray cans that chase opponents.
		FreezeFizz,	  // A shaken bottle: a fan of frost.
		IronHide,	  // Nobody can knock the user down, and they bowl over all they touch.
		MagnetGlove,  // The ball comes to the user.
		WreckingBall, // Off a crane, once across the pitch. Rare.
		Count
	};

	enum class AbilityKind : std::uint8_t
	{
		RamRaid,	 // A charge through everyone in the way.
		Undertow,	 // Ball and opponents dragged in.
		GhostStep,	 // Gone, and there a few metres on.
		GraveChill,	 // Everyone near is slow and afraid.
		HotFoot,	 // The next shot burns the keeper's gloves.
		WarDrum,	 // A shockwave that floors all round.
		IceWall,	 // A barrier grown out of the pitch.
		ArcLash,	 // Lightning, opponent to opponent.
		DustDevil,	 // A whirlwind that wanders and scatters.
		RoyalFlight, // Over their heads with the ball.
		MudBath,	 // A great slow bog.
		ZeroG,		 // The nearest opponents float away.
		Count
	};

	// Things on the pitch besides players and the ball.
	enum class HazardKind : std::uint8_t
	{
		None,
		Grease,
		Keg,
		Can,
		Frost, // A travelling front of it.
		Swing, // The wrecking ball. Height in Position.y.
		IceWallBlock, // Heading along the wall, Radius half its length.
		Whirlwind,
		Mud,
		Shockwave, // Radius grows.
		Blast,	   // An explosion, seen for a moment.
		Bolt,	   // Position to Target.
	};

	enum class Phase : std::uint8_t
	{
		WalkOn,		  // Before the first kick-off.
		KickOff,	  // Players in place, waiting for the whistle.
		Play,
		SetPiece,	  // A restart is being made ready or waits to be taken.
		SuperMoment,  // Everything stands still but the super strike.
		Goal,		  // Celebrations, until ContinueFromGoal or the time is up.
		HalfTime,
		SuddenDeathBreak,
		FullTime,
		Stoppage,	  // The whistle has gone: the ball runs out, whoever was hurt says so, a card is shown. Then SetPiece.
	};

	enum class Restart : std::uint8_t
	{
		None,
		KickOff,
		ThrowIn,
		KickIn,
		Corner,
		GoalKick,
		FreeKick,
		Penalty,
		KeeperBall,
	};

	enum class CardColor : std::uint8_t
	{
		None,
		Yellow,
		Blue, // Sin bin.
		Red,
	};

	enum class MatchEventKind : std::uint8_t
	{
		Whistle,	  // Value 0 short, 1 long, 2 full time.
		KickOff,
		Pass,		  // Value 0..1 how hard. Player, Other the receiver meant.
		PerfectPass,
		Lob,
		Shot,		  // Value 0..1 the charge.
		SuperChargeBegin,
		SuperStrike,  // Value the quality 0..1.
		Touch,		  // A dribbling touch.
		Trap,
		Bounce,		  // Off the ground. Value the speed (m/s).
		WallHit,	  // Value the speed.
		PostHit,
		NetHit,		  // Value the speed.
		Save,		  // Value the difficulty 0..1. Player the keeper.
		Parry,
		Block,		  // An outfield player in the way.
		NearMiss,	  // Just wide or over.
		Goal,		  // Team the side it counts for, Player the scorer (or -1), Other the assist (or -1), Value the goals it is worth.
		OwnGoal,
		Skill,		  // Variant the SkillMove.
		SkillBeat,	  // A defender was left behind. Other the defender.
		Tackle,		  // Won.
		TackleMissed,
		SlideStart,
		BigHit,		  // Player hit Other. Value 0..1 how hard.
		WallSlam,	  // Someone was knocked into the boards.
		Fell,
		Foul,		  // Player on Other. Value the severity.
		Advantage,
		Card,		  // Variant the CardColor.
		SinBinOver,
		Offside,
		OutOfPlay,
		SetPiece,	  // Variant the Restart.
		PowerEarned,  // Variant the PowerUp.
		PowerUsed,
		Ability,	  // Variant the AbilityKind.
		HazardHit,	  // Variant the HazardKind, Other the victim.
		Explosion,
		HypeFull,	  // The team's super meter is full.
		KeeperRush,	  // The keeper goes up for a set piece.
		Clearance,
		Interception,
		HalfTime,
		SuddenDeath,
		FullTime,
		ClockWarning, // Value the seconds left.
		Deflection,	  // Off somebody's leg. Value the speed 0..1.
		Bump,		  // Two bodies. Value 0..1 how hard.
		Trip,		  // Over Other, on the ground.
		AbilityReady, // The captain's move can be used. Player the captain, Variant the AbilityKind.
		Count
	};

	struct MatchEvent
	{
		MatchEventKind Kind = MatchEventKind::Whistle;
		std::int8_t Team = -1;
		std::int8_t Player = -1; // Index into MatchSnapshot::Players.
		std::int8_t Other = -1;
		std::uint8_t Variant = 0;
		float Value = 0.0f;
		glm::vec3 Position{ 0.0f };
		float Clock = 0.0f; // Match seconds played.
		std::uint32_t Tick = 0;
	};

	// Status effects, as bits (PlayerView::Effects).
	enum EffectBits : std::uint16_t
	{
		EffectNitro = 1 << 0,
		EffectIron = 1 << 1,
		EffectSlow = 1 << 2,	// Grease, mud, fear.
		EffectChill = 1 << 3,
		EffectHotFoot = 1 << 4, // The next shot burns.
		EffectFlying = 1 << 5,	// Royal Flight.
		EffectGhost = 1 << 6,	// In between, hardly there.
		EffectMagnet = 1 << 7,
		EffectShock = 1 << 8,
		EffectOnFire = 1 << 9,	// In form: a hat-trick is close.
	};

	struct PlayerView
	{
		glm::vec3 Position{ 0.0f }; // The feet.
		glm::vec2 Velocity{ 0.0f };
		float Heading = 0.0f;
		Role Kind = Role::Minion;
		Action Doing = Action::Move;
		std::uint8_t Variant = 0;
		std::uint8_t Yellows = 0;
		float ActionTime = 0.0f;
		float ActionLength = 1.0f;
		float Contact = 0.5f; // Share of ActionLength.
		float Lean = 0.0f;	  // -1..1: a dive's or a dodge's side; else the lean into a turn.
		float Stamina = 1.0f;
		float Charge = 0.0f;  // A shot being held, 0..1.
		std::uint16_t Effects = 0;
		float TouchAge = 10.0f; // Seconds since this player last touched the ball at their feet; RightFoot says with which.
		float Balance = 1.0f;	// 1 on firm feet; less after a knock or a sharp turn, and the body shows it.
		glm::vec3 Blow{ 0.0f }; // The last knock: which way and how hard (m/s),
		float BlowAge = 10.0f;	// how long ago,
		std::uint8_t BlowPart = 1; // and where it landed (Part, BodyParts.h).
		bool RightFoot = true; // Which foot meets the ball.
		bool HasBall = false;
		bool Active = true;	   // On the pitch.
		bool Controlled = false; // By the person playing.
		std::int8_t MarkedReceiver = 0; // 1: a pass now would go here.
	};

	struct BallView
	{
		glm::vec3 Position{ 0.0f, 0.11f, 0.0f };
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 Spin{ 0.0f }; // Radians a second, world axes.
		float Heat = 0.0f;		// 0..1: charged by passes, it glows and hits harder.
		float Radius = 0.11f;
		std::int8_t Owner = -1;
		std::int8_t LastTouch = -1;
		bool Super = false;	 // A super strike in flight.
		bool Burning = false;
		std::uint8_t SuperTeam = 0; // Whose colours.
	};

	struct HazardView
	{
		HazardKind Kind = HazardKind::None;
		std::uint8_t Team = 0; // Whose.
		glm::vec3 Position{ 0.0f };
		glm::vec3 Target{ 0.0f };
		float Heading = 0.0f;
		float Radius = 1.0f;
		float Age = 0.0f;
		float Life = 1.0f;
	};

	// The timing bar of a super strike: first the power, then the aim. The needle runs 0..1.
	struct SuperMeter
	{
		bool On = false;
		std::uint8_t Stage = 0;
		std::int8_t Player = -1;
		float Needle = 0.0f;
		float SweetFrom = 0.8f;
		float SweetTo = 0.9f;
		float Power = 0.0f; // Once stopped.
		float Aim = 0.0f;
	};

	struct TeamView
	{
		std::uint8_t Score = 0;
		float Hype = 0.0f;	  // The super meter, 0..1.
		float Ability = 0.0f; // The captain's move, 1 ready.
		std::array<PowerUp, PowerSlots> Powers{};
	};

	struct MatchSnapshot
	{
		std::uint32_t Tick = 0;
		Phase Now = Phase::WalkOn;
		Restart Dead = Restart::None;
		std::int8_t DeadTeam = -1;
		std::uint8_t Half = 1; // 1, 2, 3 = sudden death.
		std::uint8_t PlayersPerTeam = 5;
		float PhaseTime = 0.0f;
		float Clock = 0.0f;		 // Match seconds played in all.
		float ClockLeft = 0.0f;	 // In this half (sudden death: played so far).
		float Added = 0.0f;
		std::int8_t Referee = -1; // Reserved.
		std::int8_t Advantage = -1; // The team playing on after a foul.
		std::array<TeamView, 2> Teams{};
		std::array<PlayerView, MaxPlayers> Players{}; // 0 .. MaxPerTeam - 1 the home side (0 its keeper, 1 its captain), then the away side.
		BallView Ball;
		SuperMeter Super;
		std::array<HazardView, MaxHazards> Hazards{};
		glm::vec3 Wind{ 0.0f };
		std::uint8_t HazardCount = 0;
		std::uint8_t Cuts = 0; // One more whenever people were put somewhere else: nothing moves from one picture to the next.
	};

	inline constexpr int TeamOf(int player) { return player / MaxPerTeam; }

	inline constexpr int SlotOf(int player) { return player % MaxPerTeam; }

	inline constexpr int PlayerIndex(int team, int slot) { return team * MaxPerTeam + slot; }

} // namespace SuperStrikers
