#pragma once

#include "Sim/Ball.h"
#include "Sim/BodyParts.h"
#include "Sim/Match.h"

#include <array>
#include <cstdint>
#include <vector>

// The inside of a match. Split by what it is about: Match.cpp (the clock, restarts, the referee),
// MatchPlay.cpp (legs and kicks), MatchBall.cpp (the ball at the feet, bodies in
// the way), MatchAi.cpp (heads), MatchKeeper.cpp, MatchShow.cpp
// (hype, power-ups, captains' moves, super strikes), MatchHuman.cpp (the person's stick and buttons).
namespace SuperStrikers
{

	// What a player has decided to do with this tick, whoever decided it.
	enum class Do : std::uint8_t
	{
		Nothing,
		Pass,
		Through,
		Lob,
		BeginShot, // Winds up; ShotCharge says how far.
		Shoot,
		Finesse,
		ChipShot,
		Skill,
		Tackle,
		Slide,
		Hit,
		UsePower,
		UseAbility,
		Clear,
	};

	struct Order
	{
		glm::vec2 Move{ 0.0f }; // World, 0..1 long.
		bool Sprint = false;
		bool Close = false;
		Do What = Do::Nothing;
		int Target = -1;		// The receiver, or the man to tackle.
		glm::vec2 Aim{ 0.0f };	// A place on the pitch; for shots y (across) and Height on the goal line.
		float Height = 0.0f;
		float Power = 0.0f;		// 0..1.
		SkillMove Move1 = SkillMove::None;
		bool Lofted = false;	// A through ball over the top.
		bool Acrobatic = false; // In the air: the hard way, whatever way that is.
		bool Exact = false;		// Aim is where it goes: the stick has said so.
		float Pace = 0.0f;		// How fast it should still be when it gets there; 0: as usual.
	};

	struct Kick
	{
		Do What = Do::Nothing;
		int Target = -1;
		glm::vec2 Aim{ 0.0f };
		float Height = 0.0f;
		float Power = 0.0f;
		bool FirstTime = false;
		bool Lofted = false;
		bool Acrobatic = false;
		bool Exact = false;
		float Pace = 0.0f;
	};

	struct Runner
	{
		int Index = 0;
		int Team = 0;
		int Slot = 0;
		Role Kind = Role::Minion;
		Attributes Stats;

		glm::vec2 At{ 0.0f };
		glm::vec2 Velocity{ 0.0f };
		float Height = 0.0f; // Of the feet.
		float Rise = 0.0f;
		float Heading = 0.0f;

		Action Doing = Action::Move;
		std::uint8_t Variant = 0;
		float Time = 0.0f;
		float Length = 1.0f;
		float Contact = 0.5f;
		bool Struck = false; // The contact of this action has been dealt with.
		float Lean = 0.0f;
		bool RightFoot = true;
		glm::vec2 Way{ 1.0f, 0.0f }; // Of a dive, a slide, a skill move, a fall.
		float Pace = 0.0f;			 // How fast that carries them.

		float Stamina = 1.0f;
		float Freshness = 1.0f; // What the whole match leaves of it.
		float Charge = 0.0f;
		float SuperHold = 0.0f;
		Kick Plan;
		float NoTouch = 0.0f;	// Seconds until this player may touch the ball again.
		float TouchPhase = 0.0f; // Counts the touches of a dribble.
		float TouchWait = 1.0f;	 // Since the last of them.
		glm::vec2 Wish{ 0.0f };	 // Where the legs are trying to go, metres a second.
		bool Sprinting = false;
		bool Tight = false;		 // Close control.
		float Balance = 1.0f;	 // 1 on firm feet; what a knock takes, and every touch and shot misses.
		float BumpWait = 0.0f;
		float Stride = 0.0f;	 // 0..1, from one right foot to the next.
		glm::vec3 Blow{ 0.0f };	 // The last knock, m/s,
		float BlowAge = 10.0f;	 // seconds ago,
		Part BlowPart = Part::Trunk; // there.
		float LastSkill = 100.0f;
		int SkillRun = 0;
		std::uint32_t FooledBy = 0;

