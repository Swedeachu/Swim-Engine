#include "Tools/Bake/CastMoves.h"

#include "Tools/Bake/Bake.h"

#include <cmath>
#include <memory>

// Kicks, tackles, falls; and how what is drawn becomes files.
namespace SuperStrikers::Bake
{

	Take& Take::Key(float at)
	{
		keys.push_back({ at, F });
		return *this;
	}

	Drawn Take::Done(Meets with, float gaze, float blend)
	{
		Drawn clip;
		clip.Keys = std::move(keys);
		clip.With = with;
		clip.Gaze = gaze;
		clip.Blend = blend;
		return clip;
	}

	Figure Ready()
	{
		Figure f;
		f.Shift.y = -0.05f;
		f.Spine.x = 7.0f;
		f.Chest.x = 4.0f;
		f.Head.x = -8.0f;
		Arm(f.LeftArm, 4.0f, 14.0f, 42.0f, 12.0f, 35.0f);
		Arm(f.RightArm, 4.0f, 14.0f, 42.0f, 12.0f, 35.0f);
		Leg(f.LeftLeg, 14.0f, 6.0f, 26.0f, -12.0f, 1.0f, 7.0f);
		Leg(f.RightLeg, 14.0f, 6.0f, 26.0f, -12.0f, 1.0f, 7.0f);
		return f;
	}

	Figure Easy()
	{
		Figure f;
		f.Spine.x = 2.0f;
		Arm(f.LeftArm, -2.0f, 6.0f, 16.0f, 8.0f, 30.0f);
		Arm(f.RightArm, -2.0f, 6.0f, 16.0f, 8.0f, 30.0f);
		Leg(f.LeftLeg, 2.0f, 4.0f, 4.0f, -2.0f, 1.0f, 8.0f);
		Leg(f.RightLeg, 2.0f, 4.0f, 4.0f, -2.0f, 1.0f, 8.0f);
		return f;
	}

	Swim::Animation::ChannelClip ToFile(const Drawn& drawn)
	{
		Swim::Animation::ChannelClip out;
		out.Loop = drawn.Loop;
		out.Blend = drawn.Blend;
		const Clip plain;

		if (drawn.Quick != plain.Quick)
		{
			out.Settings["Quick"] = drawn.Quick;
		}

		if (drawn.Gaze != plain.Gaze)
		{
			out.Settings["Gaze"] = drawn.Gaze;
		}

		if (drawn.With != plain.With)
		{
			out.Settings["With"] = std::string(ToString(drawn.With));
		}

		if (drawn.Window != plain.Window)
		{
			out.Settings["Window"] = drawn.Window;
		}

		if (drawn.Lies)
		{
			out.Settings["Lies"] = true;
		}

		const Figure rest;

		for (std::size_t c = 0; c < FigureChannels; ++c)
		{
			Swim::Animation::ClipChannel channel{ std::string(ChannelNames()[c]), {} };
			bool same = true;

			for (const Key& key : drawn.Keys)
			{
				channel.Keys.push_back({ key.At, Channels(key.Shape)[c] });
				same = same && channel.Keys.back().Value == channel.Keys.front().Value;
			}

			if (same && channel.Keys.front().Value == Channels(rest)[c])
			{
				continue;
			}

			if (same)
			{
				channel.Keys = { { 0.0f, channel.Keys.front().Value } };
			}
			else if (c < 2 && drawn.Loop > 0.0f && std::abs(channel.Keys.back().Value - channel.Keys.front().Value) > 180.0f)
			{
				out.Turning.push_back(channel.Name);
			}

			out.Channels.push_back(std::move(channel));
		}

		Swim::Animation::TidyChannelClip(out);
		return out;
	}

	void AddMoves(Swim::AssetBaker::Baker& baker)
	{
		const auto book = std::make_shared<DrawnBook>();
		AddPlay(*book);
		AddAir(*book);
		AddTricks(*book);
		AddKeeper(*book);
		AddShow(*book);
		AddFun(*book);
		AddTemper(*book);
		AddWarmUp(*book);
		book->Ready = Take(Ready()).Key(0.0f).Done();
		book->Easy = Take(Easy()).Key(0.0f).Done();
		EachMove(*book,
			[&](const auto& name, const Drawn& drawn)
			{
				if (!drawn.Keys.empty())
				{
					baker.AddText("Animations/" + std::string(name) + ".swimanim", [book, &drawn] { return Swim::Animation::WriteChannelClip(ToFile(drawn)); });
				}
			});
	}

