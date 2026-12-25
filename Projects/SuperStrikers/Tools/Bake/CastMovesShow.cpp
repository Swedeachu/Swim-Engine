#include "Tools/Bake/CastMoves.h"

// Celebrating, sulking, arguing, and what everybody does with themselves while nothing happens.
namespace SuperStrikers::Bake
{

	namespace
	{

		Drawn Round(Take& take, float seconds, float gaze = 0.0f, float blend = 0.3f)
		{
			Drawn clip = take.Done(Meets::Nothing, gaze, blend);
			clip.Loop = seconds;
			return clip;
		}

		Figure Glad()
		{
			Figure f = Easy();
			f.Mouth = 0.8f;
			f.Lids = 0.05f;
			f.Brow = -0.2f;
			f.Wings = 0.6f;
			return f;
		}

		void Both(Figure& f, float swing, float raise, float elbow, float twist = 0.0f, float curl = 30.0f)
		{
			Arm(f.LeftArm, swing, raise, elbow, twist, curl);
			Arm(f.RightArm, swing, raise, elbow, twist, curl);
		}

	} // namespace

	void AddShow(DrawnBook& book)
	{
		const auto of = [&book](Action action) -> Drawn& { return book.Of[static_cast<std::size_t>(action)]; };

		// --- Six for anybody --------------------------------------------------------------------------
		{
			// Jumping, a fist punched up each time.
			Take t(Glad());
			t.F.Shift.y = -0.26f;
			t.F.Spine = { 16, 0, 0 };
			Both(t.F, 10, 20, 100, 0, 100);
			t.Key(0.0f);
			t.F.Shift.y = 0.34f;
			t.F.Spine = { -8, 0, 0 };
			t.F.Head = { -18, 0, 0 };
			Arm(t.F.RightArm, 176, 8, 8, 0, 100);
			Arm(t.F.LeftArm, -10, 30, 90, 0, 100);
			Leg(t.F.LeftLeg, 24, 8, 84, 20);
			Leg(t.F.RightLeg, -6, 8, 40, 30);
			t.F.Mouth = 1.0f;
			t.Key(0.24f);
			t.F = Glad();
			t.F.Shift.y = -0.26f;
			t.F.Spine = { 16, 0, 0 };
			Both(t.F, 10, 20, 100, 0, 100);
			t.Key(0.5f);
			t.F.Shift.y = 0.34f;
			t.F.Spine = { -8, 0, 0 };
			t.F.Head = { -18, 0, 0 };
			Arm(t.F.LeftArm, 176, 8, 8, 0, 100);
			Arm(t.F.RightArm, -10, 30, 90, 0, 100);
			Leg(t.F.RightLeg, 24, 8, 84, 20);
			Leg(t.F.LeftLeg, -6, 8, 40, 30);
			t.F.Mouth = 1.0f;
			t.Key(0.74f);
			book.Parties[0] = Round(t, 1.35f);
		}

		{
			// Arms wide, chest out, turning to every stand.
			Take t(Glad());
			t.F.Spine = { -12, 0, 0 };
			t.F.Chest = { -8, 0, 0 };
			t.F.Head = { -14, 0, 0 };
			Both(t.F, -6, 84, 12, 0, 5);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 60.0f;
			t.Key(0.0f);
			t.F.Turn = { 60, -4, 3 };
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 98.0f;
			t.Key(0.25f);
			t.F.Turn = { 0, 0, 0 };
			t.F.Head = { -4, 0, 0 };
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 82.0f;
			t.Key(0.5f);
			t.F.Turn = { -60, -4, -3 };
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 98.0f;
			t.Key(0.75f);
			book.Parties[1] = Round(t, 4.2f);
		}

		{
			// The robot: every joint by itself, held.
			Take t(Glad());
			const auto held = [&t](float from, float to)
			{
				t.Key(from);
				t.Key(to);
			};
			t.F.Brow = 0.0f;
			t.F.Mouth = 0.2f;
			Arm(t.F.LeftArm, 0, 88, 90, 90, 10);
			Arm(t.F.RightArm, 0, 88, 90, -90, 10);
			t.F.Head = { 0, 30, 0 };
			held(0.0f, 0.18f);
			Arm(t.F.LeftArm, 0, 88, 90, -90, 10);
			Arm(t.F.RightArm, 0, 88, 90, 90, 10);
			t.F.Head = { 0, -30, 0 };
			t.F.Hips = { 0, 0, 6 };
			held(0.25f, 0.43f);
			t.F.Spine = { 40, 0, 0 };
			t.F.Shift.y = -0.1f;
			Arm(t.F.LeftArm, 60, 20, 90, 0, 10);
			Arm(t.F.RightArm, -10, 20, 90, 0, 10);
			t.F.Hips = { 0, 0, -6 };
			held(0.5f, 0.68f);
			t.F.Spine = { 0, 30, 0 };
			t.F.Shift.y = 0.0f;
			Arm(t.F.LeftArm, -10, 20, 90, 0, 10);
			Arm(t.F.RightArm, 60, 20, 90, 0, 10);
			held(0.75f, 0.93f);
			book.Parties[2] = Round(t, 2.8f);
		}

		{
			// Down on both knees and a slide: shirt out to the crowd.
			Take t(Glad());
			t.F.Shift = { 0, -0.52f, 0 };
			t.F.Turn = { 0, -14, 0 };
			t.F.Spine = { -16, 0, 0 };
			t.F.Chest = { -10, 0, 0 };
			t.F.Head = { -20, 0, 0 };
			Leg(t.F.LeftLeg, 12, 16, 104, 50);
			Leg(t.F.RightLeg, 12, 16, 104, 50);
			Both(t.F, 0, 70, 80, -60, 100);
			t.F.Mouth = 1.0f;
			t.Key(0.0f);
			t.F.Spine = { -22, 6, 0 };
			Both(t.F, 30, 80, 60, -70, 100);
			t.Key(0.3f);
			t.F.Spine = { -8, 0, 0 };
			Both(t.F, 60, 30, 110, 20, 100);
			t.Key(0.55f);
			t.F.Spine = { -22, -6, 0 };
			Both(t.F, 20, 84, 50, -70, 100);
			t.Key(0.8f);
			book.Parties[3] = Round(t, 1.9f);
			book.Parties[3].Lies = true;
		}

		{
			// A samba: hips one way, arms the other.
			Take t(Glad());
			t.F.Shift = { 0.05f, -0.1f, 0 };
			t.F.Hips = { 14, 0, 11 };
			t.F.Spine = { 8, -16, -10 };
			Arm(t.F.LeftArm, 60, 40, 80, 0, 60);
			Arm(t.F.RightArm, -20, 40, 80, 0, 60);
			Leg(t.F.RightLeg, 14, 6, 40, 0, 1);
			Leg(t.F.LeftLeg, 34, 10, 50, -10);
			t.Key(0.0f);
			t.F.Shift = { 0, -0.05f, 0 };
			t.F.Hips = { 0, 0, 0 };
			Leg(t.F.LeftLeg, 12, 8, 22, -8, 1);
			t.Key(0.25f);
			t.F.Shift = { -0.05f, -0.1f, 0 };
			t.F.Hips = { -14, 0, -11 };
			t.F.Spine = { 8, 16, 10 };
			Arm(t.F.RightArm, 60, 40, 80, 0, 60);
			Arm(t.F.LeftArm, -20, 40, 80, 0, 60);
			Leg(t.F.LeftLeg, 14, 6, 40, 0, 1);
			Leg(t.F.RightLeg, 34, 10, 50, -10);
			t.Key(0.5f);
			t.F.Shift = { 0, -0.05f, 0 };
			t.F.Hips = { 0, 0, 0 };
			Leg(t.F.RightLeg, 12, 8, 22, -8, 1);
			t.Key(0.75f);
			book.Parties[4] = Round(t, 0.95f);
		}

		{
			// A backflip off the spot, land it, bow.
			Take t(Glad());
			t.F.Shift.y = -0.34f;
			t.F.Spine = { 26, 0, 0 };
			Both(t.F, -50, 20, 20);
			Leg(t.F.LeftLeg, 56, 7, 92, -30, 1);
			Leg(t.F.RightLeg, 56, 7, 92, -30, 1);
			t.Key(0.0f);
			t.F.Shift.y = 0.3f;
			t.F.Turn.y = -40.0f;
			t.F.Spine = { -16, 0, 0 };
			Both(t.F, 170, 14, 10);
			Leg(t.F.LeftLeg, 0, 6, 10, 40);
			Leg(t.F.RightLeg, 0, 6, 10, 40);
			t.Key(0.1f);
			t.F.Shift.y = 0.72f;
			t.F.Turn.y = -190.0f;
			t.F.Spine = { 34, 0, 0 };
			Both(t.F, 70, 10, 80);
			Leg(t.F.LeftLeg, 110, 8, 120, 20);
			Leg(t.F.RightLeg, 110, 8, 120, 20);
			t.Key(0.2f);
			t.F.Shift.y = 0.26f;
			t.F.Turn.y = -322.0f;
			t.F.Spine = { 10, 0, 0 };
			Both(t.F, 60, 60, 20);
			Leg(t.F.LeftLeg, 30, 10, 40, 10);
			Leg(t.F.RightLeg, 30, 10, 40, 10);
			t.Key(0.29f);
			t.F = Glad();
			t.F.Turn.y = -360.0f;
			t.F.Shift.y = -0.32f;
			t.F.Spine = { 24, 0, 0 };
			Both(t.F, 40, 70, 20);
			t.Key(0.36f);
			t.F.Shift.y = 0.0f;
			t.F.Spine = { -8, 0, 0 };
			Both(t.F, 160, 40, 10, 0, 5);
			t.Key(0.5f);
			t.Key(0.62f);
			t.F.Spine = { 52, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			Arm(t.F.RightArm, 40, 10, 100, 40, 10);
			Arm(t.F.LeftArm, -40, 40, 10, 0, 5);
			t.Key(0.76f);
			t.F = Glad();
			t.F.Turn.y = -360.0f;
			t.Key(0.92f);
			book.Parties[5] = Round(t, 3.6f);
		}

		// --- The captains', one each ------------------------------------------------------------------
		const auto party = [&book](int team) -> Drawn& { return book.CaptainParties[static_cast<std::size_t>(team)]; };
		{
			// Gantry: butts the air and beats his chest.
			Take t(Glad());
			t.F.Shift.y = -0.16f;
			t.F.Spine = { -18, 0, 0 };
			t.F.Head = { -24, 0, 0 };
			Both(t.F, -30, 40, 60, 0, 100);
			t.F.Brow = 1.0f;
			t.Key(0.0f);
			t.F.Shift = { 0, -0.2f, 0.08f };
			t.F.Spine = { 38, 0, 0 };
			t.F.Head = { 26, 0, 0 };
			Both(t.F, -50, 40, 40, 0, 100);
			t.Key(0.16f);
			t.F.Shift = { 0, -0.1f, 0 };
			t.F.Spine = { -14, 0, 0 };
			t.F.Head = { -16, 0, 0 };
			t.F.Mouth = 1.0f;
			Arm(t.F.RightArm, 50, 16, 122, 46, 100);
			Arm(t.F.LeftArm, 0, 60, 90, 0, 100);
			t.Key(0.38f);
			Arm(t.F.LeftArm, 50, 16, 122, 46, 100);
			Arm(t.F.RightArm, 0, 60, 90, 0, 100);
			t.Key(0.5f);
			Arm(t.F.RightArm, 50, 16, 122, 46, 100);
			Arm(t.F.LeftArm, 0, 60, 90, 0, 100);
			t.Key(0.62f);
			Arm(t.F.LeftArm, 50, 16, 122, 46, 100);
			Arm(t.F.RightArm, 0, 60, 90, 0, 100);
			t.Key(0.74f);
			party(0) = Round(t, 2.6f);
		}

		{
			// Marlow: a hornpipe, arms folded, heels out.
			Take t(Glad());
			Both(t.F, 58, 20, 104, 50, 40);
			t.F.Shift.y = -0.12f;
			Leg(t.F.RightLeg, 58, 14, 44, -20);
			Leg(t.F.LeftLeg, 14, 8, 34, -14, 1);
			t.F.Turn.z = -7.0f;
			t.Key(0.0f);
			t.F.Shift.y = 0.05f;
			Leg(t.F.RightLeg, 20, 8, 40, 10);
			t.F.Turn.z = 0.0f;
			t.Key(0.25f);
			t.F.Shift.y = -0.12f;
			Leg(t.F.LeftLeg, 58, 14, 44, -20);
			Leg(t.F.RightLeg, 14, 8, 34, -14, 1);
			t.F.Turn.z = 7.0f;
			t.Key(0.5f);
			t.F.Shift.y = 0.05f;
			Leg(t.F.LeftLeg, 20, 8, 40, 10);
			t.F.Turn.z = 0.0f;
			t.Key(0.75f);
			party(1) = Round(t, 0.9f);
		}

		{
			// Vixa: a spin on the toes, and a kiss blown.
			Take t(Glad());
			t.F.Shift.y = -0.14f;
			t.F.Hips.x = -30.0f;
			Arm(t.F.LeftArm, 60, 30, 60);
			Arm(t.F.RightArm, -30, 50, 40);
			t.Key(0.0f);
			t.F.Hips.x = 0.0f;
			t.F.Shift.y = 0.03f;
			t.F.Turn.x = 360.0f;
			Both(t.F, 172, 14, 24, 0, 10);
			Leg(t.F.LeftLeg, 0, 3, 2, 34, 0.0f);
			Leg(t.F.RightLeg, 50, 20, 110, 30);
			t.Key(0.2f);
			t.F.Turn.x = 720.0f;
			t.Key(0.34f);
			t.F = Glad();
			t.F.Turn = { 720, -4, 6 };
			t.F.Hips = { 0, 0, 10 };
			t.F.Spine = { 0, 0, -8 };
			Arm(t.F.RightArm, 88, 14, 128, 40, 20);
			Arm(t.F.LeftArm, -14, 40, 92, 58, 60);
			t.F.Mouth = 0.1f;
			t.F.Lids = 0.8f;
			t.Key(0.5f);
			t.F.Head = { -10, 10, 10 };
			Arm(t.F.RightArm, 80, 44, 20, 0, 0);
			t.F.Mouth = 0.5f;
			t.F.Lids = 0.1f;
			t.Key(0.62f);
			t.Key(0.86f);
			t.F.Turn = { 720, 0, 0 };
			t.F.Hips = { 0, 0, 0 };
			t.Key(1.0f - 0.03f);
			party(2) = Round(t, 3.4f);
		}

		{
			// Mort: the hat to the chest, a deep slow bow, and something like a smile.
			Take t(Easy());
			t.F.Lids = 0.5f;
			Arm(t.F.RightArm, 128, 24, 100, 30, 70);
			t.Key(0.0f);
			t.Key(0.12f);
			t.F.Shift = { 0, -0.12f, -0.05f };
			t.F.Spine = { 48, 0, 0 };
			t.F.Chest = { 16, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			Arm(t.F.RightArm, 34, 14, 100, 46, 30);
			Arm(t.F.LeftArm, -34, 48, 14, 0, 5);
			Leg(t.F.RightLeg, 26, 4, 4, -10, 1);
			Leg(t.F.LeftLeg, -4, 6, 34, 10, 1);
			t.Key(0.34f);
			t.Key(0.5f);
			t.F = Easy();
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { -8, 0, 12 };
			Both(t.F, 10, 74, 40, 0, 10);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 80.0f;
			t.F.Mouth = 0.7f;
			t.F.Lids = 0.0f;
			t.Key(0.68f);
			t.F.Head = { -8, 0, -12 };
			t.Key(0.86f);
			party(3) = Round(t, 5.0f);
		}

		{
			// Ember: hammers an anvil that is not there.
			Take t(Glad());
			t.F.Shift.y = -0.12f;
			t.F.Spine = { -4, -14, 0 };
			Arm(t.F.RightArm, 168, 14, 60, 0, 100);
			Arm(t.F.LeftArm, 54, 10, 40, 0, 100);
			t.F.Brow = 0.8f;
			t.Key(0.0f);
			t.F.Shift.y = -0.26f;
			t.F.Spine = { 32, 14, 0 };
			t.F.Head = { 10, 0, 0 };
			Arm(t.F.RightArm, 56, 4, 14, 0, 100);
			t.F.Mouth = 1.0f;
			t.Key(0.3f);
			t.F.Shift.y = -0.22f;
			Arm(t.F.RightArm, 72, 6, 30, 0, 100);
			t.Key(0.42f);
			party(4) = Round(t, 0.85f);
		}

		{
			// Tamba: a roll on the drums.
			Take t(Glad());
			t.F.Shift.y = -0.16f;
			t.F.Spine = { 16, 6, 0 };
			t.F.Head = { 10, 0, 10 };
			Arm(t.F.RightArm, 50, 16, 96, 10, 95);
			Arm(t.F.LeftArm, 30, 16, 60, 10, 95);
			t.Key(0.0f);
			t.F.Shift.y = -0.1f;
			t.F.Spine.y = -6.0f;
			t.F.Head = { -6, 0, -10 };
			Arm(t.F.RightArm, 30, 16, 60, 10, 95);
			Arm(t.F.LeftArm, 50, 16, 96, 10, 95);
			t.Key(0.5f);
			party(5) = Round(t, 0.36f);
		}

		{
			// Yrsa: both fists up, and a roar that goes on.
			Take t(Glad());
			t.F.Shift.y = -0.24f;
			t.F.Spine = { 26, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			Both(t.F, 10, 40, 70, 0, 100);
			t.F.Brow = 1.0f;
			t.Key(0.0f);
			t.F.Shift.y = 0.0f;
			t.F.Spine = { -18, 0, 0 };
			t.F.Chest = { -14, 0, 0 };
			t.F.Head = { -26, 0, 0 };
			Both(t.F, 150, 44, 40, 0, 100);
			t.F.Mouth = 1.0f;
			t.Key(0.25f);
			t.F.Turn.z = 3.0f;
			t.F.Head = { -26, 14, 0 };
			t.Key(0.42f);
			t.F.Turn.z = -3.0f;
			t.F.Head = { -26, -14, 0 };
			t.Key(0.62f);
			t.F.Turn.z = 0.0f;
			t.Key(0.75f);
			party(6) = Round(t, 3.4f);
		}

		{
			// Ohma: struck by an idea, then by himself: quivering, hands on high.
			Take t(Glad());
			t.F.Spine = { 14, 0, 0 };
			Arm(t.F.RightArm, 100, 20, 120, 20, 40);
			Arm(t.F.LeftArm, 30, 16, 100, 40, 40);
			t.F.Mouth = 0.2f;
			t.Key(0.0f);
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { -10, 0, 0 };
			Arm(t.F.RightArm, 172, 10, 6, 0, 20);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.0f;
			t.Key(0.16f);

			for (int i = 0; i < 8; ++i)
			{
				const float s = i % 2 == 0 ? 1.0f : -1.0f;
				t.F.Turn.z = 3.0f * s;
				t.F.Spine = { -12, 5 * s, 0 };
				t.F.Head = { -16, -8 * s, 0 };
				Both(t.F, 150 + 8 * s, 40, 50 - 8 * s, 0, 5);
				Leg(t.F.LeftLeg, 6 + 8 * s, 10, 20, 0, 1);
				t.Key(0.3f + 0.075f * static_cast<float>(i));
			}

			party(7) = Round(t, 2.6f);
		}

		{
			// Zephra: a slow sway, and a salute of the blade that ends in a point.
			Take t(Glad());
			t.F.Mouth = 0.1f;
			t.F.Shift = { 0.05f, -0.1f, 0 };
			t.F.Hips = { 0, 0, 10 };
			t.F.Spine = { -4, 0, -14 };
			t.F.Head = { 0, 0, 16 };
			Both(t.F, 40, 40, 90, 0, 10);
			t.Key(0.0f);
			t.F.Shift = { -0.05f, -0.1f, 0 };
			t.F.Hips = { 0, 0, -10 };
			t.F.Spine = { -4, 0, 14 };
			t.F.Head = { 0, 0, -16 };
			t.Key(0.2f);
			t.F = Glad();
			t.F.Mouth = 0.0f;
			Arm(t.F.RightArm, 96, 6, 122, 40, 60);
			Arm(t.F.LeftArm, -30, 40, 60, 0, 60);
			t.Key(0.42f);
			t.F.Turn = { 30, 12, 0 };
			t.F.Shift = { 0, -0.24f, 0.08f };
			t.F.Head = { 0, -26, 0 };
			Arm(t.F.RightArm, 92, 20, 2, 0, 20);
			Arm(t.F.LeftArm, -60, 40, 60, 0, 20);
			Leg(t.F.RightLeg, 52, 6, 62, -14, 1);
			Leg(t.F.LeftLeg, -30, 8, 20, 20, 1);
			t.F.Mouth = 0.9f;
			t.Key(0.55f);
			t.Key(0.82f);
			party(8) = Round(t, 3.6f);
		}

		{
			// Barnaby: struts, wings open, a wave for the subjects.
			Take t(Glad());
			t.F.Spine = { -12, 0, 0 };
			t.F.Chest = { -10, 0, 0 };
			t.F.Head = { -14, 0, 0 };
			t.F.Wings = 1.0f;
			t.F.Hips = { 0, 0, 8 };
			Arm(t.F.RightArm, 130, 40, 60, 0, 5);
			Arm(t.F.LeftArm, -14, 40, 92, 58, 60);
			Leg(t.F.LeftLeg, 50, 6, 70, 0);
			t.Key(0.0f);
			t.F.Head = { 14, 10, 0 };
			t.F.RightArm.Raise = 56.0f;
			Leg(t.F.LeftLeg, 8, 6, 12, -4, 1);
			t.F.Hips = { 0, 0, 0 };
			t.Key(0.25f);
			t.F.Head = { -14, 0, 0 };
			t.F.Wings = 1.7f;
			t.F.Hips = { 0, 0, -8 };
			t.F.RightArm.Raise = 40.0f;
			Leg(t.F.RightLeg, 50, 6, 70, 0);
			t.Key(0.5f);
			t.F.Head = { 14, -10, 0 };
			t.F.RightArm.Raise = 56.0f;
			Leg(t.F.RightLeg, 8, 6, 12, -4, 1);
			t.F.Hips = { 0, 0, 0 };
			t.F.Wings = 1.2f;
			t.Key(0.75f);
			party(9) = Round(t, 1.3f);
		}

		{
			// Moss: a slow belly laugh that shakes all of him.
			Take t(Glad());
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { -20, 0, 0 };
			Both(t.F, 24, 14, 84, 50, 30);
			t.F.Mouth = 1.0f;

			for (int i = 0; i < 6; ++i)
			{
				const float s = i % 2 == 0 ? 1.0f : 0.0f;
				t.F.Shift.y = -0.08f - 0.05f * s;
				t.F.Spine.x = -14.0f + 9.0f * s;
				t.F.Head.x = -24.0f + 12.0f * s;
				t.F.LeftArm.Shrug = t.F.RightArm.Shrug = 9.0f * s;
				t.Key(0.1f * static_cast<float>(i));
			}

			t.F.Spine = { 24, 0, 0 };
			t.F.Head = { 10, 0, 0 };
			t.F.LeftArm = { 60, 6, 0, 10, 0, 0, 10, 0 };
			t.F.Shift.y = -0.2f;
			t.F.Lids = 0.9f;
			t.Key(0.72f);
			t.Key(0.86f);
			party(10) = Round(t, 2.7f);
		}

		{
			// Nova: hangs in the air cross-legged for a moment, two fingers up.
			Take t(Glad());
			t.F.Mouth = 0.2f;
			t.F.Shift.y = -0.2f;
			Both(t.F, 0, 20, 40);
			t.Key(0.0f);
			t.F.Shift.y = 0.3f;
			Leg(t.F.LeftLeg, 84, 34, 128, 0, 0, 30);
			Leg(t.F.RightLeg, 84, 34, 128, 0, 0, 30);
			Both(t.F, 30, 34, 60, 0, 10);
			t.F.Lids = 0.9f;
			t.Key(0.22f);
			t.F.Shift.y = 0.24f;
			t.F.Turn.x = 180.0f;
			t.Key(0.4f);
			t.F.Shift.y = 0.32f;
			t.F.Turn.x = 360.0f;
			t.F.Lids = 0.0f;
			Arm(t.F.RightArm, 110, 24, 90, 10, 20);
			t.F.Mouth = 0.6f;
			t.Key(0.6f);
			t.F = Glad();
			t.F.Turn.x = 360.0f;
			t.F.Shift.y = -0.14f;
			Arm(t.F.RightArm, 130, 30, 40, 0, 10);
			t.Key(0.8f);
			t.F.Shift.y = 0.0f;
			t.Key(0.95f);
			party(11) = Round(t, 3.8f);
		}

		// --- And the others ---------------------------------------------------------------------------
		{
			Take t(Easy());
			t.F.Shift.y = -0.03f;
			t.F.Spine = { 16, 0, 0 };
			t.F.Chest = { 8, 0, 0 };
			t.F.Head = { 24, 0, 0 };
			Both(t.F, -14, 40, 92, 58, 60);
			t.F.Brow = -0.8f;
			t.F.Lids = 0.35f;
			t.Key(0.0f);
			t.F.Head = { 26, 14, 0 };
			t.Key(0.16f);
			t.F.Head = { 26, -14, 0 };
			t.Key(0.28f);
			t.F.Head = { 14, 0, 0 };
			Both(t.F, 128, 34, 132, 20, 30);
			t.F.Spine = { -2, 0, 0 };
			t.F.Lids = 0.8f;
			t.Key(0.45f);
			t.Key(0.64f);
			t.F.Spine = { 34, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			t.F.Shift.y = -0.12f;
			Both(t.F, 44, 10, 20, 10, 20);
			t.F.Lids = 0.4f;
			t.Key(0.82f);
			book.Rages[0] = Round(t, 7.0f, 0.0f, 0.4f);
		}

		{
			// What? Me? Never touched him.
			Take t(Easy());
			t.F.Turn.y = 8.0f;
			Both(t.F, 34, 44, 84, 0, 0);
			t.F.LeftArm.Roll = t.F.RightArm.Roll = 80.0f;
			t.F.LeftArm.Shrug = t.F.RightArm.Shrug = 10.0f;
			t.F.Head = { -8, 0, 10 };
			t.F.Mouth = 0.8f;
			t.F.Brow = -0.6f;
			t.Key(0.0f);
			t.F.Head = { -4, 0, -10 };
			t.F.Mouth = 0.2f;
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 54.0f;
			t.Key(0.22f);
			t.F.Turn.y = 12.0f;
			Arm(t.F.RightArm, 40, 12, 124, 40, 40);
			Arm(t.F.LeftArm, 20, 50, 50, 0, 0);
			t.F.Mouth = 0.9f;
			t.F.Brow = 0.7f;
			t.F.Head = { -8, 0, 0 };
			t.Key(0.45f);
			Arm(t.F.RightArm, 86, 30, 20, 0, 20);
			t.F.Mouth = 0.3f;
			t.Key(0.62f);
			t.F.RightArm.Swing = 70.0f;
			t.F.Mouth = 0.9f;
			t.Key(0.74f);
			book.Protests[0] = Round(t, 1.9f, 0.0f, 0.2f);
		}

		{
			// Sent off: arms folded, kicking at the ground.
			Take t(Easy());
			t.F.Spine = { 12, 0, 0 };
			t.F.Head = { 20, 0, 0 };
			Both(t.F, 46, 12, 108, 54, 40);
			t.F.Brow = 0.6f;
			t.F.Lids = 0.4f;
			t.Key(0.0f);
			t.F.Head = { 4, 24, 0 };
			t.Key(0.35f);
			t.F.Head = { 24, 0, 0 };
			Leg(t.F.RightLeg, -20, 5, 40, 20);
			t.Key(0.6f);
			Leg(t.F.RightLeg, 30, 5, 10, 10);
			t.Key(0.67f);
			Leg(t.F.RightLeg, 2, 4, 4, -2, 1);
			t.Key(0.78f);
			of(Action::Off) = Round(t, 5.0f, 0.2f, 0.4f);
		}

		// --- Habits: over the stance, twice a minute or so ---------------------------------------------
		const auto habit = [&book](int which) -> Drawn& { return book.Idles[static_cast<std::size_t>(which)]; };
		const auto flex = [](float seconds)
		{
			Take t(Easy());
			t.Key(0.0f);
			Both(t.F, 90, 20, 110, 40, 100);
			t.F.Spine = { 12, 0, 0 };
			t.Key(0.25f);
			Both(t.F, 0, 80, 116, -50, 100);
			t.F.Spine = { -10, 0, 0 };
			t.F.Head = { 0, 24, 0 };
			t.F.Brow = 0.8f;
			t.Key(0.45f);
			t.F.Head = { 0, -24, 0 };
			t.Key(0.7f);
			t.F = Easy();
			t.Key(0.99f);
			return Round(t, seconds, 0.3f);
		};
		habit(0) = flex(3.6f); // Gantry and his little robots.

		{
			// Wrings out the beard: hands to the chin.
			Take t(Easy());
			t.Key(0.0f);
			Arm(t.F.RightArm, 66, 6, 116, 34, 60);
			t.F.Head = { 6, -12, 8 };
			t.F.Lids = 0.5f;
			t.Key(0.25f);
			t.F.RightArm.Elbow = 100.0f;
			t.Key(0.45f);
			t.F.RightArm.Elbow = 118.0f;
			t.Key(0.62f);
			t.F = Easy();
			t.Key(0.99f);
			habit(1) = Round(t, 3.8f, 0.4f);
		}

		{
			// On the toes, shaking the arms loose, rolling the neck.
			Take t(Easy());
			t.Key(0.0f);

			for (int i = 0; i < 8; ++i)
			{
				const float s = i % 2 == 0 ? 1.0f : 0.0f;
				t.F.Shift.y = 0.035f * s;
				t.F.Head = { 0, 0, i < 4 ? 14.0f : -14.0f };
				Both(t.F, 6, 12 + 8 * s, 20 + 16 * s, 0, 5);
				t.Key(0.12f + 0.09f * static_cast<float>(i));
			}

			t.F = Easy();
			t.Key(0.99f);
			habit(2) = Round(t, 2.4f, 0.4f);
			habit(5) = habit(2);
			habit(7) = habit(2);
			habit(7).Loop = 1.8f;
		}

		{
			// Straightens cuffs and lapels, looks at a watch he has not got.
			Take t(Easy());
			t.Key(0.0f);
			Both(t.F, 40, 6, 116, 40, 60);
			t.F.Head = { 10, 0, 0 };
			t.Key(0.22f);
			t.F.Head = { -6, 0, 8 };
			t.Key(0.4f);
			Arm(t.F.LeftArm, 62, 10, 92, 50, 80);
			Arm(t.F.RightArm, 0, 8, 20);
			t.F.Head = { 22, 14, 0 };
			t.Key(0.58f);
			t.Key(0.76f);
			t.F = Easy();
			t.Key(0.99f);
			habit(3) = Round(t, 5.0f, 0.2f);
			habit(8) = habit(3);
			habit(9) = habit(3);
		}

		{
			// Knuckles cracked, shoulders rolled.
			Take t(Easy());
			t.Key(0.0f);
			Both(t.F, 62, 4, 84, 44, 100);
			t.F.Head = { 12, 0, 0 };
			t.Key(0.2f);
			Both(t.F, 78, 4, 40, 30, 60);
			t.Key(0.4f);
			Both(t.F, 0, 14, 30, 0, 80);
			t.F.LeftArm.Shrug = t.F.RightArm.Shrug = 16.0f;
			t.F.Head = { -8, 0, 12 };
			t.Key(0.6f);
			t.F.LeftArm.Shrug = t.F.RightArm.Shrug = 0.0f;
			t.F.Head = { 4, 0, -12 };
			t.Key(0.78f);
			t.F = Easy();
			t.Key(0.99f);
			habit(4) = Round(t, 3.8f, 0.3f);
			habit(6) = habit(4);
			habit(6).Loop = 4.6f;
		}

		{
			// A long yawn and a scratch.
			Take t(Easy());
			t.Key(0.0f);
			t.F.Spine = { -14, 0, 0 };
			t.F.Head = { -20, 0, 0 };
			Arm(t.F.LeftArm, 150, 40, 70, 0, 80);
			Arm(t.F.RightArm, 130, 50, 90, 0, 80);
			t.F.Mouth = 1.0f;
			t.F.Lids = 0.9f;
			t.Key(0.3f);
			t.Key(0.45f);
			t.F = Easy();
			Arm(t.F.RightArm, 150, 40, 134, 0, 60);
			t.F.Head = { 4, 0, 14 };
			t.Key(0.62f);
			t.F.RightArm.Elbow = 124.0f;
			t.Key(0.7f);
			t.F.RightArm.Elbow = 136.0f;
			t.Key(0.78f);
			t.F = Easy();
			t.Key(0.99f);
			habit(10) = Round(t, 5.0f, 0.2f);
		}

		{
			// Looks at these odd five-fingered surroundings, head on one side.
			Take t(Easy());
			t.Key(0.0f);
			t.F.Head = { -10, 40, 16 };
			t.F.Lids = 0.0f;
			t.Key(0.2f);
			t.F.Head = { 10, 34, -14 };
			t.Key(0.38f);
			t.F.Head = { -4, -42, -16 };
			Arm(t.F.RightArm, 40, 20, 100, 0, 0);
			t.Key(0.58f);
			t.F.RightArm.Curl = 80.0f;
			t.F.Head = { 24, -16, 0 };
			t.Key(0.74f);
			t.F = Easy();
			t.Key(0.99f);
			habit(11) = Round(t, 4.6f, 0.0f);
		}
	}

} // namespace SuperStrikers::Bake
