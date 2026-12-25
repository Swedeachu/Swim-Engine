#include "Tools/Bake/CastMoves.h"

// Losing it: tantrums, arguments with the referee, and injuries that are none.
namespace SuperStrikers::Bake
{

	namespace
	{

		void Both(Figure& f, float swing, float raise, float elbow, float twist = 0.0f, float curl = 30.0f)
		{
			Arm(f.LeftArm, swing, raise, elbow, twist, curl);
			Arm(f.RightArm, swing, raise, elbow, twist, curl);
		}

		Figure Cross()
		{
			Figure f = Easy();
			f.Shift.y = -0.05f;
			f.Spine.x = 10.0f;
			f.Brow = 1.0f;
			f.Mouth = 0.3f;
			f.Lids = 0.15f;
			Leg(f.LeftLeg, 8, 9, 16, -8, 1, 8);
			Leg(f.RightLeg, 8, 9, 16, -8, 1, 8);
			return f;
		}

		Drawn Round(Take& take, float seconds, float gaze = 0.0f, float blend = 0.3f)
		{
			Drawn clip = take.Done(Meets::Nothing, gaze, blend);
			clip.Loop = seconds;
			return clip;
		}

	} // namespace

	void AddTemper(DrawnBook& book)
	{
		{
			// Stamping on the spot, left right left right, fists going the other way; then a howl.
			Take t(Cross());
			const auto stamp = [&t](float at, bool right)
			{
				LegPose& up = right ? t.F.RightLeg : t.F.LeftLeg;
				t.F = Cross();
				Leg(up, 74, 10, 96, 0);
				t.F.Spine = { 14, right ? 8.0f : -8.0f, 0 };
				t.F.Head = { 10, 0, right ? 6.0f : -6.0f };
				Arm(t.F.LeftArm, right ? 50.0f : -30.0f, 24, 96, 0, 100);
				Arm(t.F.RightArm, right ? -30.0f : 50.0f, 24, 96, 0, 100);
				t.F.Mouth = 0.6f;
				t.Key(at);
				t.F.Shift.y = -0.1f;
				Leg(up, 14, 9, 26, -12, 1, 8);
				t.F.Mouth = 0.3f;
				t.Key(at + 0.07f);
			};
			stamp(0.0f, true);
			stamp(0.14f, false);
			stamp(0.28f, true);
			stamp(0.42f, false);
			t.F = Cross();
			Both(t.F, -30, 30, 60, 0, 100);
			t.F.Shift.y = -0.16f;
			t.Key(0.6f);
			t.F.Shift.y = -0.02f;
			t.F.Spine = { -18, 0, 0 };
			t.F.Chest = { -12, 0, 0 };
			t.F.Head = { -34, 0, 0 };
			Both(t.F, -20, 40, 40, 0, 100);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.9f;
			t.Key(0.7f);
			t.F.Head = { -34, 0, 7 };
			t.Key(0.78f);
			t.F.Head = { -34, 0, -7 };
			t.Key(0.86f);
			book.Rages[1] = Round(t, 3.6f);
		}

		{
			// Tears off a boot that will not come, hopping, and hurls it into the stand.
			Take t(Cross());
			t.F.Spine = { 34, -10, 0 };
			t.F.Head = { 16, 0, 0 };
			Leg(t.F.RightLeg, 74, 26, 118, 0);
			Arm(t.F.RightArm, 62, 10, 34, 10, 90);
			Arm(t.F.LeftArm, 66, -6, 40, 10, 90);
			t.Key(0.0f);
			t.F.Shift.y = 0.05f;
			t.F.Turn = { 8, 0, 6 };
			t.F.LeftLeg.Stand = 0.0f;
			t.Key(0.08f);
			t.F.Shift.y = -0.1f;
			t.F.Turn = { 14, 0, -4 };
			t.F.LeftLeg.Stand = 1.0f;
			t.F.RightArm.Elbow = 60.0f;
			t.Key(0.16f);
			t.F.Shift.y = 0.05f;
			t.F.Turn = { 6, 0, 8 };
			t.F.LeftLeg.Stand = 0.0f;
			t.F.RightArm.Elbow = 34.0f;
			t.Key(0.24f);
			t.F.Shift.y = -0.1f;
			t.F.LeftLeg.Stand = 1.0f;
			t.F.Mouth = 0.8f;
			t.Key(0.32f);
			// Got it.
			t.F = Cross();
			t.F.Spine = { -8, -24, 0 };
			t.F.Hips.x = -20.0f;
			t.F.Head = { 0, 30, 0 };
			Arm(t.F.RightArm, 40, 92, 96, -60, 100);
			Arm(t.F.LeftArm, 84, 20, 12, 0, 10);
			Leg(t.F.LeftLeg, 40, 6, 20, 0);
			t.Key(0.46f);
			t.F.Spine = { 28, 22, 0 };
			t.F.Hips.x = 18.0f;
			t.F.Head = { -20, -10, 0 };
			Arm(t.F.RightArm, 92, 10, 8, 0, 0);
			Arm(t.F.LeftArm, -40, 40, 40, 0, 60);
			Leg(t.F.LeftLeg, 22, 6, 28, -10, 1);
			Leg(t.F.RightLeg, -24, 6, 30, 24, 0.5f);
			t.F.Mouth = 1.0f;
			t.Key(0.54f);
			// Gone. And now with one sock in the wet grass.
			t.F = Cross();
			t.F.Head = { -12, 0, 0 };
			Both(t.F, -14, 40, 92, 58, 60);
			t.F.Mouth = 0.1f;
			t.Key(0.7f);
			t.F.Head = { 34, 0, 0 };
			t.F.Brow = -0.7f;
			Leg(t.F.RightLeg, 34, 6, 30, -20);
			t.Key(0.8f);
			t.F.RightLeg.Point = 24.0f;
			t.Key(0.86f);
			t.F.RightLeg.Point = -20.0f;
			t.Key(0.92f);
			book.Rages[2] = Round(t, 5.4f);
		}

		{
			// Kicks the turf. The turf wins: hops round holding the foot.
			Take t(Cross());
			t.F.Hips.x = -18.0f;
			Leg(t.F.RightLeg, -44, 8, 84, 10);
			Arm(t.F.LeftArm, 50, 50, 30, 0, 100);
			Arm(t.F.RightArm, -40, 40, 40, 0, 100);
			t.Key(0.0f);
			t.F.Hips.x = 14.0f;
			t.F.Spine.x = 20.0f;
			t.F.Head.x = 24.0f;
			Leg(t.F.RightLeg, 16, 6, 14, 34);
			Arm(t.F.LeftArm, -10, 50, 40, 0, 100);
			Arm(t.F.RightArm, 0, 50, 40, 0, 100);
			t.F.Mouth = 0.4f;
			t.Key(0.07f);
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.F.Mouth = 0.1f;
			t.F.Head = { 0, 0, 0 };
			t.Key(0.16f);
			const auto hop = [&t](float at, float yaw, float roll)
			{
				t.F = Cross();
				t.F.Turn = { yaw, 6, roll };
				t.F.Spine = { 24, 0, 0 };
				t.F.Head = { -34, 0, roll };
				Leg(t.F.RightLeg, 84, 16, 124, 10);
				Leg(t.F.LeftLeg, 14, 2, 34, -14, 1);
				Arm(t.F.RightArm, 56, 4, 56, 20, 80);
				Arm(t.F.LeftArm, 58, 0, 52, 24, 80);
				t.F.Shift.y = -0.12f;
				t.F.Brow = -1.0f;
				t.F.Mouth = 1.0f;
				t.F.Lids = 0.9f;
				t.Key(at);
				t.F.Shift.y = 0.08f;
				Leg(t.F.LeftLeg, 6, 2, 12, 30);
				t.F.Mouth = 0.6f;
				t.Key(at + 0.05f);
			};
			hop(0.27f, 10, 6);
			hop(0.37f, 45, -6);
			hop(0.47f, 80, 7);
			hop(0.57f, 40, -6);
			hop(0.67f, 5, 6);
			t.F = Cross();
			t.F.Spine.x = 24.0f;
			t.F.Head.x = 26.0f;
			t.F.Brow = 0.8f;
			Leg(t.F.RightLeg, 26, 8, 20, -20);
			t.Key(0.84f);
			book.Rages[3] = Round(t, 4.6f);
		}

		{
			// Down on the knees, forehead into the grass, both fists beating it.
			Take t(Cross());
			t.F.Turn = { 0, 62, 0 };
			t.F.Shift = { 0, -0.6f, 0 };
			t.F.Spine = { 38, 0, 0 };
			t.F.Chest = { 18, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			Leg(t.F.LeftLeg, 118, 12, 134, 40);
			Leg(t.F.RightLeg, 118, 12, 134, 40);
			Both(t.F, 150, 24, 40, 0, 100);
			t.F.Lids = 0.9f;
			t.F.Mouth = 0.7f;
			t.Key(0.0f);
			t.F.RightArm.Swing = 196.0f;
			t.F.RightArm.Elbow = 70.0f;
			t.Key(0.1f);
			t.F.RightArm.Swing = 144.0f;
			t.F.RightArm.Elbow = 34.0f;
			t.F.LeftArm.Swing = 196.0f;
			t.F.LeftArm.Elbow = 70.0f;
			t.Key(0.18f);
			t.F.LeftArm.Swing = 144.0f;
			t.F.LeftArm.Elbow = 34.0f;
			t.F.RightArm.Swing = 196.0f;
			t.F.RightArm.Elbow = 70.0f;
			t.Key(0.26f);
			t.F.RightArm.Swing = 144.0f;
			t.F.RightArm.Elbow = 34.0f;
			t.F.Head = { 24, 16, 0 };
			t.Key(0.34f);
			// Up for air, a look at the sky, and back into it.
			t.F.Turn = { 0, 16, 0 };
			t.F.Shift.y = -0.52f;
			t.F.Spine = { -6, 0, 0 };
			t.F.Chest = { -8, 0, 0 };
			t.F.Head = { -34, 0, 0 };
			Leg(t.F.LeftLeg, 38, 14, 124, 50);
			Leg(t.F.RightLeg, 38, 14, 124, 50);
			Both(t.F, 30, 50, 60, 0, 10);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 80.0f;
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.2f;
			t.F.Brow = -0.6f;
			t.Key(0.56f);
			t.F.Head = { -34, 0, 8 };
			t.Key(0.76f);
			book.Rages[4] = Round(t, 4.0f);
			book.Rages[4].Lies = true;
		}

		{
			// A long word with the sky: a fist, a finger, and wide open arms. No answer.
			Take t(Cross());
			t.F.Spine = { -12, 0, 0 };
			t.F.Chest = { -8, 0, 0 };
			t.F.Head = { -32, 0, 0 };
			Arm(t.F.RightArm, 164, 12, 40, 0, 100);
			Arm(t.F.LeftArm, -20, 24, 70, 0, 100);
			t.F.Mouth = 0.8f;
			t.Key(0.0f);

			for (int i = 0; i < 3; ++i)
			{
				t.F.RightArm.Elbow = 76.0f;
				t.F.Mouth = 0.2f;
				t.Key(0.05f + 0.1f * static_cast<float>(i));
				t.F.RightArm.Elbow = 26.0f;
				t.F.Mouth = 0.9f;
				t.Key(0.10f + 0.1f * static_cast<float>(i));
			}

			Both(t.F, 76, 56, 30, 0, 0);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 90.0f;
			t.F.Shift.y = -0.1f;
			t.F.Mouth = 1.0f;
			t.F.Brow = -0.4f;
			t.Key(0.5f);
			t.F.Head = { -30, 0, 9 };
			t.F.Mouth = 0.3f;
			t.Key(0.62f);
			// Struck by a drop of rain, or worse.
			t.F.Head = { 12, 0, 0 };
			t.F.Spine = { 12, 0, 0 };
			t.F.Lids = 1.0f;
			Both(t.F, 10, 20, 60, 0, 40);
			Arm(t.F.RightArm, 66, 14, 128, 24, 20);
			t.Key(0.76f);
			t.F.RightArm.Elbow = 118.0f;
			t.F.Lids = 0.4f;
			t.F.Brow = 1.0f;
			t.Key(0.88f);
			book.Rages[5] = Round(t, 5.0f);
		}

		{
			// It was him. No, him! Points right, points left, and slaps his own brow.
			Take t(Cross());
			t.F.Turn.x = -24.0f;
			t.F.Spine = { 14, -14, 0 };
			t.F.Head = { 0, -20, 0 };
			Arm(t.F.RightArm, 88, 34, 6, 0, 45);
			Arm(t.F.LeftArm, -14, 40, 92, 58, 60);
			t.F.Mouth = 1.0f;
			t.Key(0.0f);
			t.F.RightArm.Elbow = 40.0f;
			t.F.Mouth = 0.2f;
			t.Key(0.08f);
			t.F.RightArm.Elbow = 4.0f;
			t.F.Mouth = 1.0f;
			t.Key(0.14f);
			t.Key(0.24f);
			t.F.Turn.x = 28.0f;
			t.F.Spine = { 14, 14, 0 };
			t.F.Head = { 0, 20, 0 };
			Arm(t.F.LeftArm, 88, 34, 6, 0, 45);
			Arm(t.F.RightArm, -14, 40, 92, 58, 60);
			t.Key(0.36f);
			t.F.LeftArm.Elbow = 40.0f;
			t.F.Mouth = 0.2f;
			t.Key(0.43f);
			t.F.LeftArm.Elbow = 4.0f;
			t.F.Mouth = 1.0f;
			t.Key(0.49f);
			t.Key(0.56f);
			t.F = Cross();
			t.F.Spine.x = 20.0f;
			t.F.Head.x = 24.0f;
			Arm(t.F.RightArm, 92, 10, 130, 26, 5);
			Arm(t.F.LeftArm, 0, 10, 20, 0, 20);
			t.F.Lids = 1.0f;
			t.F.Mouth = 0.1f;
			t.Key(0.68f);
			t.F.Head = { 26, 10, 0 };
			t.Key(0.76f);
			t.F.Head = { 26, -10, 0 };
			t.Key(0.84f);
			book.Rages[6] = Round(t, 4.4f);
		}

		{
			// Rips at the shirt. It is a good shirt: he goes red, bends double, gives up.
			Take t(Cross());
			Both(t.F, 44, 4, 112, 46, 100);
			t.F.Spine = { 12, 0, 0 };
			t.Key(0.0f);
			Both(t.F, 34, 40, 104, 10, 100);
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { -16, 0, 0 };
			t.F.Mouth = 0.9f;
			t.F.Lids = 0.7f;
			t.Key(0.12f);
			t.F.Head = { -16, 0, 8 };
			t.F.Turn.z = 3.0f;
			t.Key(0.18f);
			t.F.Head = { -16, 0, -8 };
			t.F.Turn.z = -3.0f;
			t.Key(0.24f);
			t.F.Head = { -16, 0, 8 };
			t.F.Turn.z = 3.0f;
			t.Key(0.3f);
			t.F = Cross();
			t.F.Shift.y = -0.2f;
			t.F.Spine = { 46, 0, 0 };
			t.F.Chest = { 14, 0, 0 };
			t.F.Head = { 10, 0, 0 };
			Both(t.F, 58, 10, 96, 40, 100);
			Leg(t.F.LeftLeg, 40, 12, 60, -14, 1, 12);
			Leg(t.F.RightLeg, 40, 12, 60, -14, 1, 12);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.9f;
			t.Key(0.46f);
			t.F.Head.x = 0.0f;
			t.Key(0.56f);
			t.F.Head.x = 26.0f;
			Both(t.F, 54, 6, 10, 0, 5);
			t.F.Mouth = 0.6f;
			t.F.Brow = -0.6f;
			t.Key(0.7f);
			t.F.Spine.x = 42.0f;
			t.Key(0.84f);
			book.Rages[7] = Round(t, 4.8f);
		}

		// --- At the referee ---------------------------------------------------------------------------
		{
			// On both knees, hands folded: anything but that.
			Take t(Cross());
			t.F.Shift = { 0, -0.52f, 0 };
			t.F.Turn = { 0, 8, 0 };
			t.F.Spine = { 4, 0, 0 };
			t.F.Head = { -26, 0, 6 };
			Leg(t.F.LeftLeg, 10, 10, 104, 50);
			Leg(t.F.RightLeg, 10, 10, 104, 50);
			Both(t.F, 62, 0, 96, 42, 10);
			t.F.Brow = -1.0f;
			t.F.Mouth = 0.7f;
			t.F.Lids = 0.05f;
			t.Key(0.0f);
			t.F.LeftArm.Swing = t.F.RightArm.Swing = 48.0f;
			t.F.Mouth = 0.2f;
			t.F.Head = { -24, 0, -2 };
			t.Key(0.24f);
			t.F.LeftArm.Swing = t.F.RightArm.Swing = 66.0f;
			t.F.Mouth = 0.8f;
			t.F.Head = { -28, 0, -7 };
			t.Key(0.5f);
			t.F.LeftArm.Swing = t.F.RightArm.Swing = 48.0f;
			t.F.Mouth = 0.2f;
			t.F.Head = { -24, 0, 2 };
			t.Key(0.74f);
			book.Protests[1] = Round(t, 1.1f, 0.0f, 0.25f);
			book.Protests[1].Lies = true;
		}

		{
			// Glasses made of fingers, leaning right in.
			Take t(Cross());
			t.F.Turn.y = 10.0f;
			t.F.Shift.z = 0.06f;
			t.F.Spine = { 18, 0, 0 };
			t.F.Head = { -16, 0, 0 };
			Both(t.F, 92, 26, 128, 34, 60);
			t.F.Lids = 0.0f;
			t.F.Mouth = 0.7f;
			t.Key(0.0f);
			t.F.Head = { -16, 16, 6 };
			t.F.Mouth = 0.2f;
			t.Key(0.22f);
			t.F.Head = { -16, -16, -6 };
			t.F.Mouth = 0.7f;
			t.Key(0.46f);
			// And there, that is where it was.
			t.F.Head = { -4, -10, 0 };
			Arm(t.F.RightArm, 58, 30, 6, 0, 45);
			Arm(t.F.LeftArm, 30, 40, 80, 0, 5);
			t.F.Mouth = 1.0f;
			t.Key(0.64f);
			t.F.RightArm.Swing = 74.0f;
			t.F.Mouth = 0.4f;
			t.Key(0.74f);
			t.F.RightArm.Swing = 56.0f;
			t.F.Mouth = 1.0f;
			t.Key(0.84f);
			book.Protests[2] = Round(t, 2.4f, 0.0f, 0.2f);
		}

		{
			// Counts on the fingers how often it was done to him.
			Take t(Cross());
			t.F.Spine = { 12, 8, 0 };
			t.F.Head = { 12, 10, 0 };
			Arm(t.F.LeftArm, 52, 6, 84, 20, 0);
			t.F.LeftArm.Roll = 90.0f;
			Arm(t.F.RightArm, 58, 4, 70, 40, 50);
			t.F.Mouth = 0.6f;
			t.Key(0.0f);

			for (int i = 0; i < 3; ++i)
			{
				const float from = 0.17f * static_cast<float>(i);
				t.F.RightArm.Elbow = 92.0f;
				t.F.Head = { -8, 0, 0 };
				t.F.Mouth = 0.2f;
				t.Key(from + 0.085f);
				t.F.RightArm.Elbow = 70.0f;
				t.F.Head = { 12, 10, 0 };
				t.F.Mouth = 0.8f;
				t.F.LeftArm.Curl = 25.0f * static_cast<float>(i + 1);
				t.Key(from + 0.17f);
			}

			Both(t.F, 40, 62, 40, 0, 0);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 80.0f;
			t.F.LeftArm.Shrug = t.F.RightArm.Shrug = 12.0f;
			t.F.Head = { -14, 0, 8 };
			t.F.Mouth = 1.0f;
			t.Key(0.7f);
			t.F.Head = { -14, 0, -8 };
			t.F.Mouth = 0.4f;
			t.Key(0.84f);
			book.Protests[3] = Round(t, 2.6f, 0.0f, 0.2f);
		}

		// --- Fouled -----------------------------------------------------------------------------------
		{
			// Rolls, and rolls, and goes on rolling; a hand up for the doctor.
			Take t(Easy());
			t.F.Turn = { 0, 0, 90 };
			t.F.Shift.y = -0.9f;
			t.F.Spine = { 22, 0, 0 };
			t.F.Head = { 12, 0, 0 };
			Both(t.F, 60, 10, 110, 40, 60);
			Leg(t.F.LeftLeg, 46, 6, 76, 20);
			Leg(t.F.RightLeg, 40, 6, 70, 20);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.9f;
			t.F.Brow = -1.0f;
			t.Key(0.0f);
			t.F.Turn = { 0, -84, 40 };
			t.F.Mouth = 0.6f;
			t.Key(0.22f);
			t.F.Turn = { 0, -88, -44 };
			Leg(t.F.LeftLeg, 66, 6, 90, 20);
			t.F.Mouth = 1.0f;
			t.Key(0.46f);
			// Is anybody looking?
			t.F.Turn = { 0, -84, -20 };
			t.F.Head = { 26, 20, 0 };
			t.F.Lids = 0.0f;
			t.F.Mouth = 0.1f;
			Arm(t.F.RightArm, 100, 10, 10, 0, 0);
			t.Key(0.66f);
			t.F.Head = { 26, -20, 0 };
			t.F.RightArm.Raise = 30.0f;
			t.Key(0.78f);
			book.Agonies[1] = Round(t, 1.9f, 0.0f, 0.25f);
			book.Agonies[1].Lies = true;
		}

		{
			// The end is near: flat out, an arm to the light, which sinks. A twitch.
			Take t(Easy());
			t.F.Turn = { 0, -88, 0 };
			t.F.Shift.y = -0.9f;
			t.F.Spine = { 2, 0, 0 };
			t.F.Head = { 0, 0, 0 };
			Arm(t.F.LeftArm, 4, 64, 12, 0, 5);
			Arm(t.F.RightArm, 20, 40, 14, 0, 5);
			Leg(t.F.LeftLeg, 4, 16, 6, 24);
			Leg(t.F.RightLeg, 26, 10, 50, 10);
			t.F.Mouth = 0.3f;
			t.F.Lids = 0.9f;
			t.F.Brow = -1.0f;
			t.Key(0.0f);
			t.F.Head = { 24, 0, 0 };
			t.F.Spine = { 10, 0, 0 };
			Arm(t.F.RightArm, 96, 6, 8, 0, 5);
			t.F.Mouth = 0.8f;
			t.F.Lids = 0.2f;
			t.Key(0.28f);
			t.F.RightArm.Raise = 14.0f;
			t.F.RightArm.Wrist = 30.0f;
			t.Key(0.52f);
			t.F.Head = { 0, 26, 0 };
			t.F.Spine = { 0, 0, 0 };
			Arm(t.F.RightArm, 14, 56, 8, 0, 20);
			t.F.RightArm.Wrist = 0.0f;
			Leg(t.F.RightLeg, 6, 14, 10, 24);
			t.F.Mouth = 0.6f;
			t.F.Lids = 1.0f;
			t.Key(0.72f);
			t.F.RightLeg.Knee = 22.0f;
			t.Key(0.78f);
			t.F.RightLeg.Knee = 10.0f;
			t.Key(0.83f);
			book.Agonies[2] = Round(t, 2.0f, 0.0f, 0.25f);
			book.Agonies[2].Lies = true;
		}
	}

} // namespace SuperStrikers::Bake
