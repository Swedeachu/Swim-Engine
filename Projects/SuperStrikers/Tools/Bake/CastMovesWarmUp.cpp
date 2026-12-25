#include "Tools/Bake/CastMoves.h"

// Before the match: getting the legs warm. In rounds, right side then left.
namespace SuperStrikers::Bake
{

	namespace
	{

		void Both(Figure& f, float swing, float raise, float elbow, float twist = 0.0f, float curl = 30.0f)
		{
			Arm(f.LeftArm, swing, raise, elbow, twist, curl);
			Arm(f.RightArm, swing, raise, elbow, twist, curl);
		}

		Figure Loose()
		{
			Figure f = Easy();
			Leg(f.LeftLeg, 3, 7, 6, 0, 1, 8);
			Leg(f.RightLeg, 3, 7, 6, 0, 1, 8);
			return f;
		}

		Drawn Round(Take& take, float seconds)
		{
			Drawn clip = take.Done(Meets::Nothing, 0.15f, 0.35f);
			clip.Loop = seconds;
			return clip;
		}

		// The first half of the round, and the same with the other side.
		template <typename F> void Sides(Take& take, F&& half)
		{
			std::vector<Figure> shapes;
			std::vector<float> beats;
			half([&](float at, const Figure& f) {
				beats.push_back(at);
				shapes.push_back(f);
			});

			for (std::size_t i = 0; i < shapes.size(); ++i)
			{
				take.F = shapes[i];
				take.Key(beats[i] * 0.5f);
			}

			for (std::size_t i = 0; i < shapes.size(); ++i)
			{
				take.F = Mirror(shapes[i]);
				take.Key(0.5f + beats[i] * 0.5f);
			}
		}

	} // namespace