		// Seconds left of each.
		float Nitro = 0.0f;
		float Iron = 0.0f;
		float Slow = 0.0f;
		float Chill = 0.0f;
		float HotFoot = 0.0f;
		float Flying = 0.0f;
		float Ghost = 0.0f;
		float Magnet = 0.0f;
		float Shock = 0.0f;
		float Safe = 0.0f; // After a knock nobody can be floored again at once.

		int Yellows = 0;
		bool SentOff = false;
		bool Withdrawn = false; // Sudden death thins the sides.
		float Bin = 0.0f;
		bool OnBench = false;

		// The head.
		float NextThought = 0.0f;
		Order Intent; // Held between thoughts.
		glm::vec2 Spot{ 0.0f };
		bool SpotSprint = false;
		int Marking = -1;
		float RunLeft = 0.0f;
		glm::vec2 RunTo{ 0.0f };
		float Hesitation = 0.0f; // Before the next lunge.
		float ShotAim = 0.0f;	 // Of a shot being wound up,
		float ShotHeight = 0.0f;
		float ShotPower = 0.0f;
		bool WantsSuper = false;

		// A keeper's.
		float HoldTime = 0.0f;
		float Reaction = 0.0f;
		bool Reacting = false;
		glm::vec3 SavePoint{ 0.0f };
		bool Upfield = false;
		bool Rushing = false;
		float Truce = 0.0f; // Training: seconds in which it goes back to its line and leaves the ball alone.

		bool Playing() const { return !SentOff && !Withdrawn && Bin <= 0.0f; }

		bool Free() const
		{
			return Doing == Action::Move || Doing == Action::Jockey || Doing == Action::KeeperReady || Doing == Action::ChargeShot || Doing == Action::Trap;
		}

		bool Down() const
		{
			return Doing == Action::KnockDown || Doing == Action::GetUp || Doing == Action::Stunned || Doing == Action::Frozen || Doing == Action::Floating;
		}
	};

	struct Hazard
	{
		HazardKind Kind = HazardKind::None;
		int Team = 0;
		int User = -1;
		glm::vec3 At{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 Target{ 0.0f };
		float Heading = 0.0f;
		float Radius = 1.0f;
		float Age = 0.0f;
		float Life = 1.0f;
		int Prey = -1;
		std::uint32_t Struck = 0; // Players it has had already, a bit each.
	};

	struct Side
	{
		Style Play;
		float Hype = 0.0f;
		float Ability = 0.5f;
		std::array<PowerUp, PowerSlots> Powers{};
		bool HypeTold = false;
		int Controlled = -1;
		float SwitchHold = 0.0f;
		PlayerInput Before;
		Do Buffered = Do::Nothing; // Pressed before the ball came.
		float BufferLeft = 0.0f;
		float BufferPower = 0.0f;
		float BufferHeld = 0.0f;
		float SkillHeld = 0.0f;
		float ChipLeft = 0.0f; // Let go of a moment before the shot, it still counts.
		float DrivenLeft = 0.0f;
		bool ShootSpent = false; // This press was a tackle: it does not wind up a shot as well.
		int Receiver = -1; // Whom the last pass was meant for.
		float ReceiverLeft = 0.0f;
		float NextPlan = 0.0f;
		bool CallPress = false; // The second one goes in as well.
		int Chaser = -1;
		int Cover = -1;
		float PowerWait = 0.0f; // Until the computer thinks of its power-ups again.
		int PassRun = 0;
		glm::vec2 KickStick{ 0.0f }; // Where the stick was when a kick was asked for,
		glm::vec2 HeldStick{ 0.0f }; // and when it left: until that is let go, the one it goes to runs to the ball.
		bool Holding = false;
	};

	inline constexpr float ChargeSeconds = 0.32f; // From nothing to a full shot.

