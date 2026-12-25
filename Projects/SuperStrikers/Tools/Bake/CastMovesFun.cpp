#include "Tools/Bake/CastMoves.h"

// Eight more celebrations for anybody, each with an idea of its own.
namespace SuperStrikers::Bake
{

	namespace
	{

		void Both(Figure& f, float swing, float raise, float elbow, float twist = 0.0f, float curl = 30.0f)
		{
			Arm(f.LeftArm, swing, raise, elbow, twist, curl);
			Arm(f.RightArm, swing, raise, elbow, twist, curl);
		}

		Figure Glad()
		{
			Figure f = Easy();
			f.Mouth = 0.6f;
			f.Lids = 0.05f;
			f.Brow = -0.2f;
			f.Wings = 0.6f;
			return f;
		}

		Drawn Round(Take& take, float seconds, float blend = 0.3f)
		{
			Drawn clip = take.Done(Meets::Nothing, 0.0f, blend);
			clip.Loop = seconds;
			return clip;
		}

	} // namespace

	void AddFun(DrawnBook& book)
	{
		{
			// A hen: elbows for wings, the head going back and forth, a scratch in the dirt, and surprise at an egg.
			Take t(Glad());
			const auto hen = [&t](float flap, float neck)
			{
				t.F.Shift.y = -0.3f;
				t.F.Turn.y = 26.0f;
				t.F.Spine = { 20, 0, 0 };
				t.F.Head = { -30.0f + neck, 0, 0 };
				Both(t.F, -18, 24.0f + flap, 128, -10, 60);
				Leg(t.F.LeftLeg, 58, 14, 82, -10, 1, 16);
				Leg(t.F.RightLeg, 58, 14, 82, -10, 1, 16);
				t.F.Mouth = flap > 20.0f ? 0.8f : 0.1f;
			};
			hen(0, 0);
			t.Key(0.0f);
			hen(48, 20);
			t.Key(0.07f);
			hen(0, 0);
			t.Key(0.14f);
			hen(48, 20);
			t.Key(0.21f);
			hen(0, 0);
			t.Key(0.28f);
			hen(10, 10);
			Leg(t.F.RightLeg, 30, 12, 96, 20);
			t.Key(0.36f);
			Leg(t.F.RightLeg, 70, 12, 60, 30);
			t.Key(0.42f);
			Leg(t.F.RightLeg, 26, 12, 96, 20);
			t.Key(0.48f);
			hen(0, 0);
			t.Key(0.56f);
			// Something is coming.
			t.F.Shift.y = -0.46f;
			t.F.Turn.y = 20.0f;
			Leg(t.F.LeftLeg, 78, 18, 112, -14, 1, 18);
			Leg(t.F.RightLeg, 78, 18, 112, -14, 1, 18);
			t.F.Lids = 0.9f;
			t.F.Brow = 0.8f;
			t.Key(0.66f);
			t.F.Turn.z = 4.0f;
			t.Key(0.7f);
			t.F.Turn.z = -4.0f;
			t.Key(0.74f);
			t.F.Turn = { 0, 34, 0 };
			t.F.Shift.y = -0.14f;
			t.F.Spine = { 40, 0, 0 };
			t.F.Head = { 40, 0, 0 };
			Leg(t.F.LeftLeg, 50, 20, 40, -10, 1, 16);
			Leg(t.F.RightLeg, 50, 20, 40, -10, 1, 16);
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.F.Mouth = 1.0f;
			t.Key(0.84f);
			t.Key(0.92f);
			book.Parties[6] = Round(t, 4.8f);
		}

		{
			// Sits down in the grass and rows home.
			Take t(Glad());
			const auto pull = [&t](float at, float back)
			{
				t.F.Shift = { 0, -0.86f, 0.1f * (1.0f - back) };
				t.F.Turn = { 0, Mix(14.0f, -34.0f, back), 0 };
				t.F.Spine = { Mix(24.0f, 0.0f, back), 0, 0 };
				t.F.Head = { Mix(-20.0f, 10.0f, back), 0, 0 };
				Both(t.F, Mix(86.0f, 20.0f, back), Mix(10.0f, 30.0f, back), Mix(10.0f, 112.0f, back), 0, 100);
				Leg(t.F.LeftLeg, Mix(112.0f, 62.0f, back), 10, Mix(92.0f, 14.0f, back), -10);
				Leg(t.F.RightLeg, Mix(112.0f, 62.0f, back), 10, Mix(92.0f, 14.0f, back), -10);
				t.F.Mouth = Mix(0.2f, 0.8f, back);
				t.Key(at);
			};
			pull(0.0f, 0.0f);
			pull(0.42f, 1.0f);
			pull(0.55f, 0.94f);
			book.Parties[7] = Round(t, 1.25f);
			book.Parties[7].Lies = true;
		}

		{
			// The mower will not start: pulls the cord, again, again; then off across the lawn behind it, shaking.
			Take t(Glad());
			const auto reach = [&t]
			{
				t.F = Glad();
				t.F.Shift.y = -0.22f;
				t.F.Turn = { -10, 20, 0 };
				t.F.Spine = { 36, 12, 0 };
				t.F.Head = { 0, 0, 0 };
				Arm(t.F.RightArm, 72, 2, 8, 0, 100);
				Arm(t.F.LeftArm, 60, 20, 30, 0, 90);
				Leg(t.F.LeftLeg, 62, 10, 60, -10, 1);
				Leg(t.F.RightLeg, 12, 12, 40, 0, 1);
				t.F.Mouth = 0.1f;
			};
			const auto yank = [&t]
			{
				t.F.Turn = { -26, -4, 0 };
				t.F.Spine = { 8, -34, 0 };
				t.F.Head = { 10, 24, 0 };
				Arm(t.F.RightArm, -46, 50, 100, 0, 100);
				t.F.Mouth = 0.7f;
				t.F.Brow = 0.7f;
			};
			reach();
			t.Key(0.0f);
			yank();
			t.Key(0.06f);
			reach();
			t.Key(0.14f);
			yank();
			t.Key(0.2f);
			reach();
			t.F.Brow = 1.0f;
			t.Key(0.29f);
			yank();
			t.F.Mouth = 1.0f;
			t.Key(0.35f);

			for (int i = 0; i < 10; ++i)
			{
				const float side = i % 2 == 0 ? 1.0f : -1.0f;
				t.F = Glad();
				t.F.Shift.y = i % 2 == 0 ? -0.1f : -0.07f;
				t.F.Turn = { 20.0f * (static_cast<float>(i) - 4.5f) / 4.5f, 12, 1.5f * side };
				t.F.Spine = { 10, 0, 0 };
				t.F.Head = { -10, 0, 4.0f * side };
				Both(t.F, 56.0f + 3.0f * side, 12, 38, 0, 100);
				Leg(t.F.LeftLeg, 20.0f + 14.0f * side, 6, side > 0.0f ? 46.0f : 20.0f, -8, side > 0.0f ? 0.0f : 1.0f);
				Leg(t.F.RightLeg, 20.0f - 14.0f * side, 6, side > 0.0f ? 20.0f : 46.0f, -8, side > 0.0f ? 1.0f : 0.0f);
				t.F.Mouth = side > 0.0f ? 0.9f : 0.6f;
				t.Key(0.44f + 0.05f * static_cast<float>(i));
			}

			book.Parties[8] = Round(t, 5.2f);
		}

		{
			// So easy it can be done asleep: curls up on the side, snores, is startled, goes back to sleep.
			Take t(Glad());
			t.F.Turn = { 0, 0, 88 };
			t.F.Shift.y = -0.9f;
			t.F.Spine = { 22, 0, 0 };
			t.F.Head = { 14, 0, 0 };
			Arm(t.F.RightArm, 78, 10, 138, 10, 5);
			Arm(t.F.LeftArm, 70, -4, 128, 20, 5);
			Leg(t.F.LeftLeg, 56, 2, 82, 20);
			Leg(t.F.RightLeg, 44, 2, 70, 20);
			t.F.Lids = 1.0f;
			t.F.Mouth = 0.0f;
			t.Key(0.0f);
			t.F.Mouth = 0.9f;
			t.F.Chest.x = -8.0f;
			t.Key(0.15f);
			t.F.Mouth = 0.0f;
			t.F.Chest.x = 4.0f;
			t.Key(0.3f);
			t.F.Mouth = 0.9f;
			t.F.Chest.x = -8.0f;
			t.Key(0.45f);
			t.F.Mouth = 0.1f;
			t.F.Chest.x = 0.0f;
			t.Key(0.58f);
			// What? Where? Who scored?
			t.F.Turn.z = 46.0f;
			t.F.Spine = { 10, 0, -26 };
			t.F.Head = { -8, 30, -10 };
			Arm(t.F.RightArm, 20, 50, 60, 0, 0);
			Arm(t.F.LeftArm, 60, 40, 90, 0, 5);
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.F.Mouth = 0.7f;
			t.Key(0.64f);
			t.F.Head = { -8, -34, -10 };
			t.Key(0.74f);
			t.F.Lids = 0.6f;
			t.F.Brow = 0.0f;
			t.F.Mouth = 0.2f;
			t.F.Head = { 0, 0, 0 };
			t.Key(0.84f);
			book.Parties[9] = Round(t, 5.6f);
			book.Parties[9].Lies = true;
		}

		{
			// The worm: a wave from the chin to the toes.
			Take t(Glad());
			const auto wave = [&t](float at, float pitch, float spine, float hip, float knee, float arms)
			{
				t.F.Turn = { 0, 88.0f + pitch, 0 };
				t.F.Shift = { 0, -0.8f, 0 };
				t.F.Spine = { spine, 0, 0 };
				t.F.Chest = { spine * 0.7f, 0, 0 };
				t.F.Head = { -26.0f - spine * 0.5f, 0, 0 };
				Both(t.F, 78, 30, arms, 0, 0);
				Leg(t.F.LeftLeg, hip, 5, knee, 40);
				Leg(t.F.RightLeg, hip, 5, knee, 40);
				t.Key(at);
			};
			wave(0.0f, -22, -30, -14, 10, 20);
			wave(0.25f, 0, 4, 8, 4, 96);
			wave(0.5f, 20, 22, 26, 24, 100);
			wave(0.75f, 2, -14, -16, 60, 60);
			book.Parties[10] = Round(t, 0.95f);
			book.Parties[10].Lies = true;
		}

		{
			// A countdown, a shudder, lift off; at the top somebody looks down and thinks better of it.
			Take t(Glad());
			const auto pad = [&t](float shake)
			{
				t.F = Glad();
				t.F.Shift.y = -0.3f;
				t.F.Turn = { 0, 0, shake };
				t.F.Head = { -18, 0, 0 };
				Both(t.F, 176, 6, 34, -10, 5);
				Leg(t.F.LeftLeg, 44, 5, 72, -20, 1);
				Leg(t.F.RightLeg, 44, 5, 72, -20, 1);
				t.F.Mouth = 0.2f;
				t.F.Brow = 0.6f;
			};
			pad(0);
			t.Key(0.0f);

			for (int i = 0; i < 8; ++i)
			{
				pad(i % 2 == 0 ? 3.0f : -3.0f);
				t.F.Shift.y = -0.3f - 0.015f * static_cast<float>(i);
				t.F.Mouth = i % 4 < 2 ? 0.7f : 0.2f;
				t.Key(0.06f + 0.05f * static_cast<float>(i));
			}

			t.F = Glad();
			t.F.Shift.y = 0.55f;
			t.F.Head = { -26, 0, 0 };
			Both(t.F, 178, 2, 4, 0, 0);
			Leg(t.F.LeftLeg, -4, 1, 4, 50);
			Leg(t.F.RightLeg, -4, 1, 4, 50);
			t.F.Mouth = 1.0f;
			t.Key(0.54f);
			t.F.Shift.y = 0.5f;
			t.F.Spine = { 20, 0, 0 };
			t.F.Head = { 36, 0, 0 };
			Both(t.F, 20, 84, 20, 0, 0);
			Leg(t.F.LeftLeg, 40, 14, 60, 20);
			Leg(t.F.RightLeg, 4, 14, 60, 20);
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.Key(0.62f);
			t.F.Shift.y = -0.42f;
			t.F.Spine = { 34, 0, 0 };
			t.F.Head = { -10, 0, 0 };
			Both(t.F, 40, 60, 20, 0, 0);
			Leg(t.F.LeftLeg, 78, 16, 108, -20, 1, 14);
			Leg(t.F.RightLeg, 78, 16, 108, -20, 1, 14);
			t.F.Mouth = 0.4f;
			t.Key(0.74f);
			t.F = Glad();
			Both(t.F, 20, 92, 10, 0, 0);
			t.F.Mouth = 1.0f;
			t.Key(0.86f);
			book.Parties[11] = Round(t, 4.0f);
		}

		{
			// A bar with the whole stand on it: chalk, the grip, up to the chest, wobbling overhead, dropped on a toe.
			Take t(Glad());
			Both(t.F, 58, 4, 96, 30, 10);
			t.F.Head.x = 10.0f;
			t.Key(0.0f);
			Both(t.F, 58, 10, 96, 10, 10);
			t.Key(0.05f);
			t.F.Shift.y = -0.46f;
			t.F.Turn.y = 28.0f;
			t.F.Spine = { 22, 0, 0 };
			t.F.Head = { -34, 0, 0 };
			Both(t.F, 66, 26, 4, 0, 100);
			Leg(t.F.LeftLeg, 84, 16, 112, -20, 1, 16);
			Leg(t.F.RightLeg, 84, 16, 112, -20, 1, 16);
			t.F.Brow = 1.0f;
			t.F.Mouth = 0.3f;
			t.Key(0.18f);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.8f;
			t.Key(0.26f);
			t.F.Shift.y = -0.24f;
			t.F.Turn.y = 0.0f;
			t.F.Spine = { -6, 0, 0 };
			t.F.Head = { -14, 0, 0 };
			Both(t.F, 52, 24, 138, 0, 100);
			Leg(t.F.LeftLeg, 38, 12, 60, -20, 1, 12);
			Leg(t.F.RightLeg, 38, 12, 60, -20, 1, 12);
			t.Key(0.36f);
			t.Key(0.42f);

			for (int i = 0; i < 4; ++i)
			{
				const float side = i % 2 == 0 ? 1.0f : -1.0f;
				t.F.Shift = { 0.06f * side, -0.04f, 0 };
				t.F.Turn.z = 4.0f * side;
				t.F.Spine = { -4, 0, -8.0f * side };
				t.F.Head = { -10, 0, 0 };
				Both(t.F, 176, 26, 6, 0, 100);
				Leg(t.F.LeftLeg, 12, 14, 18, -8, 1, 12);
				Leg(t.F.RightLeg, 12, 14, 18, -8, 1, 12);
				t.F.Mouth = 0.8f;
				t.Key(0.51f + 0.05f * static_cast<float>(i));
			}

			t.F = Glad();
			t.F.Spine.x = 20.0f;
			Both(t.F, 60, 30, 10, 0, 0);
			t.Key(0.74f);
			// The toe.
			t.F.Turn.y = 4.0f;
			t.F.Spine.x = 26.0f;
			t.F.Head = { -28, 0, 0 };
			Leg(t.F.RightLeg, 84, 14, 122, 10);
			Leg(t.F.LeftLeg, 12, 2, 26, -14, 1);
			Both(t.F, 58, 2, 56, 22, 80);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.9f;
			t.F.Brow = -1.0f;
			t.Key(0.82f);
			t.F.Shift.y = -0.1f;
			t.F.Turn.z = 5.0f;
			t.Key(0.88f);
			book.Parties[12] = Round(t, 5.6f);
		}

		{
			// The boot rings. It is for the goalkeeper of the others: hands it over, and hangs up on them.
			Take t(Glad());
			t.F.Turn.y = -2.0f;
			t.F.Head = { 24, -14, 0 };
			t.F.Lids = 0.0f;
			Leg(t.F.RightLeg, 40, 10, 40, 0);
			t.Key(0.0f);
			t.F.RightLeg.Point = 26.0f;
			t.Key(0.04f);
			t.F.RightLeg.Point = -14.0f;
			t.Key(0.08f);
			t.F.RightLeg.Point = 26.0f;
			t.Key(0.12f);
			t.F.Spine = { 34, -16, 0 };
			Leg(t.F.RightLeg, 82, 24, 120, 10);
			Arm(t.F.RightArm, 58, 8, 44, 10, 90);
			Arm(t.F.LeftArm, 10, 74, 20, 0, 10);
			t.Key(0.22f);
			// Hello?
			t.F = Glad();
			t.F.Hips.z = 5.0f;
			t.F.Head = { 0, 0, 16 };
			Arm(t.F.RightArm, 60, 34, 136, 10, 70);
			Arm(t.F.LeftArm, -14, 40, 92, 58, 60);
			t.F.Mouth = 0.8f;
			t.Key(0.36f);
			t.F.Mouth = 0.1f;
			t.F.Head = { 8, 0, 16 };
			t.Key(0.43f);
			t.F.Mouth = 0.9f;
			t.F.Head = { -4, 6, 16 };
			t.Key(0.5f);
			t.F.Mouth = 0.2f;
			t.Key(0.56f);
			// For you.
			t.F.Head = { 0, 20, 0 };
			t.F.Spine = { 8, 16, 0 };
			t.F.Hips.z = 0.0f;
			Arm(t.F.RightArm, 88, 6, 6, 0, 80);
			t.F.Mouth = 0.5f;
			t.Key(0.66f);
			t.Key(0.74f);
			t.F.Spine = { 14, -6, 0 };
			t.F.Head = { 14, 0, 0 };
			Arm(t.F.RightArm, 34, 10, 16, 0, 100);
			t.F.Mouth = 1.0f;
			t.F.Brow = 0.8f;
			t.Key(0.81f);
			t.F.Head = { -16, 0, 0 };
			t.F.Spine = { -8, 0, 0 };
			Both(t.F, -12, 50, 60, 0, 0);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 80.0f;
			t.Key(0.91f);
			book.Parties[13] = Round(t, 6.0f);
		}
	}

} // namespace SuperStrikers::Bake
