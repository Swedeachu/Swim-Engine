#include "Tools/Bake/CastMoves.h"

// Between the posts.
namespace SuperStrikers::Bake
{

	void AddKeeper(DrawnBook& book)
	{
		const auto of = [&book](Action action) -> Drawn& { return book.Of[static_cast<std::size_t>(action)]; };

		// --- Dives to the right. Push off the far foot, long through the air, the hands together at
		// the contact, land on the side, a roll of the shoulder. ----------------------------------------
		for (std::size_t high = 0; high < 3; ++high)
		{
			const float n = static_cast<float>(high);
			Take t(Ready());
			t.F.Shift = { 0.06f, -0.3f + 0.04f * n, 0.0f };
			t.F.Turn = { 0, 6, 22 };
			t.F.Spine = { 14, 0, 14 };
			Leg(t.F.RightLeg, 46, 26, 74, -12, 0.3f);
			Leg(t.F.LeftLeg, 30, 24, 60, -4, 0.8f);
			Arm(t.F.RightArm, 40, 40, 50, 0, 5);
			Arm(t.F.LeftArm, 50, 20, 60, 0, 5);
			t.F.Brow = 0.6f;
			t.Key(0.0f);
			t.F.Turn = { 0, 4, 52 + 6 * n };
			t.F.Shift = { 0.2f, -0.34f + 0.2f * n, 0.0f };
			t.F.Spine = { 4, 0, 6 };
			t.F.Chest = { 0, 0, 6 };
			t.F.Head = { -4, 0, -16 };
			Leg(t.F.RightLeg, 24, 8, 46, 14);
			Leg(t.F.LeftLeg, -4, 26, 8, 40);
			Arm(t.F.RightArm, 60, 112, 24, 0, 4);
			Arm(t.F.LeftArm, 96, 60, 30, 0, 4);
			t.F.Mouth = 0.5f;
			t.Key(0.5f);
			// Full stretch: a bow from the fingertips to the toes.
			t.F.Turn = { 0, 0, high == 0 ? 84.0f : high == 1 ? 80.0f : 66.0f };
			t.F.Shift = { 0.3f, high == 0 ? -0.72f : high == 1 ? -0.26f : 0.12f, 0.02f };
			t.F.Spine = { -6, 0, -8 };
			t.F.Chest = { -6, 0, -10 };
			t.F.Head = { -6, 0, -22 };
			Leg(t.F.RightLeg, 16, 2, 38, 34);
			Leg(t.F.LeftLeg, -10, 14, 6, 44);
			Arm(t.F.RightArm, 172, 14, 8, 0, 4);
			Arm(t.F.LeftArm, 168, -6, 14, 0, 4);
			t.F.Mouth = 0.8f;
			t.F.Lids = 0.0f;
			t.Key(1.0f);
			t.F.Turn = { 4, 6, 88 };
			t.F.Shift = { 0.34f, high == 2 ? -0.42f : -0.76f, 0.02f };
			t.F.Spine = { 6, 0, 0 };
			Leg(t.F.LeftLeg, 14, 22, 30, 30);
			Leg(t.F.RightLeg, 34, 4, 56, 20);
			Arm(t.F.RightArm, 158, 10, 24, 0, 20);
			Arm(t.F.LeftArm, 142, 0, 34, 0, 20);
			t.Key(high == 2 ? 1.32f : 1.2f);
			t.F.Turn = { 8, 8, 84 };
			t.F.Shift.y = -0.88f;
			t.F.Spine = { 16, 0, 0 };
			t.F.Chest = { 8, 0, 0 };
			Leg(t.F.LeftLeg, 48, 2, 66, 10);
			Leg(t.F.RightLeg, 38, -4, 70, 10);
			Arm(t.F.RightArm, 128, 10, 52, 0, 30);
			Arm(t.F.LeftArm, 104, 0, 60, 0, 30);
			t.F.Mouth = 0.3f;
			t.F.Lids = 0.5f;
			t.Key(1.58f);
			t.F.Turn = { 8, 10, 82 };
			t.F.Lids = 0.15f;
			t.Key(2.0f);
			book.Dives[high] = t.Done(Meets::Hands, 0.7f, 0.08f);
			book.Dives[high].Lies = true;
			book.Dives[high].Window = 0.7f;
		}


		// --- Standing saves: scooped off the turf, taken to the chest, plucked overhead. ---------------
		for (std::size_t high = 0; high < 3; ++high)
		{
			Take t(Ready());
			t.F.Shift.y = -0.12f;
			Arm(t.F.LeftArm, 44, 14, 62, 0, 5);
			Arm(t.F.RightArm, 44, 14, 62, 0, 5);
			t.Key(0.0f);

			if (high == 0)
			{
				t.F.Shift.y = -0.46f;
				t.F.Spine = { 40, 0, 0 };
				t.F.Chest = { 14, 0, 0 };
				t.F.Head = { 6, 0, 0 };
				Leg(t.F.RightLeg, 64, 8, 108, -10, 1);
				Leg(t.F.LeftLeg, 18, 12, 96, 24, 0.6f);
				Arm(t.F.LeftArm, 58, 2, 22, 0, 5);
				Arm(t.F.RightArm, 58, 2, 22, 0, 5);
			}
			else if (high == 1)
			{
				t.F.Shift.y = -0.1f;
				t.F.Spine = { 16, 0, 0 };
				Arm(t.F.LeftArm, 58, 4, 64, 16, 5);
				Arm(t.F.RightArm, 58, 4, 64, 16, 5);
			}
			else
			{
				t.F.Shift.y = 0.16f;
				t.F.Turn.y = -4.0f;
				t.F.Spine = { -8, 0, 0 };
				t.F.Head = { -20, 0, 0 };
				Leg(t.F.RightLeg, 52, 8, 84, 10);
				Leg(t.F.LeftLeg, -4, 5, 8, 40);
				Arm(t.F.LeftArm, 160, 6, 16, 0, 5);
				Arm(t.F.RightArm, 160, 6, 16, 0, 5);
			}

			t.F.Mouth = 0.3f;
			t.Key(1.0f);
			// Gathered in, both arms round it.
			t.F = Ready();
			t.F.Shift.y = high == 0 ? -0.3f : -0.16f;
			t.F.Spine = { 24, 0, 0 };
			t.F.Head = { 4, 0, 0 };
			Arm(t.F.LeftArm, 34, 8, 104, 36, 40);
			Arm(t.F.RightArm, 34, 8, 104, 36, 40);
			t.Key(1.5f);
			t.F.Shift.y = -0.06f;
			t.F.Spine = { 12, 0, 0 };
			t.Key(2.0f);
			book.Catches[high] = t.Done(Meets::Hands, 1.0f, 0.07f);
			book.Catches[high].Window = 0.8f;
		}

		{
			// Down in a ball at his feet.
			Take t(Ready());
			t.F.Shift.y = -0.4f;
			t.F.Turn = { 0, 24, 0 };
			t.F.Spine = { 30, 0, 0 };
			Arm(t.F.LeftArm, 70, 26, 20, 0, 5);
			Arm(t.F.RightArm, 70, 26, 20, 0, 5);
			Leg(t.F.LeftLeg, 40, 12, 96, 0, 0.4f);
			Leg(t.F.RightLeg, -6, 14, 60, 30);
			t.Key(0.0f);
			t.F.Turn = { 10, 66, 24 };
			t.F.Shift = { 0.04f, -0.82f, 0.06f };
			t.F.Spine = { 16, 0, 8 };
			t.F.Head = { -26, 0, -10 };
			Arm(t.F.LeftArm, 122, 26, 26, 0, 5);
			Arm(t.F.RightArm, 130, 26, 22, 0, 5);
			Leg(t.F.LeftLeg, 36, 20, 70, 20);
			Leg(t.F.RightLeg, 8, 22, 60, 30);
			t.F.Mouth = 0.5f;
			t.Key(1.0f);
			t.F.Turn = { 16, 74, 46 };
			t.F.Shift.y = -0.88f;
			t.F.Spine = { 38, 0, 6 };
			t.F.Chest = { 16, 0, 0 };
			t.F.Head = { 16, 0, 0 };
			Arm(t.F.LeftArm, 74, 6, 92, 30, 40);
			Arm(t.F.RightArm, 74, 6, 92, 30, 40);
			Leg(t.F.LeftLeg, 78, 14, 104, 10);
			Leg(t.F.RightLeg, 66, 16, 98, 10);
			t.F.Lids = 0.7f;
			t.Key(1.45f);
			t.Key(2.0f);
			of(Action::KeeperSmother) = t.Done(Meets::Hands, 0.6f, 0.08f);
			of(Action::KeeperSmother).Lies = true;
			of(Action::KeeperSmother).Window = 0.8f;
		}

		{
			Take t(Ready());
			t.F.Spine = { 10, 0, 0 };
			t.F.Head = { -8, 0, 0 };
			Arm(t.F.LeftArm, 26, 10, 88, 34, 40);
			Arm(t.F.RightArm, 26, 10, 88, 34, 40);
			t.Key(0.0f);
			t.F.Head = { -8, 16, 0 };
			t.F.Shift.y = -0.07f;
			t.Key(0.4f);
			t.F.Head = { -8, -16, 0 };
			t.Key(0.75f);
			of(Action::KeeperHold) = t.Done(Meets::Hands, 0.0f, 0.18f);
			of(Action::KeeperHold).Loop = 2.6f;
		}

		{
			// Bowled overarm.
			Take t(Ready());
			t.F.Hips.x = -20.0f;
			Arm(t.F.RightArm, -20, 40, 60, 0, 40);
			Arm(t.F.LeftArm, 40, 30, 40);
			t.Key(0.0f);
			t.F.Turn = { -26, -12, 6 };
			t.F.Shift.y = -0.1f;
			t.F.Hips = { -20, 0, 0 };
			t.F.Spine = { -8, -20, 6 };
			t.F.Chest = { -8, -18, 4 };
			t.F.Head = { -4, 40, 0 };
			Arm(t.F.RightArm, -52, 74, 16, 0, 40);
			Arm(t.F.LeftArm, 98, 20, 10, 0, 10);
			Leg(t.F.LeftLeg, 40, 6, 22, -10);
			Leg(t.F.RightLeg, -10, 6, 36, 6, 1);
			t.Key(0.4f);
			t.F.Turn = { 8, 8, -6 };
			t.F.Hips = { 14, 2, 0 };
			t.F.Spine = { 10, 16, -8 };
			t.F.Chest = { 6, 14, -4 };
			t.F.Head = { 0, -14, 0 };
			Arm(t.F.RightArm, 152, 14, 6, 0, 20);
			Arm(t.F.LeftArm, 10, 40, 40);
			Leg(t.F.LeftLeg, 26, 6, 34, -16, 1);
			Leg(t.F.RightLeg, -26, 6, 30, 30, 0.4f);
			t.F.Mouth = 0.4f;
			t.Key(1.0f);
			t.F.Turn = { 24, 20, -6 };
			t.F.Spine = { 24, 20, -6 };
			Arm(t.F.RightArm, 58, 0, 14, 0, 5);
			Arm(t.F.LeftArm, -46, 34, 40);
			Leg(t.F.RightLeg, 10, 8, 56, 10);
			t.Key(1.35f);
			t.F = Ready();
			t.Key(2.0f);
			of(Action::KeeperThrow) = t.Done(Meets::Nothing, 0.4f, 0.1f);

			// Dropped and kicked: the arms let go early, the leg does the rest.
			Drawn punt = of(Action::Shot);
			punt.Keys[0].Shape.LeftArm = { 40, 8, 10, 50, 0, 0, 10, 0 };
			punt.Keys[0].Shape.RightArm = { 40, 8, 10, 50, 0, 0, 10, 0 };
			punt.Keys[1].Shape.LeftArm = { 66, 8, 10, 14, 0, 0, 5, 0 };
			punt.Keys[1].Shape.RightArm = { 66, 8, 10, 14, 0, 0, 5, 0 };
			punt.Keys[2].Shape.RightLeg = { 58, 6, 0, 14, 44, 0, 0 };
			punt.Keys[2].Shape.Turn.y = -14.0f;
			punt.Keys[2].Shape.LeftArm.Raise = 70.0f;
			punt.Keys[3].Shape.RightLeg.Swing = 122.0f;
			punt.Keys[3].Shape.Turn.y = -20.0f;
			of(Action::KeeperPunt) = punt;
		}

		{
			// It is in: sat in the grass, looking at it, a fist into the turf.
			Take t(Ready());
			t.F.Turn = { 0, -30, 6 };
			t.F.Shift.y = -0.84f;
			t.F.Spine = { 34, 0, 0 };
			t.F.Head = { 4, 24, 0 };
			Leg(t.F.LeftLeg, 72, 16, 92, 0);
			Leg(t.F.RightLeg, 54, 22, 30, 10);
			Arm(t.F.LeftArm, 44, 26, 40, 20, 40);
			Arm(t.F.RightArm, -30, 40, 8, 0, 5);
			t.F.Brow = -0.9f;
			t.F.Lids = 0.3f;
			t.Key(0.0f);
			t.F.Spine = { 46, 0, 0 };
			t.F.Head = { 34, 0, 0 };
			t.F.Lids = 0.8f;
			t.Key(0.25f);
			Arm(t.F.RightArm, 40, 44, 90, 0, 100);
			t.F.Brow = 0.4f;
			t.Key(0.42f);
			Arm(t.F.RightArm, -10, 40, 14, 0, 100);
			t.F.Head = { 38, -6, 0 };
			t.Key(0.48f);
			t.F.Head = { 32, 10, 0 };
			t.Key(0.75f);
			of(Action::KeeperBeaten) = t.Done(Meets::Nothing, 0.0f, 0.3f);
			of(Action::KeeperBeaten).Loop = 4.4f;
			of(Action::KeeperBeaten).Lies = true;
		}
	}

} // namespace SuperStrikers::Bake