	void AddWarmUp(DrawnBook& book)
	{
		{
			// Heel to the seat, held behind; the other arm out for balance.
			Take t(Loose());
			Sides(t,
				[](auto key)
				{
					key(0.0f, Loose());
					Figure f = Loose();
					Leg(f.RightLeg, 26, 7, 92, 20);
					Arm(f.RightArm, 4, 14, 34, 0, 60);
					Arm(f.LeftArm, 20, 48, 24);
					f.Hips.z = -3.0f;
					key(0.14f, f);
					Leg(f.RightLeg, -8, 6, 128, 32);
					Arm(f.RightArm, -40, 10, 34, -10, 95);
					Arm(f.LeftArm, 30, 74, 14);
					f.Spine = { -4, 0, -4 };
					f.Head.x = 8.0f;
					key(0.30f, f);
					f.Shift.x = -0.02f;
					f.Spine.z = 2.0f;
					f.LeftArm.Raise = 62.0f;
					key(0.52f, f);
					f.Shift.x = 0.01f;
					f.Spine.z = -5.0f;
					f.LeftArm.Raise = 80.0f;
					key(0.74f, f);
					Figure g = Loose();
					Leg(g.RightLeg, 10, 7, 40, 6);
					key(0.90f, g);
				});
			book.WarmUps[0] = Round(t, 5.6f);
		}

		{
			// Knees up on the spot, arms pumping.
			Take t(Loose());
			Sides(t,
				[](auto key)
				{
					Figure f = Loose();
					f.Shift.y = 0.05f;
					f.Spine.x = 4.0f;
					Leg(f.RightLeg, 84, 5, 98, 8);
					Leg(f.LeftLeg, 0, 5, 5, 26);
					Arm(f.LeftArm, 56, 10, 92, 0, 70);
					Arm(f.RightArm, -34, 12, 84, 0, 70);
					f.Spine.y = 7.0f;
					key(0.22f, f);
					f.Shift.y = -0.06f;
					Leg(f.RightLeg, 26, 6, 44, 10);
					Leg(f.LeftLeg, 14, 6, 26, 0, 1, 6);
					Arm(f.LeftArm, 12, 12, 88, 0, 70);
					Arm(f.RightArm, 8, 12, 88, 0, 70);
					f.Spine.y = 0.0f;
					key(0.72f, f);
				});
			book.WarmUps[1] = Round(t, 0.62f);
		}

		{
			// Deep over one knee, the other leg long; bounced twice.
			Take t(Loose());
			Sides(t,
				[](auto key)
				{
					Figure f = Loose();
					f.Shift = { 0.0f, -0.10f, 0.0f };
					Leg(f.RightLeg, 22, 34, 34, 0, 1, 14);
					Leg(f.LeftLeg, 6, 34, 10, 0, 1, 10);
					Both(f, 30, 10, 40);
					f.Spine.x = 18.0f;
					key(0.0f, f);
					f.Shift = { 0.26f, -0.34f, 0.0f };
					Leg(f.RightLeg, 78, 34, 100, 0, 1, 22);
					Leg(f.LeftLeg, 4, 58, 4, 0, 1, 8);
					f.Spine = { 30, 0, -6 };
					f.Head.x = -14.0f;
					Both(f, 58, 4, 34, 10, 40);
					key(0.26f, f);
					f.Shift.y = -0.29f;
					key(0.44f, f);
					f.Shift.y = -0.37f;
					f.Spine.x = 34.0f;
					key(0.62f, f);
					f.Shift.y = -0.31f;
					key(0.78f, f);
				});
			book.WarmUps[2] = Round(t, 4.8f);
		}

		{
			// Arms round like a mill, light on the feet.
			Take t(Loose());

			for (int i = 0; i < 8; ++i)
			{
				const float a = static_cast<float>(i) / 8.0f * 2.0f * Pi;
				t.F = Loose();
				t.F.Shift.y = i % 2 == 0 ? -0.03f : 0.015f;
				t.F.Spine.x = -4.0f - 4.0f * std::cos(a);
				t.F.Head.x = 4.0f;
				// Up in front, over the top, down behind.
				Both(t.F, 28.0f * std::sin(a), 92.0f - 74.0f * std::cos(a), 6, 0, 12);
				t.Key(static_cast<float>(i) / 8.0f);
			}

			book.WarmUps[3] = Round(t, 1.25f);
		}

		{
			// Down, and up with the knees to the chest; then shakes it out.
			Take t(Loose());
			t.F.Shift.y = -0.05f;
			t.Key(0.0f);
			t.F.Shift.y = -0.30f;
			t.F.Spine.x = 28.0f;
			t.F.Head.x = -16.0f;
			Leg(t.F.LeftLeg, 58, 10, 92, 0, 1, 8);
			Leg(t.F.RightLeg, 58, 10, 92, 0, 1, 8);
			Both(t.F, -46, 14, 20);
			t.Key(0.16f);
			t.F.Shift.y = 0.16f;
			t.F.Spine.x = 2.0f;
			t.F.Head.x = 0.0f;
			Leg(t.F.LeftLeg, 4, 7, 8, 36);
			Leg(t.F.RightLeg, 4, 7, 8, 36);
			Both(t.F, 96, 14, 40);
			t.Key(0.25f);
			t.F.Shift.y = 0.42f;
			t.F.Spine.x = 18.0f;
			Leg(t.F.LeftLeg, 96, 8, 112, 16);
			Leg(t.F.RightLeg, 96, 8, 112, 16);
			Both(t.F, 70, 12, 62);
			t.Key(0.36f);
			t.F.Shift.y = 0.10f;
			t.F.Spine.x = 8.0f;
			Leg(t.F.LeftLeg, 16, 9, 22, 18);
			Leg(t.F.RightLeg, 16, 9, 22, 18);
			Both(t.F, 30, 34, 30);
			t.Key(0.47f);
			t.F.Shift.y = -0.20f;
			t.F.Spine.x = 20.0f;
			Leg(t.F.LeftLeg, 42, 10, 68, 0, 1, 8);
			Leg(t.F.RightLeg, 42, 10, 68, 0, 1, 8);
			t.Key(0.56f);
			t.F = Loose();
			t.F.Shift.y = -0.02f;
			Both(t.F, 6, 22, 30);
			t.Key(0.70f);
			t.F.Head.z = 9.0f;
			t.F.LeftArm.Raise = 30.0f;
			t.Key(0.80f);
			t.F.Head.z = -9.0f;
			t.F.LeftArm.Raise = 18.0f;
			t.F.RightArm.Raise = 30.0f;
			t.Key(0.90f);
			book.WarmUps[4] = Round(t, 2.5f);
		}

		{
			// Heels to the seat on the spot, hands behind the back.
			Take t(Loose());
			Sides(t,
				[](auto key)
				{
					Figure f = Loose();
					f.Shift.y = 0.03f;
					f.Spine.x = 9.0f;
					f.Head.x = -5.0f;
					Leg(f.RightLeg, 2, 5, 116, 34);
					Leg(f.LeftLeg, 2, 5, 6, 24);
					Both(f, -30, 14, 48, -30, 20);
					key(0.24f, f);
					f.Shift.y = -0.05f;
					Leg(f.RightLeg, 6, 6, 46, 12);
					Leg(f.LeftLeg, 12, 6, 24, 0, 1, 6);
					key(0.74f, f);
				});
			book.WarmUps[5] = Round(t, 0.58f);
		}

		{
			// Feet apart, down to one boot, up, down to the other.
			Take t(Loose());
			Sides(t,
				[](auto key)
				{
					Figure f = Loose();
					Leg(f.LeftLeg, 2, 24, 4, 0, 1, 10);
					Leg(f.RightLeg, 2, 24, 4, 0, 1, 10);
					f.Shift.y = -0.07f;
					Both(f, 4, 86, 8);
					key(0.0f, f);
					f.Turn.y = 10.0f;
					f.Shift.z = -0.12f;
					f.Hips.y = 26.0f;
					f.Spine = { 46, -26, 0 };
					f.Chest = { 16, -14, 0 };
					f.Head.x = 6.0f;
					Leg(f.LeftLeg, 32, 24, 6, 0, 1, 10);
					Leg(f.RightLeg, 32, 24, 6, 0, 1, 10);
					Arm(f.LeftArm, 74, 4, 6, 0, 20);
					Arm(f.RightArm, -34, 62, 8, 0, 20);
					key(0.34f, f);
					f.Spine.x = 50.0f;
					key(0.52f, f);
				});
			book.WarmUps[6] = Round(t, 3.6f);
		}
	}

} // namespace SuperStrikers::Bake