	class MatchCore
	{

	  public:

		explicit MatchCore(const MatchSetup& setup);

		void Step(const std::array<PlayerInput, 2>& inputs);
		bool Skip(); // As Match::Skip.

		// MatchDrill.cpp
		void BeginDrill(const Drill& drill);

		void Publish();

		MatchSetup Setup;
		Pitch Field;
		MatchSnapshot Shown;
		std::vector<MatchEvent> Events;
		std::array<TeamStats, 2> Stats{};
		std::array<PlayerStats, MaxPlayers> Numbers{};
		std::vector<GoalRecord> Goals;
		std::array<Side, 2> Sides{};
		Phase Now = Phase::WalkOn;
		std::uint8_t Cuts = 0;
		int Rue = -1; // Who just missed, or kept it out: they show it while the ball is dead.
		int Proud = -1;
		float PhaseTime = 0.0f;
		bool GoalSeen = false;
		int Half = 1;
		float Clock = 0.0f;
		float HalfClock = 0.0f;
		std::array<int, 2> Score{};
		bool Finished = false;
		bool Drilling = false;
		int WinnerSide = -1;

		float HalfSeconds() const { return static_cast<float>(Setup.Rules.Minutes) * 60.0f / (Setup.Rules.Halves ? 2.0f : 1.0f); }

		float MinuteNow() const;

	  private:

		// --- Match.cpp
		void Fill();
		void PlaceForKickOff(int team);
		void Tell(MatchEventKind kind, int player = -1, int other = -1, float value = 0.0f, int variant = 0);
		void TellAt(MatchEventKind kind, const glm::vec3& at, int player = -1, int other = -1, float value = 0.0f, int variant = 0, int team = -2);
		void Enter(Phase phase);
		void RunClock(float dt);
		// The whistle, or the ball over the line: everybody finishes what they were at before Dead sets
		// up the restart. `on` was fouled, and badly if `hurt`.
		void StopPlay(Restart what, int team, const glm::vec2& spot, int on = -1, float hurt = 0.0f);
		void StepStoppage(const std::array<PlayerInput, 2>& inputs, float dt);
		void Bench(Runner& runner);
		void Dead(Restart what, int team, const glm::vec2& spot);
		void StepSetPiece(float dt);
		void WarmUp(float dt);
		void SkipAhead();
		void TakeSetPiece(Do what, int target, const glm::vec2& aim, float power);
		void TakeSetPiece(const Order& order);
		glm::vec2 SetPieceSpot(const Runner& runner) const;
		void WatchLines();
		void ScoreGoal(int team);
		void EndHalf();
		void Finish();
		void Foul(Runner& by, Runner& on, float severity, bool offTheBall);
		void ShowCard(Runner& runner, CardColor color);
		void StepReferee(float dt);
		void BeginSuddenDeath();
		void Rate();
		void ReadWorld();
		int ChooseTaker(int team, const glm::vec2& spot, bool keeperToo) const;

		// --- MatchPlay.cpp
		void StepRunner(Runner& runner, const Order& order, float dt);
		void Steer(Runner& runner, const Order& order, float dt);
		void Begin(Runner& runner, Action action, float length, float contact, int variant = 0);
		void FinishAction(Runner& runner);
		void Obey(Runner& runner, const Order& order);
		void PlanKick(Runner& runner, const Order& order, bool firstTime, float in = 0.0f); // `in`: seconds until the ball is there.
		// When and how a ball on its way can be met with a foot or the head, by running and jumping no further than a body can.
		bool FindContact(const Runner& runner, bool acrobatic, float& in) const;
		bool Meets(const Runner& runner) const; // What this kick is made with is at the ball.
		float Middle(const Runner& runner) const; // How high the ball's middle should be for it.
		void Strike(Runner& runner);
		void StrikePass(Runner& runner, const Kick& kick);
		void StrikeShot(Runner& runner, const Kick& kick);
		void StepSkill(Runner& runner, float dt);
		void BeginSkill(Runner& runner, SkillMove move);
		void TryTackle(Runner& runner);
		void StepSlide(Runner& runner);
		void TryHit(Runner& runner);
		bool Floor(Runner& victim, const glm::vec2& push, float force, int by, bool hazard = false);
		float Miss(const Runner& runner, const Kick& kick) const;
		void ReachForBall(Runner& runner, float dt);
		void Completed(const Runner& runner);
		void Own(Runner& runner, bool won);
		void Loose(Runner* by = nullptr);
		void Touched(const Runner& runner);
		void HeatBall(float amount);
		void KeepIn(Runner& runner);
		float Pressure(const Runner& runner) const;
		float TopSpeed(const Runner& runner, bool sprint) const;
		float Evasion(const Runner& runner) const;
		glm::vec3 FootPoint(const Runner& runner) const;

