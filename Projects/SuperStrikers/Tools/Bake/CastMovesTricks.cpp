#include "Tools/Bake/CastMoves.h"

// Skill moves, the captains' own moves and what is done with a power-up. A leg with Stand 1 is left
// to the running (CastPoser), so only what the trick itself does is here. To the right, or with the
// right foot; the ball's own way through each is MatchCore::Carry's.
namespace SuperStrikers::Bake
{

	namespace
	{

		Figure Low()
		{
			Figure f = Ready();
			f.Shift.y = -0.13f;
			f.Spine.x = 14.0f;
			f.Head.x = 8.0f;
			Arm(f.LeftArm, 10, 44, 40);
			Arm(f.RightArm, -10, 44, 40);
			return f;
		}

	} // namespace

	void AddTricks(DrawnBook& book)
	{
		const auto skill = [&book](SkillMove move) -> Drawn& { return book.Skills[static_cast<std::size_t>(move)]; };
		const auto own = [&book](AbilityKind kind) -> Drawn& { return book.Abilities[static_cast<std::size_t>(kind)]; };
		const auto power = [&book](PowerUp kind) -> Drawn& { return book.Powers[static_cast<std::size_t>(kind)]; };

		// --- Skills -----------------------------------------------------------------------------------
		{
			// The left foot circles the ball, the body sells it, out to the right.
			Take t(Low());
			t.Key(0.0f);
			t.F.Turn = { 0, 4, -13 };
			t.F.Hips = { -18, 0, -6 };
			t.F.Spine = { 16, 12, -8 };
			Leg(t.F.LeftLeg, 56, -16, 34, 10);
			Arm(t.F.LeftArm, -20, 62, 40);
			Arm(t.F.RightArm, 34, 58, 36);
			t.Key(0.45f);
			Leg(t.F.LeftLeg, 58, 30, 26, 6);
			t.F.Hips = { 16, 0, -8 };
			t.F.Turn.z = -17.0f;
			t.Key(0.85f);
			Leg(t.F.LeftLeg, 18, 34, 34, 0, 0.8f);
			t.F.Turn = { -6, 6, 4 };
			t.Key(1.2f);
			t.F = Low();
			t.F.Turn = { -10, 8, 15 };
			t.F.Hips.x = -10.0f;
			t.Key(1.6f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::StepOver) = t.Done(Meets::Nothing, 0.5f, 0.1f);
		}

		{
			// Nothing but the shoulders: all the weight one way, then gone the other.
			Take t(Low());
			t.Key(0.0f);
			t.F.Shift = { -0.14f, -0.22f, 0.0f };
			t.F.Turn = { 10, 8, -22 };
			t.F.Spine = { 18, 14, -16 };
			t.F.Head = { 0, 18, -4 };
			Arm(t.F.LeftArm, -20, 70, 30);
			Arm(t.F.RightArm, 40, 66, 24);
			t.Key(0.7f);
			t.F.Shift = { 0.12f, -0.16f, 0.02f };
			t.F.Turn = { -16, 10, 22 };
			t.F.Spine = { 16, -14, 10 };
			t.F.Head = { 0, -16, 0 };
			Arm(t.F.LeftArm, 40, 60, 24);
			Arm(t.F.RightArm, -26, 60, 40);
			t.Key(1.35f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::BodyFeint) = t.Done(Meets::Nothing, 0.3f, 0.1f);
		}

		{
			// Sole on it, pulled back, and round after it.
			Take t(Low());
			Leg(t.F.RightLeg, 44, 4, 30, -26);
			t.Key(0.0f);
			Leg(t.F.RightLeg, 46, 4, 38, -34);
			t.F.Turn = { 0, -8, -3 };
			t.F.Spine = { 10, 0, 0 };
			t.F.Head = { 22, 0, 0 };
			t.Key(0.35f);
			Leg(t.F.RightLeg, -16, 6, 46, -20);
			t.F.Turn = { -24, -4, -6 };
			t.Key(1.0f);
			Leg(t.F.RightLeg, -10, 8, 36, 0, 0.6f);
			t.F.Turn = { -112, 6, 12 };
			t.F.Hips.x = -14.0f;
			t.Key(1.5f);
			t.F = Low();
			t.F.Turn.x = -180.0f;
			t.Key(2.0f);
			skill(SkillMove::DragBack) = t.Done(Meets::Foot, 0.4f, 0.08f);
			skill(SkillMove::DragBack).Window = 0.95f;
		}

		{
			// One sole, a full turn over it with the back to the man, the other sole.
			Take t(Low());
			Leg(t.F.RightLeg, 40, 4, 34, -28);
			t.Key(0.0f);
			t.F.Turn = { -80, 4, 6 };
			t.F.Shift.y = -0.14f;
			Arm(t.F.LeftArm, 36, 76, 18);
			Arm(t.F.RightArm, -20, 72, 24);
			Leg(t.F.RightLeg, 26, 14, 40, -20);
			t.F.Head = { 14, -30, 0 };
			t.Key(0.5f);
			t.F.Turn = { -186, 4, 10 };
			t.F.Head = { 14, -44, 0 };
			Leg(t.F.RightLeg, 6, 10, 30, 0, 0.8f);
			Leg(t.F.LeftLeg, -30, 14, 44, -20);
			t.Key(1.0f);
			t.F.Turn = { -300, 6, 6 };
			t.F.Head = { 12, -20, 0 };
			Leg(t.F.LeftLeg, 14, 10, 40, 0);
			t.Key(1.5f);
			t.F = Low();
			t.F.Turn.x = -360.0f;
			t.Key(2.0f);
			skill(SkillMove::Roulette) = t.Done(Meets::Nothing, 0.2f, 0.08f);
		}

		{
			// Outside of the boot, then snapped back across with the inside, all in one lean.
			Take t(Low());
			Leg(t.F.RightLeg, 34, 4, 36, 0);
			t.Key(0.0f);
			t.F.Turn = { 8, 6, -18 };
			t.F.Hips = { 14, 0, -8 };
			Leg(t.F.RightLeg, 46, -22, 24, 16, 0, -24);
			Arm(t.F.LeftArm, 10, 76, 30);
			Arm(t.F.RightArm, 20, 66, 30);
			t.Key(0.78f);
			t.F.Turn = { -14, 8, 20 };
			t.F.Hips = { -20, 0, 8 };
			Leg(t.F.RightLeg, 48, 34, 20, 0, 0, 40);
			Arm(t.F.RightArm, -34, 60, 30);
			t.Key(1.25f);
			t.F = Low();
			t.F.Turn = { -8, 8, 10 };
			t.Key(1.65f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::ElasticoOut) = t.Done(Meets::Foot, 0.5f, 0.08f);
			skill(SkillMove::ElasticoOut).Window = 0.95f;
		}

		{
			// Trapped between the ankles, off the heel, over the shoulder.
			Take t(Low());
			t.F.Spine.x = 20.0f;
			Leg(t.F.RightLeg, 20, 2, 30, 10);
			t.Key(0.0f);
			t.F.Turn = { 0, 18, 0 };
			t.F.Head = { 6, -34, 0 };
			Leg(t.F.RightLeg, -28, 2, 62, -10);
			t.Key(0.4f);
			t.F.Turn = { 0, 26, 0 };
			t.F.Spine.x = 28.0f;
			t.F.Head = { -30, -10, 0 };
			Leg(t.F.RightLeg, -40, 4, 122, -16);
			Arm(t.F.LeftArm, 66, 66, 20);
			Arm(t.F.RightArm, 40, 74, 20);
			t.Key(0.72f);
			t.F.Turn = { 0, 12, 0 };
			t.F.Head = { -26, 0, 0 };
			Leg(t.F.RightLeg, 30, 6, 80, 0, 0.6f);
			t.Key(1.2f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::HeelFlick) = t.Done(Meets::Nothing, 0.4f, 0.08f);
			skill(SkillMove::Rainbow) = skill(SkillMove::HeelFlick);
			Drawn& rainbow = skill(SkillMove::Rainbow);
			// The great one: up on both toes, face to the sky as it goes over.
			rainbow.Keys[1].At = 0.24f;
			rainbow.Keys[2].At = 0.42f;
			rainbow.Keys[2].Shape.Turn.y = 34.0f;
			rainbow.Keys[2].Shape.Shift.y = 0.08f;
			rainbow.Keys[3].At = 1.0f;
			rainbow.Keys[3].Shape.Head = { -44, 0, 0 };
			rainbow.Keys[3].Shape.Mouth = 0.4f;
			Arm(rainbow.Keys[3].Shape.LeftArm, 30, 80, 24);
			Arm(rainbow.Keys[3].Shape.RightArm, 20, 84, 24);
		}

		{
			// A little poke through his legs, and round him with a hop.
			Take t(Low());
			Leg(t.F.RightLeg, 0, 6, 52, 8);
			t.Key(0.0f);
			t.F.Hips.x = 14.0f;
			Leg(t.F.RightLeg, 58, 2, 14, 22);
			t.F.Head = { 24, 0, 0 };
			t.Key(0.5f);
			t.F.Turn = { -26, 6, 18 };
			t.F.Shift.y = -0.03f;
			t.F.Head = { 4, 24, 0 };
			Leg(t.F.RightLeg, 30, 18, 60, 0, 0.7f);
			Arm(t.F.LeftArm, 30, 80, 26);
			Arm(t.F.RightArm, -10, 74, 26);
			t.F.Mouth = 0.4f;
			t.Key(1.1f);
			t.F = Low();
			t.F.Turn = { 10, 8, -8 };
			t.Key(1.6f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::Nutmeg) = t.Done(Meets::Nothing, 0.3f, 0.08f);
		}

		{
			// The sole rolls it across.
			Take t(Low());
			Leg(t.F.LeftLeg, 38, 0, 34, -26);
			t.Key(0.0f);
			t.F.Turn.z = 8.0f;
			Leg(t.F.LeftLeg, 44, -4, 40, -34);
			t.F.Head = { 26, 0, 0 };
			t.Key(0.45f);
			Leg(t.F.LeftLeg, 44, -34, 36, -30);
			t.F.Hips.x = -16.0f;
			t.F.Turn.z = 13.0f;
			t.Key(1.1f);
			Leg(t.F.LeftLeg, 16, -10, 34, 0, 0.7f);
			t.Key(1.5f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::BallRoll) = t.Done(Meets::Nothing, 0.6f, 0.08f);
		}

		{
			// The whole windup, and no kick.
			Take t(Low());
			t.F.Hips = { -20, 6, 0 };
			t.F.Spine = { 0, 14, 0 };
			Leg(t.F.RightLeg, -44, 10, 90, 34);
			Arm(t.F.LeftArm, 56, 66, 24);
			Arm(t.F.RightArm, -48, 34, 40);
			t.Key(0.5f);
			Leg(t.F.RightLeg, 26, 0, 40, 10);
			t.F.Hips = { 8, 0, 0 };
			t.F.Turn = { -10, 8, 10 };
			t.F.Shift.y = -0.2f;
			Arm(t.F.LeftArm, 10, 60, 30);
			t.Key(1.0f);
			t.F.Turn = { -18, 10, 14 };
			Leg(t.F.RightLeg, 34, 24, 34, 0, 0.6f);
			t.Key(1.4f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::FakeShot) = t.Done(Meets::Nothing, 0.4f, 0.1f);
		}

		{
			// Right heel to left heel and away.
			Take t(Low());
			t.F.Shift.y = -0.02f;
			Leg(t.F.RightLeg, 32, 0, 30, 0);
			t.Key(0.0f);
			Leg(t.F.RightLeg, -30, 0, 34, -10);
			Leg(t.F.LeftLeg, 26, 0, 24, -10, 0.6f);
			t.F.Shift.y = 0.05f;
			t.F.Head = { 26, 10, 0 };
			Arm(t.F.LeftArm, -30, 66, 26);
			Arm(t.F.RightArm, 40, 66, 26);
			t.Key(0.55f);
			Leg(t.F.LeftLeg, -30, 0, 40, -10);
			Leg(t.F.RightLeg, 24, 4, 30, 0, 0.6f);
			t.F.Turn.y = 14.0f;
			Arm(t.F.LeftArm, 40, 60, 26);
			Arm(t.F.RightArm, -30, 60, 26);
			t.Key(1.1f);
			t.F = Low();
			t.F.Turn.y = 14.0f;
			t.Key(1.55f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::HeelToHeel) = t.Done(Meets::Nothing, 0.3f, 0.08f);
		}

		{
			// The toe under it, a hop over whatever comes sliding.
			Take t(Low());
			Leg(t.F.RightLeg, 26, 4, 30, 26);
			t.Key(0.0f);
			t.F.Shift.y = 0.06f;
			Leg(t.F.RightLeg, 74, 4, 60, -24);
			Leg(t.F.LeftLeg, 20, 6, 40, 20, 0.2f);
			Arm(t.F.LeftArm, 20, 84, 26);
			Arm(t.F.RightArm, 20, 84, 26);
			t.Key(0.45f);
			t.F.Shift.y = 0.3f;
			Leg(t.F.RightLeg, 78, 6, 96, 0);
			Leg(t.F.LeftLeg, 52, 10, 104, 20);
			t.F.Spine.x = 24.0f;
			t.Key(0.95f);
			t.F.Shift.y = 0.0f;
			Leg(t.F.RightLeg, 34, 6, 30, 0, 0.6f);
			Leg(t.F.LeftLeg, -10, 6, 40, 20, 0.6f);
			t.Key(1.45f);
			t.F = Low();
			t.F.Shift.y = -0.2f;
			t.Key(1.7f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::Scoop) = t.Done(Meets::Nothing, 0.6f, 0.08f);

			// The same over a head: higher, and a look up.
			Drawn hat = skill(SkillMove::Scoop);
			hat.Keys[1].Shape.RightLeg = { 92, 4, 0, 40, -10, 0, 0 };
			hat.Keys[1].Shape.Head = { -20, 0, 0 };
			hat.Keys[2].Shape.Shift.y = 0.05f;
			hat.Keys[2].Shape.Head = { -40, 0, 0 };
			hat.Keys[2].Shape.RightLeg = { 40, 6, 0, 60, 0, 0, 0.6f };
			hat.Keys[2].Shape.LeftLeg = Low().LeftLeg;
			skill(SkillMove::SombreroFlick) = hat;
		}

		{
			// A one-two with the boards: a side foot out, and off.
			Take t(Low());
			Leg(t.F.RightLeg, -20, 12, 44, 0, 0, 40);
			t.Key(0.0f);
			Leg(t.F.RightLeg, 44, 22, 14, 0, 0, 40);
			t.F.Hips.x = -18.0f;
			t.F.Head = { 4, -46, 0 };
			t.Key(0.32f);
			t.F = Low();
			t.F.Turn.y = 14.0f;
			t.F.Head = { 0, -50, 0 };
			t.Key(0.8f);
			t.F.Head = { 6, -20, 0 };
			t.Key(1.5f);
			t.F = Low();
			t.Key(2.0f);
			skill(SkillMove::WallPop) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		{
			// Juggled round the foot: flicked up, the leg over it, caught on the thigh.
			Take t(Low());
			Leg(t.F.RightLeg, 24, 4, 30, 10);
			t.Key(0.0f);
			t.F.Shift.y = 0.0f;
			t.F.Spine = { -4, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			Leg(t.F.RightLeg, 62, 0, 50, -10);
			Arm(t.F.LeftArm, 0, 80, 30);
			Arm(t.F.RightArm, 0, 80, 30);
			t.Key(0.35f);
			Leg(t.F.RightLeg, 84, -20, 40, 10);
			t.Key(0.62f);
			Leg(t.F.RightLeg, 100, 24, 36, 10);
			t.F.Turn = { 0, -10, -8 };
			t.Key(0.88f);
			Leg(t.F.RightLeg, 60, 34, 60, 0);
			t.Key(1.12f);
			Leg(t.F.RightLeg, 72, 4, 84, 0);
			t.Key(1.4f);
			Leg(t.F.RightLeg, 24, 5, 34, 0, 0.4f);
			t.F.Turn = { 0, 0, 0 };
			t.Key(1.75f);
			t.F = Ready();
			t.Key(2.0f);
			skill(SkillMove::AroundWorld) = t.Done(Meets::Nothing, 1.0f, 0.1f);
		}

		

		// --- Power-ups --------------------------------------------------------------------------------
		{
			// Overarm, hard and low: kegs, cans.
			Take t(Ready());
			t.F.Hips.x = -16.0f;
			Arm(t.F.RightArm, 54, 62, 104, -40, 90);
			t.Key(0.0f);
			t.F.Turn = { -10, -8, 0 };
			t.F.Hips = { -28, 0, 0 };
			t.F.Spine = { -8, -22, 0 };
			t.F.Head = { 0, 30, 0 };
			Arm(t.F.RightArm, 60, 84, 100, -60, 90);
			Arm(t.F.LeftArm, 82, 16, 14);
			t.F.Brow = 0.8f;
			t.Key(0.35f);
			t.F.Turn = { 10, 12, 0 };
			t.F.Hips = { 14, 4, 0 };
			t.F.Spine = { 16, 20, 0 };
			t.F.Head = { -6, -14, 0 };
			Arm(t.F.RightArm, 112, 14, 10, 0, 20);
			Arm(t.F.LeftArm, -20, 40, 50);
			t.F.Mouth = 0.6f;
			t.Key(1.0f);
			t.F.Spine = { 26, 24, 0 };
			Arm(t.F.RightArm, 40, -10, 20, 0, 5);
			t.Key(1.4f);
			t.F = Ready();
			t.Key(2.0f);
			power(PowerUp::SeekerCans) = t.Done(Meets::Nothing, 0.2f, 0.1f);

			// Bowled along the ground with both hands.
			Take u(Ready());
			u.F.Shift.y = -0.16f;
			Arm(u.F.LeftArm, -30, 20, 30, 0, 40);
			Arm(u.F.RightArm, -30, 20, 30, 0, 40);
			u.Key(0.0f);
			u.F.Shift.y = -0.3f;
			u.F.Spine = { 34, 0, 0 };
			u.F.Head = { -26, 0, 0 };
			Arm(u.F.LeftArm, -58, 14, 20, 0, 40);
			Arm(u.F.RightArm, -58, 14, 20, 0, 40);
			u.F.Brow = 0.9f;
			u.Key(0.36f);
			u.F.Spine = { 30, 0, 0 };
			Arm(u.F.LeftArm, 88, 6, 6, 0, 5);
			Arm(u.F.RightArm, 88, 6, 6, 0, 5);
			u.F.Mouth = 0.7f;
			u.Key(1.0f);
			u.F.Shift.y = -0.16f;
			u.F.Spine = { 12, 0, 0 };
			Arm(u.F.LeftArm, 118, 14, 12, 0, 5);
			Arm(u.F.RightArm, 118, 14, 12, 0, 5);
			u.Key(1.4f);
			u.F = Ready();
			u.Key(2.0f);
			power(PowerUp::PowderKeg) = u.Done(Meets::Nothing, 0.1f, 0.1f);

			// A bucket's swing: slung from the hip.
			Drawn sling = power(PowerUp::PowderKeg);
			sling.Keys[1].Shape.Turn.x = -22.0f;
			sling.Keys[1].Shape.Spine = { 20, -24, 0 };
			sling.Keys[1].Shape.LeftArm = { 10, -10, 30, 40, 0, 0, 50, 0 };
			sling.Keys[2].Shape.Turn.x = 12.0f;
			sling.Keys[2].Shape.Spine = { 14, 20, 0 };
			power(PowerUp::GreaseSlick) = sling;
		}

		{
			// Shaken hard, then held out in front with both hands against the kick of it.
			Take t(Ready());
			Arm(t.F.RightArm, 50, 20, 90, 20, 95);
			Arm(t.F.LeftArm, 40, 16, 96, 30, 60);
			t.Key(0.0f);
			t.F.RightArm.Swing = 74.0f;
			t.F.LeftArm.Swing = 64.0f;
			t.Key(0.25f);
			t.F.RightArm.Swing = 44.0f;
			t.F.LeftArm.Swing = 36.0f;
			t.Key(0.5f);
			t.F.Shift.y = -0.2f;
			t.F.Turn.y = -8.0f;
			t.F.Spine = { 10, 0, 0 };
			Arm(t.F.RightArm, 84, 2, 12, 10, 95);
			Arm(t.F.LeftArm, 84, 2, 14, 10, 95);
			t.F.Mouth = 0.6f;
			t.F.Lids = 0.4f;
			t.Key(1.0f);
			t.F.RightArm.Swing = t.F.LeftArm.Swing = 94.0f;
			t.Key(1.4f);
			t.F = Ready();
			t.Key(2.0f);
			power(PowerUp::FreezeFizz) = t.Done(Meets::Nothing, 0.0f, 0.1f);
		}

		{
			// Fists together, chest out: iron.
			Take t(Ready());
			t.F.Shift.y = -0.2f;
			t.F.Spine = { 22, 0, 0 };
			Arm(t.F.LeftArm, 30, 30, 100, 40, 100);
			Arm(t.F.RightArm, 30, 30, 100, 40, 100);
			t.Key(0.0f);
			t.F.Shift.y = -0.26f;
			t.F.Spine = { 30, 0, 0 };
			t.F.Lids = 0.9f;
			t.Key(0.45f);
			t.F.Shift.y = -0.06f;
			t.F.Spine = { -12, 0, 0 };
			t.F.Chest = { -12, 0, 0 };
			t.F.Head = { -14, 0, 0 };
			Arm(t.F.LeftArm, -14, 58, 96, -20, 100);
			Arm(t.F.RightArm, -14, 58, 96, -20, 100);
			t.F.Mouth = 1.0f;
			t.F.Brow = 1.0f;
			t.F.Lids = 0.0f;
			t.F.Wings = 1.0f;
			t.Key(1.0f);
			t.Key(1.4f);
			t.F = Ready();
			t.Key(2.0f);
			power(PowerUp::IronHide) = t.Done(Meets::Nothing, 0.0f, 0.08f);

			// Two stamps of the boots.
			Take u(Ready());
			Leg(u.F.RightLeg, 60, 8, 84, 0);
			Arm(u.F.LeftArm, 50, 20, 90, 0, 100);
			Arm(u.F.RightArm, -40, 20, 80, 0, 100);
			u.Key(0.0f);
			Leg(u.F.RightLeg, 14, 6, 24, -10, 1);
			Leg(u.F.LeftLeg, 66, 8, 92, 0);
			Arm(u.F.LeftArm, -40, 20, 80, 0, 100);
			Arm(u.F.RightArm, 50, 20, 90, 0, 100);
			u.Key(0.6f);
			Leg(u.F.LeftLeg, 14, 6, 30, -12, 1);
			u.F.Shift.y = -0.18f;
			u.F.Turn.y = 12.0f;
			u.F.Brow = 1.0f;
			u.F.Mouth = 0.6f;
			u.Key(1.0f);
			u.F = Ready();
			u.Key(2.0f);
			power(PowerUp::NitroBoots) = u.Done(Meets::Nothing, 0.0f, 0.1f);

			// A hand thrown out at the ball: come here.
			Take v(Ready());
			Arm(v.F.RightArm, 20, 30, 110, 0, 90);
			v.Key(0.0f);
			v.F.Turn = { 14, 4, 0 };
			v.F.Spine = { 6, 16, 0 };
			Arm(v.F.RightArm, 92, 8, 4, 0, 0);
			Arm(v.F.LeftArm, -30, 44, 50, 0, 80);
			v.F.Shift.y = -0.14f;
			v.F.Brow = 0.8f;
			v.Key(1.0f);
			v.F.RightArm.Curl = 70.0f;
			v.Key(1.35f);
			Arm(v.F.RightArm, 40, 20, 100, 0, 100);
			v.Key(1.7f);
			v.F = Ready();
			v.Key(2.0f);
			power(PowerUp::MagnetGlove) = v.Done(Meets::Nothing, 1.0f, 0.1f);

			// Calls it down off the crane: an arm up, and swept across.
			Take w(Ready());
			w.F.Head = { -20, 0, 0 };
			Arm(w.F.RightArm, 120, 40, 40, 0, 10);
			w.Key(0.0f);
			w.F.Spine = { -10, -14, 0 };
			Arm(w.F.RightArm, 172, 20, 8, 0, 10);
			w.F.Mouth = 0.7f;
			w.Key(0.6f);
			w.F.Turn.x = 20.0f;
			w.F.Spine = { 14, 22, 0 };
			w.F.Head = { 0, -10, 0 };
			Arm(w.F.RightArm, 88, -14, 10, 0, 10);
			w.F.Brow = 1.0f;
			w.Key(1.0f);
			w.Key(1.35f);
			w.F = Ready();
			w.Key(2.0f);
			power(PowerUp::WreckingBall) = w.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		// --- The captains' own ------------------------------------------------------------------------
		{
			// Head down, scraping the turf: here he comes.
			Take t(Ready());
			t.F.Shift.y = -0.2f;
			t.F.Spine = { 34, 0, 0 };
			t.F.Head = { 14, 0, 0 };
			Leg(t.F.RightLeg, 20, 6, 60, 10);
			Arm(t.F.LeftArm, -20, 34, 80, 0, 100);
			Arm(t.F.RightArm, -20, 34, 80, 0, 100);
			t.F.Brow = 1.0f;
			t.Key(0.0f);
			Leg(t.F.RightLeg, -40, 6, 50, 30);
			t.F.Spine = { 42, 0, 0 };
			t.Key(0.4f);
			Leg(t.F.RightLeg, 24, 6, 70, 0);
			t.Key(0.65f);
			t.F.Turn.y = 20.0f;
			t.F.Shift = { 0, -0.24f, 0.12f };
			t.F.Head = { 28, 0, 0 };
			Leg(t.F.RightLeg, 50, 6, 60, -10, 0.6f);
			Arm(t.F.LeftArm, -54, 34, 60, 0, 100);
			Arm(t.F.RightArm, -54, 34, 60, 0, 100);
			t.F.Mouth = 0.8f;
			t.Key(1.0f);
			t.F.Shift.y = -0.16f;
			Leg(t.F.RightLeg, 14, 6, 26, -12, 1);
			t.Key(2.0f);
			own(AbilityKind::RamRaid) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		// Thrown up and brought down with everything: a drum, a wave, ice, mud.
		const auto slam = [](float lift, float open, bool fists) -> Drawn
		{
			Take t(Ready());
			t.F.Shift.y = -0.22f;
			t.F.Spine = { 20, 0, 0 };
			Arm(t.F.LeftArm, 20, open, 40, 0, fists ? 100.0f : 5.0f);
			Arm(t.F.RightArm, 20, open, 40, 0, fists ? 100.0f : 5.0f);
			t.Key(0.0f);
			t.F.Shift.y = lift;
			t.F.Turn.y = -10.0f;
			t.F.Spine = { -18, 0, 0 };
			t.F.Chest = { -12, 0, 0 };
			t.F.Head = { -16, 0, 0 };
			Arm(t.F.LeftArm, 176, open, 26, 0, fists ? 100.0f : 5.0f);
			Arm(t.F.RightArm, 176, open, 26, 0, fists ? 100.0f : 5.0f);

			if (lift > 0.05f)
			{
				Leg(t.F.LeftLeg, 20, 8, 70, 30);
				Leg(t.F.RightLeg, 4, 8, 84, 30);
			}

			t.F.Mouth = 0.6f;
			t.F.Brow = 1.0f;
			t.F.Wings = 1.0f;
			t.Key(0.5f);
			t.F = Ready();
			t.F.Shift = { 0, -0.44f, 0.02f };
			t.F.Turn.y = 8.0f;
			t.F.Spine = { 42, 0, 0 };
			t.F.Chest = { 14, 0, 0 };
			t.F.Head = { -30, 0, 0 };
			Arm(t.F.LeftArm, 74, 6, 6, 0, fists ? 100.0f : 0.0f);
			Arm(t.F.RightArm, 74, 6, 6, 0, fists ? 100.0f : 0.0f);
			Leg(t.F.LeftLeg, 62, 12, 96, -20, 1);
			Leg(t.F.RightLeg, 30, 14, 92, -6, 1);
			t.F.Mouth = 1.0f;
			t.F.Brow = 1.0f;
			t.Key(1.0f);
			t.F.Shift.y = -0.4f;
			t.Key(1.45f);
			t.F = Ready();
			t.Key(2.0f);
			return t.Done(Meets::Nothing, 0.0f, 0.08f);
		};
		own(AbilityKind::WarDrum) = slam(0.3f, 12.0f, true);
		own(AbilityKind::IceWall) = slam(0.0f, 24.0f, true);
		own(AbilityKind::MudBath) = slam(0.22f, 34.0f, false);

		{
			// Both arms hauled in as on a net.
			Take t(Ready());
			Arm(t.F.LeftArm, 90, 50, 16, 0, 5);
			Arm(t.F.RightArm, 90, 50, 16, 0, 5);
			t.F.Spine = { 16, 0, 0 };
			t.Key(0.0f);
			t.F.Turn.y = 10.0f;
			Arm(t.F.LeftArm, 96, 66, 6, 0, 5);
			Arm(t.F.RightArm, 96, 66, 6, 0, 5);
			t.F.Brow = 0.8f;
			t.Key(0.55f);
			t.F.Turn.y = -12.0f;
			t.F.Shift.y = -0.22f;
			t.F.Spine = { -4, 0, 0 };
			Arm(t.F.LeftArm, -10, 30, 116, 0, 100);
			Arm(t.F.RightArm, -10, 30, 116, 0, 100);
			t.F.Mouth = 0.6f;
			t.Key(1.0f);
			t.Key(1.45f);
			t.F = Ready();
			t.Key(2.0f);
			own(AbilityKind::Undertow) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		{
			// A blink: folded small, then burst out of it.
			Take t(Low());
			t.Key(0.0f);
			t.F.Shift.y = -0.3f;
			t.F.Turn = { 0, 22, 0 };
			t.F.Spine = { 34, 0, 0 };
			Arm(t.F.LeftArm, 20, 6, 120, 40, 90);
			Arm(t.F.RightArm, 20, 6, 120, 40, 90);
			t.Key(0.8f);
			t.F.Shift.y = -0.12f;
			t.F.Turn.y = 26.0f;
			t.F.Spine = { 6, 0, 0 };
			Arm(t.F.LeftArm, -66, 24, 14, 0, 0);
			Arm(t.F.RightArm, -66, 24, 14, 0, 0);
			t.F.Brow = 0.8f;
			t.Key(1.1f);
			t.F = Low();
			t.Key(2.0f);
			own(AbilityKind::GhostStep) = t.Done(Meets::Nothing, 0.0f, 0.06f);
		}

		{
			// The hat's brim, and then a long finger at everybody.
			Take t(Easy());
			t.F.Head = { 20, 0, 0 };
			Arm(t.F.RightArm, 122, 26, 104, 30, 60);
			t.F.Lids = 0.8f;
			t.Key(0.0f);
			t.F.Shift.y = 0.0f;
			t.F.Spine = { 8, 14, 0 };
			t.Key(0.5f);
			t.F.Turn.x = 24.0f;
			t.F.Spine = { -8, 16, 0 };
			t.F.Head = { -8, -26, 0 };
			Arm(t.F.RightArm, 94, 14, 2, 0, 20);
			Arm(t.F.LeftArm, -20, 50, 40, 0, 5);
			t.F.Lids = 0.0f;
			t.F.Mouth = 1.0f;
			t.F.Brow = 1.0f;
			t.Key(1.0f);
			t.F.Turn.x = 4.0f;
			t.Key(1.5f);
			t.F = Ready();
			t.Key(2.0f);
			own(AbilityKind::GraveChill) = t.Done(Meets::Nothing, 0.0f, 0.1f);
		}

		{
			// The boot struck on the turf like a match.
			Take t(Ready());
			Leg(t.F.RightLeg, 34, 8, 50, 0);
			Arm(t.F.LeftArm, 30, 40, 60, 0, 100);
			Arm(t.F.RightArm, -30, 40, 70, 0, 100);
			t.Key(0.0f);
			t.F.Hips.x = -20.0f;
			Leg(t.F.RightLeg, -36, 10, 60, 20);
			t.F.Brow = 1.0f;
			t.Key(0.55f);
			t.F.Hips.x = 16.0f;
			t.F.Shift.y = -0.16f;
			Leg(t.F.RightLeg, 44, 6, 10, -22);
			t.F.Head = { 16, 0, 0 };
			t.F.Mouth = 0.8f;
			t.Key(1.0f);
			Leg(t.F.RightLeg, 60, 8, 60, 0);
			Arm(t.F.LeftArm, -10, 50, 100, -20, 100);
			Arm(t.F.RightArm, -10, 50, 100, -20, 100);
			t.F.Head = { -14, 0, 0 };
			t.Key(1.45f);
			t.F = Ready();
			t.Key(2.0f);
			own(AbilityKind::HotFoot) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		{
			// Hands drawn apart with something crackling between them, flung forward.
			Take t(Ready());
			Arm(t.F.LeftArm, 60, 4, 70, 20, 40);
			Arm(t.F.RightArm, 60, 4, 70, 20, 40);
			t.Key(0.0f);
			t.F.Spine = { -8, 0, 0 };
			Arm(t.F.LeftArm, 60, 70, 60, 0, 40);
			Arm(t.F.RightArm, 60, 70, 60, 0, 40);
			t.F.Lids = 0.0f;
			t.F.Mouth = 0.8f;
			t.Key(0.6f);
			t.F.Shift = { 0, -0.18f, 0.06f };
			t.F.Turn.y = 14.0f;
			t.F.Spine = { 14, 0, 0 };
			t.F.Head = { -14, 0, 0 };
			Arm(t.F.LeftArm, 94, 6, 2, 0, 0);
			Arm(t.F.RightArm, 94, 6, 2, 0, 0);
			t.F.Brow = 1.0f;
			t.Key(1.0f);
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 14.0f;
			t.Key(1.45f);
			t.F = Ready();
			t.Key(2.0f);
			own(AbilityKind::ArcLash) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		{
			// Spun like a top, arms out.
			Take t(Ready());
			t.F.Shift.y = -0.16f;
			t.F.Hips.x = -30.0f;
			Arm(t.F.LeftArm, 60, 20, 60, 40, 5);
			Arm(t.F.RightArm, -40, 40, 40, 0, 5);
			t.Key(0.0f);
			t.F.Hips.x = 0.0f;
			t.F.Turn = { 110, 0, 6 };
			t.F.Shift.y = 0.06f;
			Arm(t.F.LeftArm, 0, 92, 6, 0, 0);
			Arm(t.F.RightArm, 0, 92, 6, 0, 0);
			Leg(t.F.LeftLeg, 4, 4, 6, 30, 0.2f);
			Leg(t.F.RightLeg, 30, 20, 80, 20);
			t.Key(0.6f);
			t.F.Turn = { 270, 0, -4 };
			Arm(t.F.LeftArm, 60, 90, 6, 0, 0);
			Arm(t.F.RightArm, 60, 90, 6, 0, 0);
			t.F.Mouth = 0.5f;
			t.Key(1.1f);
			t.F = Ready();
			t.F.Turn.x = 360.0f;
			t.F.Shift.y = -0.2f;
			Arm(t.F.LeftArm, 86, 20, 10, 0, 0);
			Arm(t.F.RightArm, 86, 20, 10, 0, 0);
			t.Key(1.6f);
			t.F = Ready();
			t.F.Turn.x = 360.0f;
			t.Key(2.0f);
			own(AbilityKind::DustDevil) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		{
			// Crouch, and up on a beat of the wings.
			Take t(Ready());
			t.F.Shift.y = -0.34f;
			t.F.Spine = { 30, 0, 0 };
			Arm(t.F.LeftArm, -50, 30, 20);
			Arm(t.F.RightArm, -50, 30, 20);
			t.F.Wings = 0.4f;
			t.Key(0.0f);
			t.F.Shift.y = -0.4f;
			t.F.Wings = 1.0f;
			t.Key(0.55f);
			t.F.Shift.y = 0.1f;
			t.F.Turn.y = 10.0f;
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { -16, 0, 0 };
			Arm(t.F.LeftArm, 20, 70, 14, 0, 0);
			Arm(t.F.RightArm, 20, 70, 14, 0, 0);
			Leg(t.F.LeftLeg, 4, 5, 20, 40);
			Leg(t.F.RightLeg, -14, 5, 40, 40);
			t.F.Wings = 2.0f;
			t.F.Mouth = 0.9f;
			t.Key(1.0f);
			t.F.Turn.y = 26.0f;
			t.Key(1.6f);
			t.Key(2.0f);
			own(AbilityKind::RoyalFlight) = t.Done(Meets::Nothing, 0.0f, 0.08f);
		}

		{
			// Two fingers to the brow, and the palms lifted: up you go.
			Take t(Easy());
			Arm(t.F.LeftArm, 20, 20, 60, 0, 5);
			Arm(t.F.RightArm, 120, 30, 110, 30, 30);
			t.F.Lids = 0.8f;
			t.Key(0.0f);
			t.Key(0.35f);
			t.F.Shift.y = -0.1f;
			Arm(t.F.LeftArm, 40, 24, 50, 0, 0);
			Arm(t.F.RightArm, 40, 24, 50, 0, 0);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 90.0f;
			t.F.Lids = 0.0f;
			t.Key(0.65f);
			t.F.Shift.y = 0.02f;
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { -20, 0, 0 };
			t.F.LeftArm.Swing = t.F.RightArm.Swing = 120.0f;
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 34.0f;
			t.F.LeftArm.Elbow = t.F.RightArm.Elbow = 24.0f;
			t.F.Mouth = 0.4f;
			t.Key(1.0f);
			t.Key(1.5f);
			t.F = Ready();
			t.Key(2.0f);
			own(AbilityKind::ZeroG) = t.Done(Meets::Nothing, 0.0f, 0.09f);
		}
	}

} // namespace SuperStrikers::Bake
