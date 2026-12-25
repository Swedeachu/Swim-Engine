#include "Art/CastDrill.h"
#include "Art/CastPoser.h"
#include "Sim/Match.h"
#include "Sim/Teams.h"
#include "Tests/BakedModel.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using namespace SuperStrikers;
using namespace SuperStrikers::Art;

// The cast's poses: only the skeletons are needed here (models are looked at in StrikersCastLab).
namespace
{

	struct Someone
	{
		Manner Style;
		Skeleton Bones;
		int Team;
		Part Kind;
	};

	const std::vector<Someone>& Everybody()
	{
		static const std::vector<Someone> all = []
		{
			std::vector<Someone> made;

			for (int team = 0; team < TeamCount; ++team)
			{
				for (const Part part : { Part::Captain, Part::Minion, Part::Keeper })
				{
					const BodyAsset body = ReadBody(team, part);
					made.push_back({ body.Style, MakeSkeleton(body), team, part });
				}
			}

			return made;
		}();
		return all;
	}

	std::filesystem::path InAssets(const std::string& path) { return std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets" / path; }

	class Actor
	{

	  public:

		explicit Actor(const Someone& someone) { poser.Begin(someone.Bones, someone.Style, someone.Team, someone.Kind == Part::Captain, 5); }

		void Step(const Art::Drill& drill, float time, bool cut = false, float dt = 1.0f / 60.0f)
		{
			Poser::Frame frame;
			DrillAt(drill, time, frame.Player, frame.Ball);
			// Drills all start at the middle: these go on from where the last one was left.
			if (!cut && time < lastTime)
			{
				from = Flat(player.Position) - Flat(frame.Player.Position);
			}

			from = cut ? glm::vec2(0.0f) : from;
			lastTime = time;
			frame.Player.Position += Ground(from);
			frame.Ball.Position += Ground(from);
			frame.Owns = frame.Player.HasBall;
			frame.Dt = dt;
			frame.Cut = cut;
			poser.Update(frame);
			player = frame.Player;
			ball = frame.Ball;
		}

		Poser poser;
		PlayerView player;
		BallView ball;

	  private:

		glm::vec2 from{ 0.0f };
		float lastTime = 0.0f;

	};

	Art::Drill Doing(Action action, int variant = 0)
	{
		Art::Drill drill;
		drill.Doing = action;
		drill.Variant = variant;
		drill.Keeper = action >= Action::KeeperReady && action <= Action::KeeperBeaten;
		return drill;
	}

	bool Finite(const Poser& poser, const Skeleton& bones)
	{
		std::vector<std::array<float, 12>> palette;
		ComputePalette(bones, poser.Bones(), palette);

		for (const std::array<float, 12>& joint : palette)
		{
			for (const float value : joint)
			{
				if (!std::isfinite(value) || std::abs(value) > 40.0f)
				{
					return false;
				}
			}
		}

		return true;
	}

} // namespace

SWIM_TEST("StrikersCast", "Everybody can do everything")
{
	for (const Someone& someone : Everybody())
	{
		bool fine = true;

		for (int action = 0; action < static_cast<int>(Action::Count); ++action)
		{
			for (int variant = 0; variant < VariantsOf(static_cast<Action>(action)); ++variant)
			{
				Actor actor(someone);
				Art::Drill drill = Doing(static_cast<Action>(action), variant);

				for (const bool right : { true, false })
				{
					drill.RightFoot = right;
					drill.Side = right ? 1.0f : -1.0f;

					for (int frame = 0; frame < 48; ++frame)
					{
						actor.Step(drill, static_cast<float>(frame) / 30.0f, false, 1.0f / 30.0f);
						fine = fine && Finite(actor.poser, someone.Bones);
					}
				}
			}
		}

		SWIM_CHECK(fine);
	}
}

SWIM_TEST("StrikersCast", "The foot is at the ball when the match says so")
{
	for (const Someone& someone : Everybody())
	{
		for (const auto& [action, variant] : { std::pair{ Action::ShortPass, 0 }, std::pair{ Action::LongPass, 0 }, std::pair{ Action::Shot, 0 }, std::pair{ Action::Finesse, 0 }, std::pair{ Action::Chip, 0 }, std::pair{ Action::Volley, 0 }, std::pair{ Action::Volley, VolleyScissors }, std::pair{ Action::Volley, VolleyScorpion }, std::pair{ Action::Header, 0 }, std::pair{ Action::Header, HeaderDiving }, std::pair{ Action::BicycleKick, 0 }, std::pair{ Action::SuperStrike, 0 } })
		{
			for (const bool right : { true, false })
			{
				for (const float speed : { 0.0f, 3.0f })
				{
					Actor actor(someone);
					Art::Drill before;
					before.Speed = speed;
					Art::Drill drill = Doing(action, variant);
					drill.RightFoot = right;
					drill.Speed = speed;

					for (int frame = -30; frame < 0; ++frame)
					{
						actor.Step(before, static_cast<float>(frame) / 60.0f, frame == -30);
					}

					// To the tick of the contact exactly.
					const Lasts lasts = LengthOf(action, variant);
					const float contact = lasts.Length * lasts.Contact;
					const int frames = static_cast<int>(contact * 60.0f);

					for (int frame = 0; frame <= frames; ++frame)
					{
						actor.Step(drill, contact - static_cast<float>(frames - frame) / 60.0f);
					}

					const Boot with = action == Action::ShortPass || action == Action::Finesse ? Boot::Inside : action == Action::Volley && variant == VolleyScorpion ? Boot::Heel : Boot::Laces;
					const glm::vec3 touch = action == Action::Header ? actor.poser.Brow() : actor.poser.Striker(right, with);
					const float gap = glm::distance(touch, actor.ball.Position) - actor.ball.Radius;
					SWIM_CHECK(std::abs(gap) < 0.07f);

					if (std::abs(gap) >= 0.07f)
					{
						std::cerr << "action " << static_cast<int>(action) << " variant " << variant << " team " << someone.Team << " kind " << static_cast<int>(someone.Kind) << " speed " << speed << " gap " << gap << '\n';
					}
				}
			}
		}
	}
}

SWIM_TEST("StrikersCast", "Feet stay where they are put")
{
	struct Way
	{
		float Speed;
		float Strafe;
		float Turning;
		bool Ball;
	};

	for (const Someone& someone : Everybody())
	{
		for (const Way& way : { Way{ 1.4f, 0.0f, 0.0f, false }, Way{ 4.0f, 0.0f, 0.0f, false }, Way{ 7.5f, 0.0f, 0.0f, false }, Way{ 6.0f, 0.0f, 0.0f, true }, Way{ 5.0f, 0.0f, 1.2f, false }, Way{ 3.0f, 1.5708f, 0.0f, false }, Way{ 3.0f, 3.1416f, 0.0f, false } })
		{
			Actor actor(someone);
			Art::Drill drill;
			drill.Speed = way.Speed;
			drill.Strafe = way.Strafe;
			drill.Turning = way.Turning;
			drill.WithBall = way.Ball;
			float slid = 0.0f;
			int down = 0;
			std::array<glm::vec3, 2> last{};
			std::array<bool, 2> was{ false, false };

			for (int frame = 0; frame < 240; ++frame)
			{
				actor.Step(drill, static_cast<float>(frame) / 60.0f, frame == 0);

				for (int side = 0; side < 2; ++side)
				{
					const std::size_t s = static_cast<std::size_t>(side);
					const glm::vec3 sole = actor.poser.Sole(side == 1);

					if (frame > 60 && was[s] && actor.poser.Planted(side == 1))
					{
						slid += Dist(Flat(sole), Flat(last[s]));
						++down;
					}

					was[s] = actor.poser.Planted(side == 1);
					last[s] = sole;
				}
			}

			// Metres a second, of feet that carry somebody at up to 7.5.
			if (down <= 20 || slid / static_cast<float>(std::max(down, 1)) * 60.0f >= 0.32f)
			{
				std::cerr << "team " << someone.Team << " kind " << static_cast<int>(someone.Kind) << " speed " << way.Speed << " ball " << way.Ball << ": " << down << " down, " << slid / static_cast<float>(std::max(down, 1)) * 60.0f << " m/s\n";
			}

			SWIM_CHECK(down > 20);
			SWIM_CHECK(slid / static_cast<float>(std::max(down, 1)) * 60.0f < 0.32f);
		}
	}
}

SWIM_TEST("StrikersCast", "Limbs move like limbs")
{
	// Somebody sent about a pitch as a match does it: velocity and heading each at the rate they have there.
	struct Leg
	{
		float Seconds;
		float Speed;
		float Way;	   // Degrees they go,
		float Heading; // and look.
		bool Low = false; // Jockeying.
		bool Ball = false;
	};

	struct Worst
	{
		const char* Name;
		float Most;
		float Value = -1.0e9f;
		std::string Where{};

		void Take(float value, const std::string& where)
		{
			if (value > Value)
			{
				Value = value;
				Where = where;
			}
		}
	};

	const std::vector<std::vector<Leg>> errands{
		{ { 0.4f, 0, 0, 0 }, { 1.2f, 7.5f, 0, 0 }, { 0.8f, 0, 0, 0 } }, // Off, and stop.
		{ { 0.6f, 1.4f, 0, 0 }, { 0.6f, 4, 0, 0 }, { 0.6f, 8.5f, 0, 0 }, { 0.6f, 2, 0, 0 } }, // Through the gears.
		{ { 0.7f, 6, 0, 0 }, { 0.8f, 6, 90, 90 }, { 0.8f, 6, -45, -45 }, { 0.8f, 6, 135, 135 } }, // Sharp turns, and right round.
		{ { 0.7f, 3, 90, 0 }, { 0.7f, 3, -90, 0 }, { 0.7f, 3, 180, 0 }, { 0.7f, 5, 0, 0 } }, // Sideways and back.
		{ { 0.8f, 2.5f, 90, 0, true }, { 0.8f, 2.5f, -90, 0, true }, { 0.6f, 2.5f, 180, 0, true }, { 0.6f, 0, 0, 0, true } },
		{ { 0.9f, 6, 0, 0, false, true }, { 0.8f, 5, 80, 80, false, true }, { 0.8f, 2, 80, 80, false, true }, { 0.5f, 0, 80, 80, false, true } },
	};
	Worst knee{ "knee the wrong way", 0.1f };
	Worst elbow{ "elbow the wrong way", 0.1f };
	Worst folded{ "folded", 0.9f };
	Worst crossed{ "legs crossed", 0.04f };
	Worst splits{ "splits", 1.5f };
	Worst spin{ "radians a second", 65.0f };
	std::vector<Worst> spins(CoreJoints, spin);
	Worst hips{ "hips, legs a second", 5.0f };
	Worst inside{ "hands in the body", 0.3f };

	for (const Someone& someone : Everybody())
	{
		const Build& b = someone.Bones.Body;

		for (std::size_t errand = 0; errand < errands.size(); ++errand)
		{
			Poser poser;
			poser.Begin(someone.Bones, someone.Style, someone.Team, someone.Kind == Part::Captain, 5);
			glm::vec2 at(0.0f);
			glm::vec2 went(0.0f);
			float heading = 0.0f;
			float touch = 0.0f;
			int touches = 0;
			bool first = true;
			std::array<glm::mat3, CoreJoints> before{};
			glm::vec3 hipsBefore(0.0f);
			constexpr float Dt = 1.0f / 60.0f;

			for (std::size_t part = 0; part < errands[errand].size(); ++part)
			{
				const Leg& now = errands[errand][part];

				for (float into = 0.0f; into < now.Seconds; into += Dt)
				{
					const glm::vec2 lack = HeadingVector(glm::radians(now.Way)) * now.Speed - went;
					went += lack * std::min(1.0f, 24.0f * Dt / std::max(Length(lack), 1.0e-4f));
					heading += std::clamp(WrapAngle(glm::radians(now.Heading) - heading), -11.0f * Dt, 11.0f * Dt);
					at += went * Dt;
					Poser::Frame frame;
					frame.Player.Position = Ground(at);
					frame.Player.Velocity = went;
					frame.Player.Heading = heading;
					frame.Player.Stamina = 1.0f;
					frame.Player.Balance = 1.0f;
					frame.Player.Doing = now.Low ? Action::Jockey : Action::Move;
					frame.Player.HasBall = now.Ball;
					frame.Player.TouchAge = 10.0f;
					frame.Ball.Position = Ground(at + glm::vec2(6.0f, 2.0f), 0.21f);

					if (now.Ball)
					{
						touch += Dt;

						if (touch >= 0.36f)
						{
							touch -= 0.36f;
							++touches;
						}

						frame.Player.RightFoot = touches % 2 == 0;
						frame.Player.TouchAge = Length(went) > 0.3f ? touch : 10.0f;
						frame.Ball.Position = Ground(at + HeadingVector(heading) * (0.4f + (0.1f + 0.035f * Length(went)) * std::sin(touch / 0.36f * Pi)), 0.21f);
						frame.Ball.Velocity = Ground(went);
					}

					frame.Owns = now.Ball;
					frame.Dt = Dt;
					frame.Cut = first;
					poser.Update(frame);
					const Joints& bones = poser.Bones();
					const std::string where = "team " + std::to_string(someone.Team) + " kind " + std::to_string(static_cast<int>(someone.Kind)) + " errand " + std::to_string(errand) + " part " + std::to_string(part) + " at " + std::to_string(into);
					const glm::mat4 toHips = glm::inverse(bones[Pelvis]);
					const auto place = [&](std::size_t joint) { return glm::vec3(bones[joint][3]); };
					std::array<glm::vec3, 2> ankles{};

					for (std::size_t side = 0; side < 2; ++side)
					{
						const std::size_t thigh = side == 0 ? ThighL : ThighR;
						const std::size_t arm = side == 0 ? ArmL : ArmR;
						// In the thigh's own frame the shin folds back (+Z), in the arm's the forearm to the front.
						const glm::vec3 shin = glm::normalize(glm::transpose(glm::mat3(bones[thigh])) * (place(thigh + 2) - place(thigh + 1)));
						const glm::vec3 fore = glm::normalize(glm::transpose(glm::mat3(bones[arm])) * (place(arm + 2) - place(arm + 1)));
						knee.Take(-shin.z, where);
						elbow.Take(fore.z, where);
						folded.Take(std::max(shin.y, fore.y), where);
						ankles[side] = glm::vec3(toHips * glm::vec4(place(thigh + 2), 1.0f));
						const glm::vec3 hand = glm::vec3(glm::inverse(bones[Spine]) * glm::vec4(place(arm + 2), 1.0f));

						if (hand.y > -b.Waist && hand.y < b.Belly + b.Bust)
						{
							inside.Take(1.0f - Length({ hand.x, hand.z }) / b.BodyRadius, where);
						}
					}

					// One shin through the other: past it, and level with it.
					if (std::abs(ankles[0].z - ankles[1].z) < 0.5f * (b.Instep + b.Heel) && std::abs(ankles[0].y - ankles[1].y) < 0.5f * b.Shin)
					{
						crossed.Take((ankles[0].x - ankles[1].x) / b.Leg(), where);
					}

					splits.Take(glm::length(ankles[0] - ankles[1]) / b.Leg(), where);

					for (std::size_t j = 0; j < CoreJoints; ++j)
					{
						const glm::mat3 turn = glm::mat3(poser.World()) * glm::mat3(bones[j]);

						if (!first && (j <= Head || j >= ShoulderL))
						{
							const glm::mat3 change = turn * glm::transpose(before[j]);
							spins[j].Take(std::acos(std::clamp((change[0][0] + change[1][1] + change[2][2] - 1.0f) * 0.5f, -1.0f, 1.0f)) / Dt, where + " joint " + std::to_string(j));
						}

						before[j] = turn;
					}

					const glm::vec3 pelvis = poser.At(Pelvis) - Ground(at);

					if (!first)
					{
						hips.Take(glm::length(pelvis - hipsBefore) / Dt / b.Leg(), where);
					}

					hipsBefore = pelvis;
					first = false;
				}
			}
		}
	}

	for (const Worst& joint : spins)
	{
		spin.Take(joint.Value, joint.Where);
	}

	for (const Worst* worst : { &knee, &elbow, &folded, &crossed, &splits, &spin, &hips, &inside })
	{
		SWIM_CHECK(worst->Value < worst->Most);

		if (worst->Value >= worst->Most)
		{
			std::cerr << "limbs: " << worst->Name << ' ' << worst->Value << " of " << worst->Most << ", " << worst->Where << '\n';
		}
	}
}

SWIM_TEST("StrikersCast", "Nothing jumps from one action to the next")
{
	std::vector<Art::Drill> all;

	for (int action = 0; action < static_cast<int>(Action::Count); ++action)
	{
		for (int variant = 0; variant < VariantsOf(static_cast<Action>(action)); ++variant)
		{
			all.push_back(Doing(static_cast<Action>(action), variant));
		}
	}

	const std::array<Joint, 7> watched{ Pelvis, Chest, Head, HandL, HandR, FootL, FootR };
	Rng dice(11);

	for (const int who : { 0, 1, 9, 18, 30, 5 })
	{
		const Someone& someone = Everybody()[static_cast<std::size_t>(who)];
		Actor actor(someone);
		float body = 0.0f;
		float limbs = 0.0f;
		std::string bodyAt;
		std::array<glm::vec3, 7> last{};
		bool first = true;
		bool lying = false;

		for (int turn = 0; turn < 260; ++turn)
		{
			Art::Drill drill = all[static_cast<std::size_t>(dice.Below(static_cast<int>(all.size())))];
			drill.RightFoot = dice.Chance(0.5f);
			drill.Side = dice.Chance(0.5f) ? 1.0f : -1.0f;
			int frames = 6 + dice.Below(40);

			if (lying)
			{
				// Nobody shoots from there: the match has them get up first.
				drill = Doing(Action::GetUp);
				frames = 26;
			}

			lying = drill.Doing == Action::KnockDown || drill.Doing == Action::BicycleKick || ((drill.Doing == Action::Volley || drill.Doing == Action::Header) && drill.Variant != 0) || drill.Doing == Action::Agony || drill.Doing == Action::KeeperDive || drill.Doing == Action::KeeperSmother;

			if (lying)
			{
				// Nor does anybody get up before they have come down.
				frames = static_cast<int>(LengthOf(drill.Doing, drill.Variant).Length * 60.0f);
			}

			for (int frame = 0; frame < frames; ++frame)
			{
				actor.Step(drill, static_cast<float>(frame) / 60.0f, first);
				const glm::quat back = AboutY(glm::degrees(actor.player.Heading));

				for (std::size_t j = 0; j < watched.size(); ++j)
				{
					// Against where the match puts them.
					const glm::vec3 at = back * (actor.poser.At(watched[j]) - actor.player.Position);

					if (!first)
					{
						const float moved = glm::distance(at, last[j]);
						bodyAt = j < 3 && moved > body ? "action " + std::to_string(static_cast<int>(drill.Doing)) + " variant " + std::to_string(drill.Variant) + " frame " + std::to_string(frame) + " joint " + std::to_string(j) : bodyAt;
						(j < 3 ? body : limbs) = std::max(j < 3 ? body : limbs, moved);
					}

					last[j] = at;
				}

				first = false;
			}
		}

		// In a sixtieth of a second, of somebody's own height: power-ups are thrown in 0.16 s, and
		// these drills break into each other anywhere. A pose that is not blended moves 1.0 or more.
		const float tall = someone.Bones.Height;
		// The smallest go up a metre in a fifth of a second to a ball at a grown man's height.
		SWIM_CHECK(body < std::max(0.26f * tall, 0.37f));
		SWIM_CHECK(limbs < 0.60f * tall);

		if (body >= std::max(0.26f * tall, 0.37f) || limbs >= 0.60f * tall)
		{
			std::cerr << "jump: who " << who << " body " << body << " at " << bodyAt << " limbs " << limbs << " tall " << tall << '\n';
		}
	}
}

SWIM_TEST("StrikersCast", "Bodies fall like bodies")
{
	// Hit from any side, anywhere: nothing through the ground, no joint past its end, and down in the end.
	const std::array<glm::vec3, 5> blows{ glm::vec3(6, 1, 0), glm::vec3(-6, 1, 0), glm::vec3(0, 1, 6), glm::vec3(2, 3, -5), glm::vec3(-3, 0, 3) };

	for (const Someone& someone : Everybody())
	{
		const Build& b = someone.Bones.Body;

		for (int part = 0; part < 9; ++part)
		{
			const glm::vec3 blow = blows[static_cast<std::size_t>(part) % blows.size()];
			Actor actor(someone);

			for (int frame = 0; frame < 20; ++frame)
			{
				actor.Step(Doing(Action::Move), static_cast<float>(frame) / 60.0f, frame == 0);
			}

			Art::Drill fall = Doing(Action::KnockDown, blow.x > 0.0f ? 1 : 0);
			fall.Blow = blow;
			fall.BlowPart = part;
			float low = 0.0f;
			int lowest = 0;
			float worst = 0.0f;

			for (int frame = 0; frame < 84; ++frame)
			{
				actor.Step(fall, static_cast<float>(frame) / 60.0f);
				SWIM_REQUIRE(Finite(actor.poser, someone.Bones));

				for (const Joint joint : { Pelvis, Chest, Head, ShinL, ShinR, FootL, FootR, HandL, HandR, ForearmL, ForearmR })
				{
					lowest = actor.poser.At(joint).y < low ? joint : lowest;
					low = std::min(low, actor.poser.At(joint).y);
				}

				Pose pose;
				Joints joints = actor.poser.Bones();

				for (std::size_t j = 0; j < CoreJoints; ++j)
				{
					const int parent = Parents()[j];
					const glm::mat3 turn = parent < 0 ? glm::mat3(joints[j]) : glm::transpose(glm::mat3(joints[static_cast<std::size_t>(parent)])) * glm::mat3(joints[j]);
					pose.Turn[j] = glm::normalize(glm::quat_cast(turn));
				}

				pose.Hips = glm::vec3(joints[Pelvis][3]);
				worst = std::max(worst, KeepLegs(someone.Bones, pose, joints));
			}

			SWIM_CHECK(low > -0.12f);
			SWIM_CHECK(worst < 1.0f);
			SWIM_CHECK(actor.poser.At(Pelvis).y < 0.6f * b.HipHeight());

			if (low <= -0.12f || worst >= 1.0f || actor.poser.At(Pelvis).y >= 0.6f * b.HipHeight())
			{
				std::cerr << "fall: team " << someone.Team << " kind " << static_cast<int>(someone.Kind) << " part " << part << " low " << low << ' ' << lowest << " degrees " << worst << " hips " << actor.poser.At(Pelvis).y << '\n';
			}
		}
	}
}

SWIM_TEST("StrikersCast", "A paused match holds everybody still")
{
	Actor actor(Everybody()[3]);
	Art::Drill drill;
	drill.Speed = 6.0f;

	for (int frame = 0; frame < 30; ++frame)
	{
		actor.Step(drill, static_cast<float>(frame) / 60.0f, frame == 0);
	}

	const std::uint64_t revision = actor.poser.Revision();
	const glm::vec3 hand = actor.poser.At(HandR);
	actor.Step(drill, 29.0f / 60.0f, false, 0.0f);
	SWIM_CHECK(actor.poser.Revision() == revision);
	SWIM_CHECK(glm::distance(actor.poser.At(HandR), hand) < 1.0e-5f);
}

SWIM_TEST("StrikersCast", "The same row of snapshots makes the same poses")
{
	// Replays depend on it.
	for (const Action action : { Action::Move, Action::Shot, Action::KnockDown, Action::KeeperDive })
	{
		Actor a(Everybody()[6]);
		Actor b(Everybody()[6]);
		const Art::Drill drill = Doing(action);

		for (int frame = 0; frame < 60; ++frame)
		{
			a.Step(drill, static_cast<float>(frame) / 60.0f, frame == 0);
			b.Step(drill, static_cast<float>(frame) / 60.0f, frame == 0);
		}

		SWIM_CHECK(a.poser.At(HandL) == b.poser.At(HandL));
		SWIM_CHECK(a.poser.At(FootR) == b.poser.At(FootR));
	}
}

SWIM_TEST("StrikersCast", "Everybody's files fit together")
{
	for (int team = 0; team < TeamCount; ++team)
	{
		for (const Part part : { Part::Captain, Part::Minion, Part::Keeper })
		{
			std::set<std::string> names;

			for (const Tests::BakedNode& node : Tests::ReadBakedModel(GetCastModel(team, part) + ".glb"))
			{
				names.insert(node.Name);
				SWIM_CHECK(!node.Positions.empty());
			}

			SWIM_CHECK(names.contains("Body"));

			// The number that every one of the minions has on.
			for (int slot = 2; part == Part::Minion && slot < MaxPerTeam; ++slot)
			{
				SWIM_CHECK(names.contains("Back"));
			}

			for (const Coat coat : { Coat::Home, Coat::Away, Coat::Evil })
			{
				SWIM_CHECK(std::filesystem::exists(InAssets(GetCastMaterial(team, part, coat))));
				SWIM_CHECK(part != Part::Minion || std::filesystem::exists(InAssets(GetCastMaterial(team, part, coat, ShirtNumber(2)))));
			}
		}

		SWIM_CHECK(std::filesystem::exists(InAssets(GetBallMaterial(team))));
	}
}

SWIM_TEST("StrikersCast", "Evil twins wear their own kit on the same body")
{
	for (int team = 0; team < TeamCount; ++team)
	{
		SWIM_CHECK(!KitsClash(team, EvilOf(team)));
		SWIM_CHECK(glm::length(GetTeam(team).Primary - GetTeam(EvilOf(team)).Primary) > 0.4f);
		SWIM_CHECK_EQUAL(GetCastModel(team, Part::Captain), GetCastModel(EvilOf(team), Part::Captain));
		SWIM_CHECK(CoatOf(EvilOf(team), false) == Coat::Evil && CoatOf(EvilOf(team), true) == Coat::Evil);
	}
}

SWIM_TEST("StrikersCast", "Clashing shirts are seen as such")
{
	for (int team = 0; team < TeamCount; ++team)
	{
		SWIM_CHECK(KitsClash(team, team));
	}
}

SWIM_TEST("StrikersCast", "Every move is a file that says what the game knows")
{
	EachMove(Moves(),
		[&](const auto& name, const Clip& clip)
		{
			const std::string path = InAssets("Animations/" + std::string(name) + ".swimanim").string();

			if (!clip.File || !std::filesystem::exists(path))
			{
				std::cerr << "there is no " << path << '\n';
				SWIM_CHECK(false);
				return;
			}

			std::vector<std::string> unknown;
			const Swim::Animation::ChannelBinding bound(*clip.File, ChannelNames(), &unknown);
			SWIM_CHECK(unknown.empty());

			for (const auto& [setting, value] : clip.File->Settings)
			{
				SWIM_CHECK(setting == "Quick" || setting == "Gaze" || setting == "With" || setting == "Window" || setting == "Lies");
			}

			SWIM_CHECK(clip.File->GetEnd() <= (clip.Loop > 0.0f ? 1.0f : 2.0f));
		});
}