		// --- MatchBall.cpp
		void Separate();
		void StepBallInPlay(float dt);
		void Carry(Runner& owner, float dt);
		void Dribble(Runner& owner);
		void Contest(Runner& owner);
		void BodyBlocks(const glm::vec3& before);
		Body Shape(const Runner& runner) const;
		void Knocked(Runner& runner, const glm::vec3& blow, Part where);
		void Bump(Runner& runner, float hard, const glm::vec2& push, int by);
		bool AtFeet(const Runner& runner) const;
		bool TryReceive(Runner& runner);
		void KnockOn(Runner& runner, const glm::vec2& way); // Far ahead, to be run after.
		void PopUp(Runner& runner, const glm::vec2& on);	  // Up in the air, to be hit from there.

		// --- MatchAi.cpp
		void PlanTeam(int team, float dt);
		void AssignDefence(int team);
		void AssignAttack(int team);
		glm::vec2 FormationSpot(const Runner& runner) const;
		Order Think(Runner& runner, float dt);
		Order ThinkWithBall(Runner& runner);
		Order ThinkDefending(Runner& runner);
		void Decide(Runner& runner);
		float PassOdds(const Runner& from, const glm::vec2& to, int receiver, float speed, bool lofted) const;
		float Threat(int team, const glm::vec2& at) const;
		float ShotOdds(const Runner& runner, const glm::vec2& from, bool blockers) const;
		float SpaceAt(int team, const glm::vec2& at) const; // Metres to the nearest opponent.
		float ReachTime(const Runner& runner, const glm::vec2& at) const;
		float MeetTime(const Runner& runner, glm::vec2* where = nullptr) const;
		float Skillful(int team) const; // 0..1, the difficulty.
		float Delay(int team) const;	// How long before the AI has seen something.
		bool OffsideAt(int team, const glm::vec2& at) const;
		float OffsideLine(int team) const;
		void PickShot(Runner& runner, float& aim, float& height);

		// --- MatchKeeper.cpp
		Order ThinkKeeper(Runner& keeper, float dt);
		void ReadShot(Runner& keeper);
		void StepDive(Runner& keeper);
		bool MayHandle(const Runner& keeper, const glm::vec3& ball) const; // In the own box; outside of it a keeper is one more pair of feet.
		bool TrySave(Runner& keeper, const glm::vec3& hands, float reach);
		void Release(Runner& keeper);
		bool GoesUp(int team) const;

		// --- MatchShow.cpp
		void StepShow(float dt);
		void AddHype(int team, float amount);
		void EarnPower(int team, float odds);
		void UsePower(Runner& runner);
		void UseAbility(Runner& runner);
		void FirePower(Runner& runner);
		void FireAbility(Runner& runner);
		void StepHazards(float dt);
		Hazard* AddHazard(const Hazard& hazard);
		void StepSuper(float dt, const std::array<PlayerInput, 2>& inputs);
		bool SuperReady(const Runner& runner) const;
		void BeginSuper(Runner& runner);
		void LaunchSuper();
		void ThinkShow(int team, float dt);
		float Strength() const { return Setup.Tune.Of(Slider::PowerStrength); }