	void AddPlay(DrawnBook& book)
	{
		const auto of = [&book](Action action) -> Drawn& { return book.Of[static_cast<std::size_t>(action)]; };

		// --- Kicks: step in, wind up against the shoulders, whip through, follow, land. --------------
		{
			// Laces, everything in it.
			Take t(Ready());
			t.F.Hips = { 14, 4, 0 };
			t.F.Spine = { 4, -6, 0 };
			Leg(t.F.RightLeg, -18, 6, 40, 10);
			Leg(t.F.LeftLeg, 26, 6, 22, -8, 0.7f);
			Arm(t.F.LeftArm, 20, 40, 35);
			Arm(t.F.RightArm, -30, 25, 45);
			t.Key(0.0f);
			t.F.Turn = { 0, -9, -6 };
			t.F.Shift = { -0.03f, -0.1f, -0.03f };
			t.F.Hips = { -26, 8, 3 };
			t.F.Spine = { -6, 16, -4 };
			t.F.Chest = { -8, 14, -4 };
			t.F.Head = { 22, -12, 0 };
			Leg(t.F.RightLeg, -52, 12, 98, 38);
			Leg(t.F.LeftLeg, 20, 4, 32, -12, 1);
			Arm(t.F.LeftArm, 62, 72, 22, 0, 15);
			Arm(t.F.RightArm, -58, 34, 40);
			t.F.Brow = 0.7f;
			t.F.Mouth = 0.25f;
			t.Key(0.55f);
			t.F.Hips = { 6, 2, 4 };
			t.F.Spine = { 10, 2, -5 };
			t.F.Chest = { 8, -2, -4 };
			t.F.Head = { 26, 0, 0 };
			Leg(t.F.RightLeg, 24, 9, 24, 46);
			Leg(t.F.LeftLeg, 4, 5, 20, -14, 1);
			Arm(t.F.LeftArm, 10, 62, 30);
			Arm(t.F.RightArm, -10, 40, 40);
			t.F.Mouth = 0.55f;
			t.Key(1.0f);
			t.F.Turn = { 8, -14, -4 };
			t.F.Shift = { 0.0f, 0.02f, 0.06f };
			t.F.Hips = { 34, -16, 2 };
			t.F.Spine = { 20, -14, -2 };
			t.F.Chest = { 12, -16, 0 };
			t.F.Head = { 6, 10, 0 };
			Leg(t.F.RightLeg, 102, -4, 14, 34);
			Leg(t.F.LeftLeg, -6, 4, 8, 14, 0.6f);
			Arm(t.F.LeftArm, -48, 42, 48);
			Arm(t.F.RightArm, 48, 46, 40);
			t.Key(1.42f);
			t.F.Turn = { 6, 4, 0 };
			t.F.Shift = { 0.0f, -0.06f, 0.1f };
			t.F.Hips = { 20, 2, 0 };
			t.F.Spine = { 14, -8, 0 };
			t.F.Chest = { 6, -6, 0 };
			Leg(t.F.RightLeg, 48, 2, 30, 0);
			Leg(t.F.LeftLeg, -12, 5, 26, 10, 0.4f);
			Arm(t.F.LeftArm, -26, 36, 50);
			Arm(t.F.RightArm, 26, 34, 50);
			t.F.Mouth = 0.2f;
			t.Key(1.72f);
			t.F = Ready();
			t.F.Shift.y = -0.09f;
			t.Key(2.0f);
			of(Action::Shot) = t.Done(Meets::Foot, 0.4f, 0.1f);

			// Lobs lean back and lift the ball over the top of it.
			Drawn lob = of(Action::Shot);
			lob.Keys[1].Shape.Turn.y -= 6.0f;
			lob.Keys[2].Shape.Turn.y = -16.0f;
			lob.Keys[2].Shape.RightLeg.Point = 22.0f;
			lob.Keys[2].Shape.LeftArm.Raise = 82.0f;
			lob.Keys[3].Shape.Turn.y = -20.0f;
			lob.Keys[3].Shape.Head = { -12, 4, 0 };
			lob.Keys[3].Shape.RightLeg.Swing = 96.0f;
			of(Action::LongPass) = lob;
		}

		{
			// Side foot: short, open hip, everything quiet.
			Take t(Ready());
			Leg(t.F.RightLeg, -14, 8, 34, -4, 0, 20);
			Leg(t.F.LeftLeg, 18, 5, 22, -10, 1);
			t.F.Hips = { -8, 4, 0 };
			t.Key(0.0f);
			t.F.Turn = { 0, -3, -4 };
			t.F.Shift.y = -0.08f;
			t.F.Hips = { -22, 4, 0 };
			t.F.Spine = { 6, 12, 0 };
			t.F.Head = { 16, 0, 0 };
			Leg(t.F.RightLeg, -34, 14, 52, -6, 0, 48);
			Arm(t.F.LeftArm, 34, 42, 30);
			Arm(t.F.RightArm, -34, 24, 40);
			t.Key(0.55f);
			t.F.Hips = { -6, 2, 0 };
			t.F.Spine = { 8, 4, 0 };
			Leg(t.F.RightLeg, 20, 8, 16, -8, 0, 66);
			Leg(t.F.LeftLeg, 6, 5, 22, -14, 1);
			Arm(t.F.LeftArm, 6, 40, 36);
			Arm(t.F.RightArm, -6, 28, 40);
			t.Key(1.0f);
			t.F.Hips = { 10, -4, 0 };
			t.F.Spine = { 8, -6, 0 };
			t.F.Head = { 0, 0, 0 };
			Leg(t.F.RightLeg, 48, 4, 8, -10, 0, 50);
			Leg(t.F.LeftLeg, 0, 5, 14, -8, 1);
			Arm(t.F.LeftArm, -22, 32, 40);
			Arm(t.F.RightArm, 26, 26, 40);
			t.Key(1.35f);
			t.F = Ready();
			t.Key(2.0f);
			of(Action::ShortPass) = t.Done(Meets::Foot, 0.7f, 0.1f);

			// Curled: the body falls away from it and the foot sweeps across.
			Drawn curl = of(Action::ShortPass);
			curl.Keys[1].Shape.Turn = { -14, -8, -14 };
			curl.Keys[1].Shape.RightLeg.Swing = -46.0f;
			curl.Keys[1].Shape.RightLeg.Spread = 26.0f;
			curl.Keys[1].Shape.RightLeg.Knee = 76.0f;
			curl.Keys[1].Shape.LeftArm.Raise = 78.0f;
			curl.Keys[2].Shape.Turn = { -4, -10, -17 };
			curl.Keys[2].Shape.RightLeg.Spread = 18.0f;
			curl.Keys[2].Shape.LeftArm.Raise = 80.0f;
			curl.Keys[2].Shape.RightLeg.Twist = 46.0f;
			curl.Keys[3].Shape.Turn = { 26, -8, -10 };
			curl.Keys[3].Shape.Hips = { 30, -8, 0 };
			Leg(curl.Keys[3].Shape.RightLeg, 78, -24, 18, 10, 0, 10);
			curl.Keys[3].Shape.LeftArm.Swing = -40.0f;
			curl.Keys[3].Shape.LeftArm.Raise = 58.0f;
			of(Action::Finesse) = curl;

			// A stab under it, stopped dead.
			Drawn chip = of(Action::ShortPass);
			chip.Keys[1].Shape.RightLeg = { -30, 6, 0, 88, 10, 0, 0 };
			chip.Keys[2].Shape.RightLeg = { 20, 5, 0, 26, 20, 0, 0 };
			chip.Keys[2].Shape.Turn.y = -10.0f;
			chip.Keys[3].Shape.RightLeg = { 44, 5, 0, 66, 6, 0, 0 };
			chip.Keys[3].Shape.Turn.y = -14.0f;
			chip.Keys[3].Shape.Head = { -16, 0, 0 };
			chip.Keys[3].Shape.LeftArm.Raise = 58.0f;
			chip.Keys[3].Shape.RightArm.Raise = 52.0f;
			of(Action::Chip) = chip;
		}

		{
			// Out of the air: the body leans away to make room for the leg.
			Take t(Ready());
			t.F.Hips = { -16, 0, 0 };
			Leg(t.F.RightLeg, -16, 22, 54, 18);
			t.Key(0.0f);
			t.F.Turn = { -18, -10, -24 };
			t.F.Hips = { -24, 4, -8 };
			t.F.Spine = { 2, 14, -8 };
			Leg(t.F.RightLeg, -10, 56, 96, 36);
			Leg(t.F.LeftLeg, 6, 8, 20, -10, 1);
			Arm(t.F.LeftArm, 34, 92, 20);
			Arm(t.F.RightArm, -44, 40, 50);
			t.F.Mouth = 0.4f;
			t.F.Brow = 0.6f;
			t.Key(0.5f);
			t.F.Turn = { 8, -14, -32 };
			t.F.Hips = { 14, 0, -8 };
			t.F.Spine = { 12, 0, -6 };
			Leg(t.F.RightLeg, 56, 40, 16, 40);
			Arm(t.F.LeftArm, 0, 96, 24);
			Arm(t.F.RightArm, -20, 54, 46);
			t.Key(1.0f);
			t.F.Turn = { 48, -8, -22 };
			t.F.Hips = { 26, -6, 0 };
			t.F.Spine = { 16, -16, 0 };
			Leg(t.F.RightLeg, 92, 6, 12, 28);
			Leg(t.F.LeftLeg, 0, 6, 12, 14, 0.5f);
			Arm(t.F.LeftArm, -40, 70, 40);
			Arm(t.F.RightArm, 40, 44, 40);
			t.Key(1.3f);
			t.F = Ready();
			t.F.Turn = { 14, 6, 0 };
			t.F.Shift.y = -0.12f;
			t.Key(1.75f);
			t.F = Ready();
			t.Key(2.0f);
			book.Volleys[0] = t.Done(Meets::Foot, 0.6f, 0.1f);
		}

		{
			// Up, arched like a bow, and through it with the brow.
			Take t(Ready());
			t.F.Shift.y = -0.2f;
			t.F.Spine = { 16, 0, 0 };
			Leg(t.F.LeftLeg, 36, 6, 66, -24, 0.4f);
			Leg(t.F.RightLeg, 32, 6, 62, -24, 0.4f);
			Arm(t.F.LeftArm, -46, 22, 34);
			Arm(t.F.RightArm, -46, 22, 34);
			t.Key(0.0f);
			t.F.Shift.y = 0.12f;
			t.F.Turn = { 0, -12, 0 };
			t.F.Spine = { -18, 0, 0 };
			t.F.Chest = { -16, 0, 0 };
			t.F.Head = { -26, 0, 0 };
			Leg(t.F.LeftLeg, -14, 8, 62, 30);
			Leg(t.F.RightLeg, -22, 8, 78, 30);
			Arm(t.F.LeftArm, 58, 48, 52);
			Arm(t.F.RightArm, 58, 48, 52);
			t.F.Lids = 0.4f;
			t.Key(0.6f);
			t.F.Turn = { 0, 10, 0 };
			t.F.Spine = { 16, 0, 0 };
			t.F.Chest = { 12, 0, 0 };
			t.F.Head = { 14, 0, 0 };
			Leg(t.F.LeftLeg, 24, 8, 36, 28);
			Leg(t.F.RightLeg, 16, 8, 44, 28);
			Arm(t.F.LeftArm, -20, 46, 60);
			Arm(t.F.RightArm, -20, 46, 60);
			t.F.Brow = 0.7f;
			t.Key(1.0f);
			t.F.Shift.y = 0.08f;
			t.F.Turn = { 0, 16, 0 };
			t.F.Spine = { 26, 0, 0 };
			t.F.Head = { 24, 0, 0 };
			Arm(t.F.LeftArm, -44, 40, 40);
			Arm(t.F.RightArm, -44, 40, 40);
			t.F.Lids = 0.1f;
			t.Key(1.25f);
			t.F = Ready();
			t.F.Shift.y = -0.22f;
			t.F.Spine.x = 18.0f;
			t.Key(1.68f);
			t.F = Ready();
			t.Key(2.0f);
			book.Headers[0] = t.Done(Meets::Head, 0.7f, 0.09f);
		}

		// --- Standing over the ball, winding up -------------------------------------------------------
		{
			Take t(Ready());
			t.F.Turn = { 0, -4, -5 };
			t.F.Shift.y = -0.12f;
			t.F.Hips = { -24, 8, 0 };
			t.F.Spine = { 2, 16, -4 };
			t.F.Chest = { 0, 12, -2 };
			t.F.Head = { 20, -14, 0 };
			Leg(t.F.RightLeg, -40, 12, 84, 30);
			Leg(t.F.LeftLeg, 18, 5, 34, -14, 1);
			Arm(t.F.LeftArm, 56, 66, 24, 0, 60);
			Arm(t.F.RightArm, -52, 32, 44, 0, 80);
			t.F.Brow = 0.8f;
			t.Key(0.0f);
			Leg(t.F.RightLeg, -48, 14, 98, 34);
			t.F.Hips.x = -30.0f;
			t.F.Shift.y = -0.15f;
			t.F.LeftArm.Raise = 74.0f;
			t.Key(0.5f);
			of(Action::ChargeShot) = t.Done(Meets::Nothing, 0.5f, 0.12f);
			of(Action::ChargeShot).Loop = 0.5f;
		}

		{
			// Lifted by it: head back, arms wide, shaking with it.
			Take t(Ready());
			t.F.Shift.y = 0.05f;
			t.F.Turn = { 0, -8, 0 };
			t.F.Spine = { -14, 0, 0 };
			t.F.Chest = { -14, 0, 0 };
			t.F.Head = { -24, 0, 0 };
			Arm(t.F.LeftArm, -8, 58, 46, -30, 100);
			Arm(t.F.RightArm, -8, 58, 46, -30, 100);
			Leg(t.F.LeftLeg, 10, 9, 30, 34);
			Leg(t.F.RightLeg, -8, 10, 56, 40);
			t.F.Brow = 1.0f;
			t.F.Mouth = 0.7f;
			t.F.Wings = 1.0f;
			t.Key(0.0f);
			t.F.Shift.y = 0.1f;
			t.F.Spine.x = -19.0f;
			t.F.LeftArm.Raise = t.F.RightArm.Raise = 68.0f;
			t.F.Mouth = 0.9f;
			t.F.Turn.z = 2.0f;
			t.Key(0.3f);
			t.F.Shift.y = 0.03f;
			t.F.Turn.z = -2.0f;
			t.F.Spine.x = -13.0f;
			t.Key(0.65f);
			of(Action::SuperCharge) = t.Done(Meets::Nothing, 0.1f, 0.3f);
			of(Action::SuperCharge).Loop = 1.1f;
		}

		// --- First touch ------------------------------------------------------------------------------
		{
			Take t(Ready());
			Leg(t.F.RightLeg, 34, 6, 32, -24);
			Leg(t.F.LeftLeg, 4, 6, 22, -10, 1);
			Arm(t.F.LeftArm, 10, 38, 36);
			Arm(t.F.RightArm, -10, 34, 36);
			t.F.Head = { 20, 0, 0 };
			t.Key(0.0f);
			Leg(t.F.RightLeg, 42, 5, 26, -34);
			t.Key(0.8f);
			Leg(t.F.RightLeg, 32, 5, 34, -20);
			t.F.Shift.y = -0.1f;
			t.Key(1.0f);
			Leg(t.F.RightLeg, 16, 6, 40, 0);
			t.Key(1.4f);
			t.F = Ready();
			t.Key(2.0f);
			book.Traps[0] = t.Done(Meets::Foot, 1.0f, 0.08f);

			Take thigh(Ready());
			Leg(thigh.F.RightLeg, 60, 8, 72, 14);
			Leg(thigh.F.LeftLeg, 2, 6, 12, -6, 1);
			Arm(thigh.F.LeftArm, 0, 62, 30);
			Arm(thigh.F.RightArm, 0, 56, 30);
			thigh.F.Head = { 18, 0, 0 };
			thigh.Key(0.0f);
			Leg(thigh.F.RightLeg, 82, 8, 84, 18);
			thigh.F.Turn.y = -8.0f;
			thigh.Key(0.8f);
			Leg(thigh.F.RightLeg, 62, 8, 78, 14);
			thigh.Key(1.1f);
			Leg(thigh.F.RightLeg, 20, 6, 40, 0);
			thigh.Key(1.5f);
			thigh.F = Ready();
			thigh.Key(2.0f);
			book.Traps[1] = thigh.Done(Meets::Nothing, 1.0f, 0.08f);

			Take chest(Ready());
			chest.F.Spine = { -14, 0, 0 };
			chest.F.Chest = { -14, 0, 0 };
			chest.F.Head = { 22, 0, 0 };
			chest.F.Hips = { 0, -6, 0 };
			Arm(chest.F.LeftArm, -14, 70, 48);
			Arm(chest.F.RightArm, -14, 70, 48);
			chest.Key(0.0f);
			chest.F.Spine = { -20, 0, 0 };
			chest.F.Shift = { 0, 0.02f, 0.04f };
			chest.Key(0.75f);
			chest.F.Spine = { -2, 0, 0 };
			chest.F.Chest = { 6, 0, 0 };
			chest.F.Shift = { 0, -0.14f, -0.05f };
			chest.F.Head = { 30, 0, 0 };
			chest.Key(1.15f);
			chest.F = Ready();
			chest.Key(2.0f);
			book.Traps[2] = chest.Done(Meets::Chest, 1.0f, 0.08f);
		}

		// --- Winning it back --------------------------------------------------------------------------
		{
			// A long step and the side of the foot stabbed through the ball.
			Take t(Ready());
			t.F.Shift.y = -0.1f;
			Leg(t.F.RightLeg, 10, 8, 46, -8);
			Leg(t.F.LeftLeg, -4, 6, 28, 6, 0.8f);
			t.Key(0.0f);
			t.F.Turn = { 0, 10, 4 };
			t.F.Shift = { 0.02f, -0.2f, 0.06f };
			t.F.Hips = { 16, 4, 0 };
			t.F.Spine = { 14, -8, 0 };
			t.F.Head = { 6, 0, 0 };
			Leg(t.F.RightLeg, 66, 8, 20, -16, 0, 40);
			Leg(t.F.LeftLeg, -18, 8, 52, 20, 0.8f);
			Arm(t.F.LeftArm, 20, 58, 40);
			Arm(t.F.RightArm, -34, 50, 40);
			t.F.Brow = 0.8f;
			t.Key(1.0f);
			Leg(t.F.RightLeg, 58, 0, 12, -10, 0.4f, 40);
			t.F.Shift.y = -0.22f;
			t.Key(1.3f);
			t.F = Ready();
			t.F.Shift.y = -0.12f;
			t.Key(1.75f);
			t.F = Ready();
			t.Key(2.0f);
			of(Action::StandTackle) = t.Done(Meets::Foot, 0.8f, 0.08f);
		}

		{
			// Down on the left hip, right leg out long, the left folded under; up over the knee.
			Take t(Ready());
			t.F.Shift.y = -0.3f;
			t.F.Turn = { 0, -16, -10 };
			Leg(t.F.RightLeg, 44, 6, 30, 0);
			Leg(t.F.LeftLeg, 20, 8, 80, 0);
			t.Key(0.0f);
			t.F.Turn = { 10, -66, -34 };
			t.F.Shift = { 0, -0.8f, 0.0f };
			t.F.Spine = { 12, -8, 10 };
			t.F.Chest = { 8, -6, 6 };
			t.F.Head = { 26, -8, 10 };
			// The leading leg along the grass, sole just off it.
			Leg(t.F.RightLeg, 15, 4, 9, -6, 0, 24);
			Leg(t.F.LeftLeg, 34, 22, 92, 38, 0, 60);
			Arm(t.F.LeftArm, -18, 40, 34, 0, 10);
			Arm(t.F.RightArm, 26, 74, 30);
			t.F.Brow = 0.9f;
			t.F.Mouth = 0.5f;
			t.Key(1.0f);
			t.F.Turn = { 14, -62, -36 };
			Leg(t.F.RightLeg, 20, 4, 14, -6, 0, 20);
			t.F.RightArm.Swing = 52.0f;
			t.Key(1.45f);
			t.F.Turn = { 6, -20, -14 };
			t.F.Shift = { 0, -0.60f, 0.06f };
			t.F.Spine = { 30, 0, 6 };
			t.F.Chest = { 8, 0, 4 };
			t.F.Head = { 4, 0, 4 };
			Leg(t.F.RightLeg, 74, 8, 82, -8, 0.7f);
			Leg(t.F.LeftLeg, 16, 14, 112, 26);
			Arm(t.F.LeftArm, -10, 40, 14);
			Arm(t.F.RightArm, 30, 30, 60);
			t.F.Mouth = 0.1f;
			t.Key(1.72f);
			t.F = Ready();
			t.F.Shift.y = -0.18f;
			t.Key(2.0f);
			of(Action::SlideTackle) = t.Done(Meets::Nothing, 0.7f, 0.1f);
			of(Action::SlideTackle).Lies = true;
		}

		{
			// Shoulder first, everything behind it.
			Take t(Ready());
			t.F.Shift.y = -0.14f;
			t.F.Hips = { -22, 6, 0 };
			t.F.Spine = { 16, -16, -6 };
			t.F.Chest = { 8, -14, 0 };
			t.F.Head = { -10, 20, 0 };
			Leg(t.F.LeftLeg, -18, 6, 44, 20, 0.7f);
			Leg(t.F.RightLeg, 46, 6, 66, 0);
			Arm(t.F.RightArm, 40, 20, 106, 24, 95);
			Arm(t.F.LeftArm, -40, 30, 70, 0, 95);
			t.F.Brow = 1.0f;
			t.Key(0.0f);
			t.F.Turn = { 0, 12, 0 };
			t.F.Shift = { 0, -0.2f, 0.02f };
			t.F.Hips = { -34, 8, 0 };
			t.F.Spine = { 22, -20, -10 };
			t.Key(0.5f);
			t.F.Turn = { 26, 20, 12 };
			t.F.Shift = { 0.05f, -0.1f, 0.16f };
			t.F.Hips = { 12, 6, 6 };
			t.F.Spine = { 16, 18, 8 };
			t.F.Chest = { 6, 18, 6 };
			t.F.Head = { -8, -28, -10 };
			Leg(t.F.LeftLeg, -46, 6, 20, 40, 0.5f);
			Leg(t.F.RightLeg, 34, 10, 44, -10, 0.6f);
			Arm(t.F.RightArm, 18, 44, 112, 30, 100);
			Arm(t.F.LeftArm, -58, 40, 50, 0, 100);
			t.F.Mouth = 0.9f;
			t.Key(1.0f);
			t.F.Turn = { 40, 16, 8 };
			t.F.Shift = { 0.03f, -0.16f, 0.12f };
			Leg(t.F.LeftLeg, 20, 8, 52, 0);
			t.Key(1.35f);
			t.F = Ready();
			t.F.Shift.y = -0.12f;
			t.F.Turn.x = 8.0f;
			t.Key(1.75f);
			t.F = Ready();
			t.Key(2.0f);
			of(Action::BigHit) = t.Done(Meets::Nothing, 0.3f, 0.08f);
		}

		// --- And losing it ----------------------------------------------------------------------------
		{
			Take t(Ready());
			t.F.Turn = { 0, 26, 14 };
			t.F.Shift = { 0.06f, -0.12f, 0.08f };
			t.F.Spine = { 18, 12, 14 };
			Leg(t.F.RightLeg, 50, 8, 48, -8, 0.4f);
			Leg(t.F.LeftLeg, -34, 8, 50, 30);
			Arm(t.F.LeftArm, 70, 88, 20, 0, 10);
			Arm(t.F.RightArm, -60, 74, 24, 0, 10);
			t.F.Mouth = 0.7f;
			t.F.Brow = -0.8f;
			t.F.Lids = 0.0f;
			t.Key(0.35f);
			t.F.Turn = { -8, 34, -12 };
			t.F.Shift = { -0.05f, -0.24f, 0.1f };
			t.F.Spine = { 26, -12, -10 };
			Leg(t.F.LeftLeg, 58, 8, 60, -8, 0.6f);
			Leg(t.F.RightLeg, -30, 8, 60, 30);
			Arm(t.F.RightArm, 66, 84, 20, 0, 10);
			Arm(t.F.LeftArm, -56, 76, 24, 0, 10);
			t.Key(1.0f);
			t.F.Turn = { 0, 16, 6 };
			t.F.Shift = { 0.02f, -0.14f, 0.04f };
			Leg(t.F.RightLeg, 36, 8, 46, -6, 0.6f);
			Leg(t.F.LeftLeg, -10, 8, 34, 8, 0.6f);
			Arm(t.F.RightArm, 10, 48, 40);
			Arm(t.F.LeftArm, 20, 50, 40);
			t.Key(1.5f);
			t.F = Ready();
			t.Key(2.0f);
			of(Action::Stumble) = t.Done(Meets::Nothing, 0.2f, 0.09f);
		}

		{
			// Hit from the front: feet go, flat on the back, a bounce, and still.
			Take t(Ready());
			t.F.Turn = { 0, -34, 0 };
			t.F.Shift.y = 0.0f;
			t.F.Spine = { 20, 0, 0 };
			t.F.Head = { 26, 0, 0 };
			Arm(t.F.LeftArm, 76, 50, 16, 0, 5);
			Arm(t.F.RightArm, 84, 44, 16, 0, 5);
			Leg(t.F.LeftLeg, 58, 10, 28, 10);
			Leg(t.F.RightLeg, 70, 10, 20, 10);
			t.F.Mouth = 0.9f;
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.Key(0.25f);
			t.F.Turn = { 6, -84, 5 };
			t.F.Shift.y = -0.5f;
			Arm(t.F.LeftArm, 64, 72, 14, 0, 5);
			Arm(t.F.RightArm, 58, 78, 14, 0, 5);
			Leg(t.F.LeftLeg, 48, 14, 34, 10);
			Leg(t.F.RightLeg, 62, 16, 26, 10);
			t.Key(0.75f);
			t.F.Turn = { 8, -92, 4 };
			t.F.Shift.y = -0.96f;
			t.F.Spine = { 2, 0, 0 };
			t.F.Head = { -8, 0, 0 };
			Arm(t.F.LeftArm, 6, 80, 22, 0, 20);
			Arm(t.F.RightArm, 10, 86, 30, 0, 20);
			Leg(t.F.LeftLeg, 22, 16, 30, 20);
			Leg(t.F.RightLeg, 40, 20, 50, 10);
			t.F.Lids = 1.0f;
			t.Key(1.0f);
			t.F.Shift.y = -0.88f;
			Leg(t.F.LeftLeg, 30, 16, 26, 20);
			Leg(t.F.RightLeg, 46, 18, 46, 10);
			t.Key(1.1f);
			t.F.Shift.y = -0.96f;
			t.F.Turn.y = -90.0f;
			Leg(t.F.LeftLeg, 4, 14, 10, 26);
			Leg(t.F.RightLeg, 28, 18, 58, 14);
			t.F.Mouth = 0.4f;
			t.Key(1.24f);
			t.F.Head = { -4, 18, 0 };
			t.F.Lids = 0.7f;
			t.Key(1.65f);
			t.F.Head = { 6, -12, 0 };
			Arm(t.F.RightArm, 24, 40, 96, 30, 20);
			t.F.Brow = -0.5f;
			t.F.Lids = 0.4f;
			t.Key(2.0f);
			book.FallBack = t.Done(Meets::Nothing, 0.0f, 0.07f);
			book.FallBack.Quick = 0.42f;
			book.FallBack.Lies = true;
		}

		{
			// From behind: over the toes, onto the hands and the chest, a slide on the belly.
			Take t(Ready());
			t.F.Turn = { 0, 36, 0 };
			t.F.Spine = { -12, 0, 0 };
			t.F.Head = { -22, 0, 0 };
			Arm(t.F.LeftArm, 96, 40, 20, 0, 5);
			Arm(t.F.RightArm, 84, 44, 26, 0, 5);
			Leg(t.F.LeftLeg, -30, 8, 50, 30);
			Leg(t.F.RightLeg, -10, 8, 70, 30);
			t.F.Mouth = 0.9f;
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.Key(0.25f);
			t.F.Turn = { -5, 80, -5 };
			t.F.Shift.y = -0.5f;
			Arm(t.F.LeftArm, 124, 34, 30, 0, 5);
			Arm(t.F.RightArm, 116, 40, 34, 0, 5);
			Leg(t.F.LeftLeg, -30, 10, 74, 30);
			Leg(t.F.RightLeg, -22, 12, 92, 30);
			t.Key(0.75f);
			t.F.Turn = { -6, 90, -4 };
			t.F.Shift.y = -0.92f;
			t.F.Spine = { -14, 0, 0 };
			t.F.Head = { -26, 0, 0 };
			Arm(t.F.LeftArm, 128, 42, 60, 0, 10);
			Arm(t.F.RightArm, 120, 48, 66, 0, 10);
			Leg(t.F.LeftLeg, -16, 12, 60, 40);
			Leg(t.F.RightLeg, -20, 14, 76, 40);
			t.F.Lids = 0.9f;
			t.Key(1.0f);
			t.F.Spine = { -4, 0, 0 };
			t.F.Head = { 2, 20, 0 };
			Leg(t.F.LeftLeg, -2, 12, 14, 50);
			Leg(t.F.RightLeg, 2, 14, 26, 50);
			t.F.Mouth = 0.4f;
			t.Key(1.3f);
			t.F.Head = { -10, 26, 0 };
			t.F.Lids = 0.6f;
			t.Key(1.7f);
			t.F.Head = { -22, 4, 0 };
			t.F.Brow = -0.5f;
			t.F.Lids = 0.3f;
			t.Key(2.0f);
			book.FallFront = t.Done(Meets::Nothing, 0.0f, 0.07f);
			book.FallFront.Quick = 0.4f;
			book.FallFront.Lies = true;
		}

		{
			// Off the back: roll up over the hand, a knee, and stand.
			Take t(book.FallBack.Keys.back().Shape);
			t.Key(0.0f);
			t.F.Turn = { 24, -46, 20 };
			t.F.Shift = { 0, -0.86f, 0 };
			t.F.Spine = { 34, 6, 0 };
			t.F.Head = { 10, 0, 0 };
			Arm(t.F.RightArm, -36, 40, 12, 0, 5);
			Arm(t.F.LeftArm, 50, 30, 40);
			Leg(t.F.LeftLeg, 76, 12, 112, -16);
			Leg(t.F.RightLeg, 50, 24, 96, 0);
			t.F.Brow = 0.4f;
			t.Key(0.6f);
			t.F.Turn = { 12, 12, 6 };
			t.F.Shift = { 0, -0.52f, 0.0f };
			t.F.Spine = { 28, 4, 0 };
			Arm(t.F.RightArm, 10, 30, 8, 0, 5);
			Arm(t.F.LeftArm, 34, 24, 60);
			Leg(t.F.LeftLeg, 88, 8, 100, -14, 1);
			Leg(t.F.RightLeg, 6, 14, 106, 30);
			t.Key(1.15f);
			t.F = Ready();
			t.F.Shift.y = -0.24f;
			t.F.Spine.x = 20.0f;
			t.Key(1.65f);
			t.F = Ready();
			t.Key(2.0f);
			book.UpBack = t.Done(Meets::Nothing, 0.5f, 0.1f);
			book.UpBack.Lies = true;

			// Off the front: pressed up on both hands, a foot under, up.
			Take u(book.FallFront.Keys.back().Shape);
			u.Key(0.0f);
			u.F.Turn = { 0, 62, 0 };
			u.F.Shift = { 0, -0.62f, 0 };
			u.F.Spine = { 6, 0, 0 };
			u.F.Head = { -20, 0, 0 };
			Arm(u.F.LeftArm, 72, 18, 10, 0, 5);
			Arm(u.F.RightArm, 72, 18, 10, 0, 5);
			Leg(u.F.LeftLeg, 48, 8, 110, 30);
			Leg(u.F.RightLeg, 10, 8, 60, 40);
			u.F.Brow = 0.4f;
			u.Key(0.6f);
			u.F.Turn = { 0, 34, 0 };
			u.F.Shift = { 0, -0.44f, 0.02f };
			u.F.Spine = { 24, 0, 0 };
			Leg(u.F.LeftLeg, 96, 8, 98, -14, 1);
			Leg(u.F.RightLeg, 2, 8, 70, 30, 0.5f);
			Arm(u.F.LeftArm, 58, 20, 24);
			Arm(u.F.RightArm, 50, 20, 24);
			u.Key(1.15f);
			u.F = Ready();
			u.F.Shift.y = -0.22f;
			u.F.Spine.x = 20.0f;
			u.Key(1.65f);
			u.F = Ready();
			u.Key(2.0f);
			book.UpFront = u.Done(Meets::Nothing, 0.5f, 0.1f);
			book.UpFront.Lies = true;
		}

		// --- Out of it --------------------------------------------------------------------------------
		{
			// Dizzy and buzzing: weaving on straight legs, arms stiff.
			Take t(Easy());
			t.F.Turn = { 0, 6, 9 };
			t.F.Spine = { 12, 8, 8 };
			t.F.Head = { 10, 16, 18 };
			Arm(t.F.LeftArm, 20, 34, 24, 0, 8);
			Arm(t.F.RightArm, 8, 42, 30, 0, 8);
			t.F.Mouth = 0.5f;
			t.F.Lids = 0.55f;
			t.F.Brow = -0.9f;
			t.Key(0.0f);
			t.F.Turn = { 6, -6, -2 };
			t.F.Head = { -14, -6, 14 };
			t.Key(0.25f);
			t.F.Turn = { 0, 4, -10 };
			t.F.Spine = { 10, -8, -8 };
			t.F.Head = { 6, -18, -18 };
			Arm(t.F.LeftArm, 6, 44, 30, 0, 8);
			Arm(t.F.RightArm, 24, 32, 22, 0, 8);
			t.Key(0.5f);
			t.F.Turn = { -6, -4, 3 };
			t.F.Head = { 16, 4, -10 };
			t.Key(0.75f);
			of(Action::Stunned) = t.Done(Meets::Nothing, 0.0f, 0.12f);
			of(Action::Stunned).Loop = 1.15f;
		}

		{
			// Nothing to stand on: swimming, turning slowly over.
			Take t(Easy());
			t.F.Turn = { 0, 22, 12 };
			t.F.Spine = { 6, 10, 0 };
			t.F.Head = { -10, 14, 0 };
			Arm(t.F.LeftArm, 86, 60, 24, 0, 8);
			Arm(t.F.RightArm, -34, 70, 34, 0, 8);
			Leg(t.F.LeftLeg, 38, 12, 54, 20);
			Leg(t.F.RightLeg, -24, 14, 46, 30);
			t.F.Mouth = 0.6f;
			t.F.Lids = 0.0f;
			t.F.Brow = -1.0f;
			t.Key(0.0f);
			t.F.Turn = { 24, -16, -8 };
			t.F.Head = { 10, -10, 8 };
			Arm(t.F.LeftArm, 20, 96, 16, 0, 8);
			Arm(t.F.RightArm, 30, 92, 20, 0, 8);
			t.Key(0.27f);
			t.F.Turn = { 6, -26, -14 };
			t.F.Spine = { 6, -10, 0 };
			Arm(t.F.LeftArm, -34, 66, 34, 0, 8);
			Arm(t.F.RightArm, 88, 58, 24, 0, 8);
			Leg(t.F.LeftLeg, -22, 12, 48, 30);
			Leg(t.F.RightLeg, 40, 14, 56, 20);
			t.Key(0.52f);
			t.F.Turn = { -18, 10, 10 };
			Arm(t.F.LeftArm, 30, 90, 20, 0, 8);
			Arm(t.F.RightArm, 24, 96, 16, 0, 8);
			t.Key(0.77f);
			of(Action::Floating) = t.Done(Meets::Nothing, 0.2f, 0.22f);
			of(Action::Floating).Loop = 1.7f;
		}

		{
			// Fouled, and everybody shall know: on the back, both hands round a shin, rolling from side to side.
			Take t(Easy());
			t.F.Turn = { 0, -86, 26 };
			t.F.Shift.y = -0.9f;
			t.F.Spine = { 26, 0, 4 };
			t.F.Head = { 14, 0, 0 };
			Arm(t.F.LeftArm, 74, 4, 40, 16, 60);
			Arm(t.F.RightArm, 78, 2, 34, 10, 60);
			Leg(t.F.RightLeg, 104, 2, 112, 6);
			Leg(t.F.LeftLeg, 34, 12, 58, 10);
			t.F.Mouth = 0.9f;
			t.F.Lids = 0.8f;
			t.F.Brow = -1.0f;
			t.Key(0.0f);
			t.F.Turn = { 0, -88, -28 };
			t.F.Head = { -8, 0, 0 };
			Leg(t.F.LeftLeg, 14, 12, 30, 20);
			t.F.Mouth = 0.4f;
			t.Key(0.5f);
			book.Agonies[0] = t.Done(Meets::Nothing, 0.0f, 0.25f);
			book.Agonies[0].Loop = 1.5f;
			book.Agonies[0].Lies = true;
		}

		{
			// Waiting over a dead ball: hands on hips, weight on one leg, a look up.
			Take t(Easy());
			t.F.Turn.z = 2.0f;
			t.F.Hips = { 0, 0, 4 };
			t.F.Spine = { 6, 0, -4 };
			t.F.Head = { 10, 0, 0 };
			Arm(t.F.LeftArm, -14, 40, 92, 58, 60);
			Arm(t.F.RightArm, -14, 40, 92, 58, 60);
			t.Key(0.0f);
			t.F.Spine.x = 3.0f;
			t.F.Head = { -4, 8, 0 };
			t.Key(0.4f);
			t.F.Head = { -4, -8, 0 };
			t.Key(0.65f);
			of(Action::SetPieceWait) = t.Done(Meets::Nothing, 0.35f, 0.25f);
			of(Action::SetPieceWait).Loop = 3.6f;
		}

		{
			// Ball behind the head; then thrown from the toes up with both hands.
			Take t(Easy());
			t.F.Turn.y = -5.0f;
			t.F.Spine = { -10, 0, 0 };
			t.F.Chest = { -8, 0, 0 };
			t.F.Head = { 6, 0, 0 };
			Arm(t.F.LeftArm, 172, 8, 30, 10, 20);
			Arm(t.F.RightArm, 172, 8, 30, 10, 20);
			Leg(t.F.LeftLeg, 12, 5, 12, -4, 1);
			Leg(t.F.RightLeg, -8, 5, 12, 6, 1);
			t.Key(0.0f);
			t.F.Spine.x = -13.0f;
			t.Key(0.5f);
			of(Action::ThrowInHold) = t.Done(Meets::Hands, 0.2f, 0.2f);
			of(Action::ThrowInHold).Loop = 1.8f;
			Take u(t.F);
			u.Key(0.0f);
			u.F.Spine.x = -22.0f;
			u.F.Chest.x = -14.0f;
			u.F.LeftArm.Swing = u.F.RightArm.Swing = 196.0f;
			u.F.LeftArm.Elbow = u.F.RightArm.Elbow = 58.0f;
			u.F.Brow = 0.5f;
			u.Key(0.55f);
			u.F.Turn.y = 8.0f;
			u.F.Spine.x = 14.0f;
			u.F.Chest.x = 10.0f;
			u.F.LeftArm.Swing = u.F.RightArm.Swing = 150.0f;
			u.F.LeftArm.Elbow = u.F.RightArm.Elbow = 12.0f;
			Leg(u.F.RightLeg, -26, 5, 18, 34, 0.6f);
			u.F.Mouth = 0.4f;
			u.Key(1.0f);
			u.F.Turn.y = 16.0f;
			u.F.Spine.x = 26.0f;
			u.F.LeftArm.Swing = u.F.RightArm.Swing = 82.0f;
			u.F.LeftArm.Curl = u.F.RightArm.Curl = 5.0f;
			u.Key(1.35f);
			u.F = Ready();
			u.Key(2.0f);
			of(Action::ThrowIn) = u.Done(Meets::Nothing, 0.6f, 0.1f);
		}
	}

} // namespace SuperStrikers::Bake