		// --- MatchHuman.cpp
		Order ReadPerson(int team, const PlayerInput& input, float dt);
		void ChooseControlled(int team, const PlayerInput& input, float dt);
		// Where a pass goes: along the stick, to whoever is there, or into the space if nobody is.
		void AimPass(const Runner& from, const glm::vec2& stick, Do what, Order& order) const;
		void AimThrough(const Runner& from, const glm::vec2& stick, bool lofted, Order& order) const;
		// The stick still counts while the leg swings.
		void Follow(Runner& runner, const glm::vec2& stick);

		float Tune(Slider slider, int team = 0) const { return Setup.Tune.Of(slider, team); }

		Runner& R(int index) { return Runners[static_cast<std::size_t>(index)]; }

		const Runner& R(int index) const { return Runners[static_cast<std::size_t>(index)]; }

		template <typename Func> void Each(int team, Func&& func)
		{
			for (int slot = 0; slot < Setup.Rules.TeamSize; ++slot)
			{
				if (Runner& runner = R(PlayerIndex(team, slot)); runner.Playing())
				{
					func(runner);
				}
			}
		}

		template <typename Func> void Each(int team, Func&& func) const
		{
			for (int slot = 0; slot < Setup.Rules.TeamSize; ++slot)
			{
				if (const Runner& runner = R(PlayerIndex(team, slot)); runner.Playing())
				{
					func(runner);
				}
			}
		}

		template <typename Func> void Everyone(Func&& func)
		{
			Each(0, func);
			Each(1, func);
		}

		std::array<Runner, MaxPlayers> Runners{};
		BallState Ball;
		BallWorld World;
		BallPath Path;
		float PathAge = 1.0f;
		float Heat = 0.0f;
		float KickAge = 0.0f; // Since the ball was last struck.
		float HeatRest = 0.0f;
		int Owner = -1;
		int LastTouch = -1;
		int LastTeam = 0;
		int PassFrom = -1; // Of a pass still on its way.
		int PassTo = -1;
		bool PassPerfect = false;
		int AssistFrom = -1; // Who gave the scorer the ball,
		int AssistTo = -1;	 // and who that was.
		float AssistAge = 0.0f;
		int LastShot = -1;	 // Whose the last one was, also once somebody has got a hand to it.
		int Shooter = -1;	 // Of a shot in flight,
		float ShotAge = 0.0f;
		float ShotChance = 0.0f;
		bool ShotCounted = false; // As on target.
		bool ShotNear = false;
		bool SuperShot = false;
		float SuperQuality = 0.0f;
		bool Burning = false;
		std::uint32_t OffsideMarks = 0; // Who stood offside when the ball was played.
		int OffsideTeam = -1;
		float StillTime = 0.0f;
		std::vector<Hazard> Hazards;
		SuperMeter Meter;
		float NeedleClock = 0.0f;
		float SuperWait = 0.0f;
		Restart DeadKind = Restart::None;
		int DeadTeam = 0;
		glm::vec2 DeadSpot{ 0.0f };
		int Taker = -1;
		float DeadWait = 0.0f;
		bool TakerReady = false;
		float BoxTime = 0.0f;
		int KickOffTeam = 0;
		int AdvantageTeam = -1;
		float AdvantageLeft = 0.0f;
		glm::vec2 AdvantageSpot{ 0.0f };
		int CardFor = -1;
		CardColor CardDue = CardColor::None;
		int StopOn = -1;		 // Fouled, and still to make a scene of it.
		int StopCard = -1;		 // Who is to see the card,
		CardColor StopColor = CardColor::None;
		bool StopShown = false;	 // and has.
		float StopLength = 0.0f;
		float Added = 0.0f;
		float Warned = 1.0e9f;
		float SuddenTime = 0.0f;
		float ThinTime = 0.0f;
		std::uint32_t Tick = 0;
		Rng Dice;

	};

} // namespace SuperStrikers
