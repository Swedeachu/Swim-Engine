#include "Tools/Bake/CastModelsKit.h"

#include <cmath>

// Gantry, Marlow Tide, Vixa and Mort Hollow.
namespace SuperStrikers::Art
{

	Character MakeGantry(int team, bool away)
	{
		Build b;
		b.Thigh = 0.42f;
		b.Shin = 0.41f;
		b.Ankle = 0.12f;
		b.HipWide = 0.135f;
		b.Waist = 0.14f;
		b.Belly = 0.19f;
		b.Bust = 0.27f;
		b.Neck = 0.06f;
		b.ShoulderWide = 0.32f;
		b.ShoulderUp = 0.17f;
		b.UpperArm = 0.33f;
		b.Forearm = 0.31f;
		b.Palm = 0.125f;
		b.Instep = 0.175f;
		b.Toes = 0.11f;
		b.Heel = 0.105f;
		b.Eye = { 0.058f, 0.115f, -0.112f };
		b.HeadUp = 0.1f;
		b.HeadRadius = 0.16f;
		b.BodyRadius = 0.24f;
		b.HandRadius = 0.075f;
		b.HeadSize = 1.16f;
		b.Hunch = 9.0f;
		b.Stoop = 8.0f;
		b.ArmsOut = 15.0f;
		b.LegsOut = 5.0f;
		const float belt = b.Waist * 0.62f;
		Character c = Begin(team, Part::Captain, away, b, { Chain{ .Root = Pelvis, .Points = Along({ 0, belt, -0.21f }, { 0, -0.2f, -0.03f }, { 0, 0, 0 }, 2), .Stiff = 70.0f, .Damp = 6.0f, .Weight = 0.5f, .Most = 0.8f } });
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.8f, .ArmSwing = 0.85f, .Stride = 0.95f, .Lean = 1.25f, .Sway = 1.3f, .Knees = 0.85f, .Wide = 1.35f, .Idle = 1, .Party = 0 };
		s.Matters[MSkin] = Make(Hex(0xA9764F), Hex(0x7E4B35), Grain::Skin, 0.55f, 0.0f, 1.0f, 1.3f);
		s.Matters[MHair] = Make(Hex(0xDCCFB6), Hex(0xF6EEDC), Grain::Fur, 0.92f, 0.0f, 1.6f, 0.7f);
		s.Matters[MHair].Grime = 0.2f;
		s.Matters[MSkin2] = Make(Hex(0xC79468), Hex(0xA8694C), Grain::Skin, 0.55f);
		s.Eyes = { .Iris = Hex(0xF2A81D), .White = Hex(0xF5EBCB), .IrisSize = 0.78f, .PupilSize = 0.36f, .Shape = 2 };
		Flesh f;
		f.ChestW = 0.3f;
		f.ChestD = 0.205f;
		f.WaistW = 0.215f;
		f.WaistD = 0.165f;
		f.HipW = 0.2f;
		f.HipD = 0.155f;
		f.Neck = 0.105f;
		f.Shoulder = 0.13f;
		f.Arm = 0.09f;
		f.Fore = 0.08f;
		f.Wrist = 0.058f;
		f.Thigh = 0.118f;
		f.Knee = 0.078f;
		f.Calf = 0.086f;
		f.Shank = 0.06f;
		f.Hand = 0.07f;
		f.Boot = 0.075f;
		f.Sleeve = 0.0f;
		f.Leg = 0.72f;
		f.Sock = 0.72f;
		f.Muscle = 1.0f;
		f.Hands = MLeather;
		Dress(c, f);

		// --- The head: a ram's, wool round the face, a jaw of plate steel.
		s.Begin(0.0135f, 1.5f, 0.014f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.1f, 0.005f }, { 0.115f, 0.125f, 0.13f });
		s.Rod({ .On = Head, .Of = MSkin, .Soft = 0.05f }, { 0, 0.1f, -0.06f }, { 0, 0.045f, -0.185f }, 0.085f, 0.058f);
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.03f }, { 0, 0.055f, -0.205f }, { 0.058f, 0.044f, 0.042f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.035f, .Both = true }, { 0.062f, 0.152f, -0.1f }, { 0.05f, 0.022f, 0.034f }, Tilt(0, -18, 14)); // Brow ridge.
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Both = true }, { 0.085f, 0.07f, -0.07f }, { 0.036f, 0.034f, 0.05f });
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, { 0.027f, 0.062f, -0.24f }, { 0.013f, 0.009f, 0.016f }, Tilt(0, 0, 30));
		s.Cut();
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.01f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.012f), { 0.036f, 0.031f, 0.034f });
		s.Cut();
		// Wool: a mane from the brow to under the chin.
		const Brush wool{ .On = Head, .Of = MHair, .Soft = 0.02f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.014f, .Often = 3.2f };
		s.Ball(wool, { 0.03f, 0.215f, -0.03f }, { 0.07f, 0.045f, 0.075f });
		s.Ball(wool, { 0.092f, 0.13f, 0.03f }, { 0.055f, 0.09f, 0.085f });
		s.Ball(wool, { 0.09f, 0.03f, 0.01f }, { 0.055f, 0.075f, 0.07f });
		s.Ball(wool, { 0.05f, 0.08f, 0.1f }, { 0.085f, 0.13f, 0.065f });
		// Ears, laid back under the horns.
		s.Blade({ .On = Head, .Of = MSkin, .Soft = 0.015f, .Both = true }, { 0.1f, 0.12f, 0.02f }, { 0.24f, 0.09f, 0.05f }, { 0, 0.8f, 0.5f }, 0.03f, 0.014f, 0.012f, 0.02f);

		// The jaw.
		s.Begin(0.0115f, 1.3f, 0.004f);
		const Brush steel{ .On = Head, .Of = MMetal, .Soft = 0.012f, .Extra = Jaw };
		s.Slab(steel, { 0, 0.002f, -0.15f }, { 0.074f, 0.036f, 0.092f }, 0.03f, Tilt(8.0f));
		s.Slab(steel, { 0, 0.026f, -0.226f }, { 0.066f, 0.03f, 0.018f }, 0.012f, Tilt(-10.0f));
		s.Slab({ .On = Head, .Of = MMetal, .Soft = 0.014f, .Both = true, .Extra = Jaw }, { 0.082f, 0.034f, -0.09f }, { 0.014f, 0.032f, 0.075f }, 0.01f, Tilt(20.0f, -6.0f));
		s.Disc({ .On = Head, .Of = MDark, .Soft = 0.003f, .Both = true, .Extra = Jaw }, { 0.1f, 0.056f, -0.035f }, 0.026f, 0.014f, 0.006f, Tilt(0, 0, 90));
		s.Ball({ .On = Head, .Of = MMetal, .Soft = 0.0f, .Both = true, .Extra = Jaw }, { 0.115f, 0.056f, -0.035f }, glm::vec3(0.011f));
		Rivets(c, { .On = Head, .Of = MMetal, .Soft = 0.003f, .Both = true, .Extra = Jaw }, { { 0.024f, 0.012f, -0.247f }, { 0.052f, 0.014f, -0.238f }, { 0.096f, 0.02f, -0.13f }, { 0.098f, 0.044f, -0.085f }, { 0.077f, -0.012f, -0.19f } }, 0.0075f);

		for (int i = 0; i < 4; ++i)
		{
			const float x = -0.042f + 0.028f * static_cast<float>(i);
			s.Rod({ .On = Head, .Of = MMetal, .Soft = 0.002f, .Extra = Jaw }, { x, 0.045f, -0.227f }, { x, 0.076f - 0.006f * static_cast<float>(i % 2), -0.23f }, 0.0125f, 0.004f);
		}

		// The horns.
		s.Begin(0.0145f, 1.0f, 0.004f);
		s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.0f, .Both = true },
			{ { { 0.045f, 0.195f, -0.02f }, 0.052f }, { { 0.13f, 0.262f, 0.025f }, 0.056f }, { { 0.215f, 0.225f, 0.095f }, 0.053f }, { { 0.255f, 0.115f, 0.12f }, 0.048f }, { { 0.262f, 0.012f, 0.055f }, 0.041f }, { { 0.27f, 0.0f, -0.055f }, 0.033f },
				{ { 0.29f, 0.07f, -0.115f }, 0.023f }, { { 0.315f, 0.14f, -0.1f }, 0.009f } });

		// Goggles, pushed up.
		s.Begin(0.0105f, 1.2f, 0.004f);
		s.Ring({ .On = Head, .Of = MLeather, .Soft = 0.004f }, { 0, 0.19f, 0.0f }, 0.125f, 0.0125f, Tilt(14.0f), 1.6f);
		s.Disc({ .On = Head, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0.045f, 0.225f, -0.118f }, 0.036f, 0.022f, 0.008f, Tilt(-62.0f));
		s.Disc({ .On = Head, .Of = MExtra2, .Soft = 0.002f, .Both = true }, { 0.045f, 0.236f, -0.138f }, 0.027f, 0.006f, 0.005f, Tilt(-62.0f));
		s.Matters[MExtra2] = Make(Hex(0x0C1A14), Hex(0x1C4A34), Grain::Smooth, 0.08f);
		Eyes(c, { .Radius = 0.029f, .Turn = 14.0f, .Lid = MSkin, .Brow = MHair, .BrowThick = 0.014f, .BrowLong = 1.35f, .BrowUp = 1.35f, .Slant = 20.0f });

		// --- What he wears to work: apron, belt, a shoulder of car door, gauntlets, gas on his back.
		s.Begin(0.017f, 0.9f, 0.02f);
		const int flap = s.Bones.Chains[0].First;
		s.Hull({ .On = Pelvis, .Of = MLeather, .Soft = 0.0f, .Extra = flap, .Rough = Relief::Drape, .Amount = 0.008f, .Often = 0.8f },
			{ { { 0, belt + 0.02f, -0.15f }, 0.17f, 0.075f }, { { 0, belt - 0.2f, -0.185f }, 0.19f, 0.05f, flap }, { { 0, belt - 0.4f, -0.215f }, 0.185f, 0.022f, flap + 1 } }, 3.2f);
		s.Slab({ .On = Pelvis, .Of = MDark, .Extra = flap }, { 0.07f, belt - 0.16f, -0.24f }, { 0.06f, 0.055f, 0.06f }, 0.01f);
		s.Raise(0.006f, 0.005f);
		s.Hull({ .On = Pelvis, .Of = MDark, .Soft = 0.004f }, { { { 0, belt - 0.028f, 0 }, f.HipW + 0.035f, f.HipD + 0.037f }, { { 0, belt + 0.028f, 0 }, f.HipW + 0.035f, f.HipD + 0.037f } });
		s.Slab({ .On = Pelvis, .Of = MMetal, .Soft = 0.002f }, { 0, belt, -f.HipD - 0.045f }, { 0.055f, 0.04f, 0.014f }, 0.01f);
		s.Slab({ .On = Pelvis, .Of = MDark, .Soft = 0.002f }, { 0, belt, -f.HipD - 0.058f }, { 0.034f, 0.021f, 0.01f }, 0.006f);
		s.Cut();

		s.Begin(0.0165f, 1.0f, 0.006f);
		const Brush plate{ .On = ArmR, .Of = MExtra, .Soft = 0.01f, .Rough = Relief::Dents, .Amount = 0.007f, .Often = 1.1f };
		s.Matters[MExtra] = Make(Hex(0xB5562A), Hex(0x6B3216), Grain::Rust, 0.42f, 0.55f, 1.0f, 1.5f);
		s.Matters[MExtra].Wear = 1.0f;
		s.Ball(plate, { 0.012f, 0.016f, 0 }, { 0.168f, 0.165f, 0.175f });
		s.Ball({ .On = ArmR, .Of = MDark, .Soft = 0.004f }, { -0.012f, -0.006f, 0 }, { 0.145f, 0.148f, 0.15f });
		s.Cut();
		s.Slab({ .On = ArmR, .Of = MDark, .Soft = 0.006f }, { 0.0f, -0.17f, 0 }, { 0.3f, 0.12f, 0.3f }, 0.01f, Tilt(0, 0, -6));
		s.Cut();
		s.Slab({ .On = ArmR, .Of = MDark, .Soft = 0.006f }, { -0.2f, 0.0f, 0 }, { 0.12f, 0.3f, 0.3f }, 0.01f);
		s.Cut();
		s.Ring({ .On = ArmR, .Of = MMetal, .Soft = 0.008f }, { 0.012f, -0.04f, 0 }, 0.163f, 0.012f, Tilt(0, 0, -6));
		Rivets(c, { .On = ArmR, .Of = MMetal, .Soft = 0.003f }, { { 0.11f, 0.03f, -0.138f }, { 0.165f, 0.03f, -0.06f }, { 0.165f, 0.03f, 0.06f }, { 0.11f, 0.03f, 0.138f }, { 0.07f, 0.16f, 0.0f } }, 0.013f);

		s.Begin(0.0155f, 0.9f, 0.01f);
		s.Hull({ .On = ForearmR, .Of = MLeather, .Soft = 0.0f, .Both = true, .Rough = Relief::Folds, .Amount = 0.005f, .Often = 1.8f }, { { { 0, -b.Forearm * 0.42f, 0 }, 0.108f }, { { 0, -b.Forearm * 0.7f, 0 }, 0.081f }, { { 0, -b.Forearm * 1.02f, 0 }, 0.07f, -1.0f, HandR } }, 2.0f);
		s.Ring({ .On = ForearmR, .Of = MDark, .Soft = 0.004f, .Both = true }, { 0, -b.Forearm * 0.44f, 0 }, 0.104f, 0.011f);
		s.Ring({ .On = ForearmR, .Of = MMetal, .Soft = 0.002f, .Both = true }, { 0, -b.Forearm * 0.82f, 0 }, 0.073f, 0.01f, glm::mat3(1.0f), 1.5f);

		s.Begin(0.0175f, 0.8f, 0.004f);
		const Brush tank{ .On = Chest, .Of = MMetal, .Soft = 0.004f, .Both = true };
		s.Matters[MCloth] = Make(Hex(0x9C2B1E), Hex(0x5B2417), Grain::Rust, 0.4f, 0.45f);
		s.Matters[MCloth].Wear = 1.0f;
		s.Rod({ .On = Chest, .Of = MCloth, .Soft = 0.004f, .Both = true }, { 0.072f, -0.08f, f.ChestD + 0.075f }, { 0.072f, 0.17f, f.ChestD + 0.075f }, 0.064f, 0.064f);
		s.Rod(tank, { 0.072f, 0.2f, f.ChestD + 0.075f }, { 0.072f, 0.262f, f.ChestD + 0.075f }, 0.026f, 0.02f);
		s.Disc(tank, { 0.072f, 0.27f, f.ChestD + 0.075f }, 0.034f, 0.01f, 0.006f);
		s.Slab({ .On = Chest, .Of = MDark, .Soft = 0.003f }, { 0, 0.02f, f.ChestD + 0.068f }, { 0.142f, 0.018f, 0.072f }, 0.014f);
		s.Slab({ .On = Chest, .Of = MDark, .Soft = 0.003f }, { 0, 0.13f, f.ChestD + 0.068f }, { 0.142f, 0.018f, 0.072f }, 0.014f);
		s.Tube({ .On = Chest, .Of = MDark, .Soft = 0.003f }, { { { 0.072f, 0.25f, f.ChestD + 0.075f }, 0.013f }, { { 0.16f, 0.3f, f.ChestD + 0.05f }, 0.013f }, { { 0.225f, 0.22f, 0.12f }, 0.013f }, { { 0.24f, 0.05f, 0.12f }, 0.013f } });

		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of == MHorn)
				{
					// Growth rings, round the curl.
					const float turn = std::atan2(spot.On.y - 0.12f, spot.On.z - 0.015f);
					const float ring = std::pow(std::abs(std::sin(turn * 9.0f + 1.5f * Noise(spot.On * 22.0f))), 0.5f);
					t.High += 0.0055f * ring;
					t.Color *= 0.6f + 0.42f * ring;
				}
			});
		return c;
	}

	Character MakeMarlow(int team, bool away)
	{
		const Build b{ .Thigh = 0.36f, .Shin = 0.37f, .Ankle = 0.12f, .HipWide = 0.13f, .Waist = 0.14f, .Belly = 0.2f, .Bust = 0.26f, .Neck = 0.05f, .ShoulderWide = 0.27f, .ShoulderUp = 0.15f, .UpperArm = 0.29f, .Forearm = 0.3f, .Palm = 0.115f,
			.Instep = 0.165f, .Toes = 0.11f, .Heel = 0.1f, .Eye = { 0.062f, 0.125f, -0.118f }, .HeadUp = 0.13f, .HeadRadius = 0.17f, .BodyRadius = 0.23f, .HandRadius = 0.07f, .HeadSize = 1.12f, .Hunch = 5.0f, .Stoop = 6.0f, .ArmsOut = 15.0f, .LegsOut = 4.0f };
		// The beard: three arms a side, right then left, and the coat's tails.
		std::vector<Chain> chains;

		for (const auto& [from, step, bend] : { std::array<glm::vec3, 3>{ glm::vec3(0.026f, -0.0f, -0.125f), glm::vec3(0.012f, -0.115f, -0.03f), glm::vec3(0.05f, 0.05f, -0.1f) }, { glm::vec3(0.07f, 0.0f, -0.1f), glm::vec3(0.05f, -0.105f, -0.045f), glm::vec3(0.16f, 0.12f, -0.12f) },
				 { glm::vec3(0.105f, 0.02f, -0.05f), glm::vec3(0.075f, -0.08f, -0.035f), glm::vec3(0.12f, 0.26f, -0.18f) } })
		{
			for (const float side : { 1.0f, -1.0f })
			{
				const glm::vec3 x(side, 1, 1);
				chains.push_back({ .Root = Head, .Points = Along(from * x, step * x, bend * x, 3), .Stiff = 60.0f, .Damp = 6.0f, .Weight = 0.3f, .Most = 0.75f, .Alive = Chain::Life::Writhe });
			}
		}

		const float hip = 0.02f;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Pelvis, .Points = Along({ side * 0.12f, hip, 0.1f }, { side * 0.02f, -0.17f, 0.03f }, glm::vec3(0.0f), 2), .Stiff = 55.0f, .Damp = 5.0f, .Weight = 0.4f, .Most = 0.9f, .Legs = 0.165f });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.8f, .ArmSwing = 0.9f, .Stride = 0.95f, .Lean = 0.85f, .Sway = 1.25f, .Knees = 0.8f, .Wide = 1.3f, .Idle = 2, .Party = 1 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0x3E9A93), Hex(0x23605F), Grain::Slime, 0.34f, 0.0f, 1.0f, 0.9f);
		s.Matters[MSkin].Grime = 0.3f;
		s.Matters[MSkin2] = Make(Hex(0xE9A79A), Hex(0xC96F70), Grain::Slime, 0.36f, 0.0f, 1.0f, 0.5f); // Suckers.
		s.Matters[MCloth] = Make(Hex(0xF2B824), Hex(0xC98A16), Grain::Smooth, 0.34f); // Oilskin.
		s.Matters[MCloth].Wear = 0.5f;
		s.Matters[MCloth].Grime = 0.8f;
		s.Eyes = { .Iris = Hex(0xE8C447), .White = Hex(0xF3E8C6), .IrisSize = 0.8f, .PupilSize = 0.4f, .Shape = 2 };
		const Flesh f{ .ChestW = 0.255f, .ChestD = 0.195f, .WaistW = 0.23f, .WaistD = 0.185f, .HipW = 0.215f, .HipD = 0.17f, .Belly = 0.07f, .Neck = 0.1f, .Shoulder = 0.112f, .Arm = 0.082f, .Fore = 0.076f, .Wrist = 0.056f, .Thigh = 0.112f, .Knee = 0.076f, .Calf = 0.082f,
			.Shank = 0.062f, .Hand = 0.066f, .Boot = 0.072f, .Sleeve = 0.62f, .Leg = 0.8f, .Sock = 0.62f, .Loose = 1.1f, .Muscle = 0.7f };
		Dress(c, f);

		// --- Head: a smooth bulging dome, a brow like a cliff, no mouth to be seen for the beard.
		s.Begin(0.014f, 1.5f, 0.016f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.13f, 0.02f }, { 0.135f, 0.15f, 0.15f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.05f }, { 0, 0.05f, -0.04f }, { 0.12f, 0.085f, 0.11f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.035f, .Both = true }, { 0.064f, 0.168f, -0.108f }, { 0.052f, 0.022f, 0.036f }, Tilt(0, -20, 10));
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.03f }, { 0, 0.09f, -0.135f }, { 0.036f, 0.05f, 0.05f }); // A nose, nearly.
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Both = true }, { 0.088f, 0.075f, -0.09f }, { 0.04f, 0.032f, 0.045f });
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.01f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.012f), { 0.04f, 0.036f, 0.034f });
		s.Cut();

		// The beard. Paler underneath, with suckers.
		s.Begin(0.0135f, 1.0f, 0.004f);

		for (std::size_t t = 0; t < 3; ++t)
		{
			const Chain& chain = s.Bones.Chains[t * 2];
			const float thick = t == 0 ? 0.048f : t == 1 ? 0.05f : 0.042f;
			std::vector<Stop> stops;

			for (std::size_t j = 0; j < chain.Points.size(); ++j)
			{
				const glm::vec3 p = chain.Points[j] / b.HeadSize;
				stops.push_back({ p, thick * (1.0f - 0.27f * static_cast<float>(j)), -1.0f, chain.First + static_cast<int>(std::min<std::size_t>(j, 2)) });
			}

			const glm::vec3 last = chain.Points.back() / b.HeadSize;
			const glm::vec3 way = last - chain.Points[2] / b.HeadSize;
			stops.push_back({ last + glm::vec3(way.x * 0.25f + 0.02f, 0.035f, way.z * 0.5f), thick * 0.13f, -1.0f, chain.First + 2 });
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true }, stops);

			for (int i = 0; i < 7; ++i)
			{
				const float at = 0.45f + 0.42f * static_cast<float>(i);
				const std::size_t j = std::min(static_cast<std::size_t>(at), stops.size() - 2);
				const float n = at - static_cast<float>(j);
				const glm::vec3 p = glm::mix(stops[j].At, stops[j + 1].At, n);
				const float r = glm::mix(stops[j].R, stops[j + 1].R, n);
				s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.004f, .Both = true, .Extra = stops[j].On, .Hug = 0.0f }, p + glm::vec3(-0.25f * r, -0.1f * r, -0.88f * r), glm::vec3(r * 0.42f, r * 0.42f, r * 0.3f));
			}
		}

		Eyes(c, { .Radius = 0.034f, .Turn = 16.0f, .Lid = MSkin, .BrowThick = 0.0f });

		// --- The sou'wester.
		s.Begin(0.0165f, 1.1f, 0.004f);
		s.Hull({ .On = Head, .Of = MCloth, .Soft = 0.01f, .Rough = Relief::Dents, .Amount = 0.006f, .Often = 1.0f }, { { { 0, 0.17f, 0.012f }, 0.162f, 0.172f }, { { 0, 0.25f, 0.018f }, 0.145f, 0.155f }, { { 0, 0.305f, 0.02f }, 0.098f, 0.105f }, { { 0, 0.33f, 0.02f }, 0.035f, 0.035f } }, 2.2f);
		s.Ball({ .On = Head, .Of = MCloth, .Soft = 0.015f }, { 0, 0.335f, 0.02f }, { 0.022f, 0.014f, 0.022f });
		// Its brim: short in front, long and low behind.
		s.Disc({ .On = Head, .Of = MCloth, .Soft = 0.03f }, { 0, 0.178f, -0.005f }, 0.205f, 0.012f, 0.012f, Tilt(-5.0f));
		s.Ball({ .On = Head, .Of = MCloth, .Soft = 0.03f }, { 0, 0.135f, 0.17f }, { 0.165f, 0.022f, 0.17f }, Tilt(26.0f));
		s.Ring({ .On = Head, .Of = MLeather, .Soft = 0.004f }, { 0, 0.198f, 0.013f }, 0.158f, 0.0125f, Tilt(-3.0f), 1.6f);
		s.Matters[MLeather] = Make(Hex(0x2B2F36), Hex(0x4B5058), Grain::Canvas, 0.8f);

		// --- An open oilskin over the shirt: its skirts swing behind.
		s.Begin(0.0185f, 0.8f, 0.03f);
		s.Groups.back().Over = true;
		const Brush oil{ .On = Pelvis, .Of = MCloth, .Soft = 0.03f, .Rough = Relief::Drape, .Amount = 0.011f, .Often = 0.7f };
		const int right = s.Bones.Chains[6].First;
		const int left = s.Bones.Chains[7].First;
		const float chest = b.Waist + b.Belly;

		for (const bool other : { false, true })
		{
			const float x = other ? -1.0f : 1.0f;
			const int tail = other ? left : right;
			s.Hull(oil, { { { x * 0.03f, chest + b.Bust * 0.98f, 0.02f }, 0.14f, 0.125f, Chest }, { { x * 0.04f, chest + b.Bust * 0.72f, 0.018f }, 0.225f, 0.195f, Chest }, { { x * 0.045f, chest + 0.05f, 0.02f }, 0.268f, 0.225f, Chest }, { { x * 0.045f, b.Waist * 0.6f, 0.022f }, 0.246f, 0.218f, Spine }, { { x * 0.05f, hip - 0.02f, 0.03f }, 0.255f, 0.222f, tail }, { { x * 0.065f, hip - 0.2f, 0.05f }, 0.295f, 0.265f, tail }, { { x * 0.075f, hip - 0.37f, 0.075f }, 0.315f, 0.285f, tail + 1 } }, 2.3f, true);
		}

		s.Hull({ .On = ArmR, .Of = MCloth, .Soft = 0.035f, .Both = true, .Rough = Relief::Folds, .Amount = 0.009f, .Often = 1.3f }, { { { 0, 0.03f, 0 }, 0.125f }, { { 0, -b.UpperArm * 0.5f, 0 }, 0.118f }, { { 0, -b.UpperArm * 0.82f, 0 }, 0.126f } }, 2.0f);
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.02f }, { 0, 0.05f, -0.42f }, { 0.155f, 0.8f, 0.36f }, 0.05f);
		s.Cut();
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.01f }, { 0, hip - 0.26f, 0.35f }, { 0.012f, 0.24f, 0.3f }, 0.01f);
		s.Cut();

		// Buckles, a rope for a belt, a hook on it.
		s.Begin(0.012f, 0.9f, 0.01f);
		s.Matters[MExtra] = Make(Hex(0xB99B6B), Hex(0x8A6D44), Grain::Wool, 0.9f);
		s.Ring({ .On = Pelvis, .Of = MExtra, .Soft = 0.006f }, { 0, b.Waist * 0.25f, -0.018f }, 0.268f, 0.018f);
		s.Rod({ .On = Pelvis, .Of = MExtra, .Soft = 0.01f }, { 0.05f, 0.03f, -0.28f }, { 0.075f, -0.14f, -0.27f }, 0.015f, 0.018f);
		s.Rod({ .On = Pelvis, .Of = MExtra, .Soft = 0.01f }, { 0.05f, 0.03f, -0.28f }, { 0.02f, -0.1f, -0.275f }, 0.015f, 0.018f);
		s.Tube({ .On = Pelvis, .Of = MMetal, .Soft = 0.002f }, { { { 0.29f, 0.02f, -0.02f }, 0.013f }, { { 0.3f, -0.09f, -0.02f }, 0.013f }, { { 0.3f, -0.15f, -0.055f }, 0.013f }, { { 0.3f, -0.13f, -0.11f }, 0.012f }, { { 0.3f, -0.08f, -0.115f }, 0.005f } });
		PaintKit(c, team, Part::Captain, away, f);
		(void)k;
		return c;
	}

	Character MakeVixa(int team, bool away)
	{
		const Build b{ .Thigh = 0.43f, .Shin = 0.43f, .Ankle = 0.095f, .HipWide = 0.095f, .Waist = 0.12f, .Belly = 0.15f, .Bust = 0.2f, .Neck = 0.075f, .ShoulderWide = 0.165f, .ShoulderUp = 0.12f, .UpperArm = 0.26f, .Forearm = 0.255f, .Palm = 0.08f,
			.Instep = 0.145f, .Toes = 0.095f, .Heel = 0.075f, .Eye = { 0.056f, 0.095f, -0.085f }, .HeadUp = 0.11f, .HeadRadius = 0.14f, .BodyRadius = 0.13f, .HandRadius = 0.045f, .HeadSize = 1.22f, .Hunch = 4.0f, .Stoop = 5.0f, .ArmsOut = 6.0f, .LegsOut = 1.0f };
		std::vector<Chain> chains;
		chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.0f, 0.09f }, { 0, -0.03f, 0.23f }, { 0, 0.05f, 0.38f }, { 0, 0.19f, 0.49f }, { 0, 0.35f, 0.52f } }, .Stiff = 55.0f, .Damp = 5.0f, .Weight = 0.15f, .Most = 0.8f, .Alive = Chain::Life::Wave });

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Head, .Points = { { side * 0.07f, 0.185f, 0.02f }, { side * 0.1f, 0.28f, 0.03f }, { side * 0.125f, 0.38f, 0.045f } }, .Stiff = 160.0f, .Damp = 9.0f, .Weight = 0.1f, .Most = 0.5f, .Alive = Chain::Life::Ear });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 1.1f, .ArmSwing = 1.1f, .Stride = 1.1f, .Lean = 1.2f, .Sway = 1.1f, .Knees = 1.15f, .Wide = 0.75f, .Idle = 3, .Party = 2 };
		s.Matters[MSkin] = Make(Hex(0xE8742A), Hex(0xFFB060), Grain::Fur, 0.72f, 0.0f, 0.8f, 0.55f);
		s.Matters[MSkin].Grime = 0.25f;
		s.Matters[MSkin2] = Make(Hex(0xF5EBDD), Hex(0xFFFFFF), Grain::Fur, 0.75f, 0.0f, 0.8f, 0.5f);
		s.Matters[MSkin2].Grime = 0.25f;
		s.Matters[MDark] = Make(Hex(0x2A1A20), Hex(0x4A3038), Grain::Fur, 0.7f, 0.0f, 0.8f, 0.5f);
		s.Matters[MCloth] = Make(Hex(0x1C1A2C), Hex(0x2E2B45), Grain::Smooth, 0.42f);
		s.Matters[MCloth].Wear = 0.5f;
		s.Matters[MGlow].Color = Hex(0x40F2FF);
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0x40F2FF), .White = Hex(0x10242C), .IrisSize = 0.7f, .PupilSize = 0.3f, .Shape = 1, .Glow = 0.8f };
		const Flesh f{ .ChestW = 0.148f, .ChestD = 0.108f, .WaistW = 0.105f, .WaistD = 0.085f, .HipW = 0.135f, .HipD = 0.108f, .Neck = 0.052f, .Shoulder = 0.062f, .Arm = 0.046f, .Fore = 0.044f, .Wrist = 0.032f, .Thigh = 0.086f, .Knee = 0.053f, .Calf = 0.057f,
			.Shank = 0.037f, .Hand = 0.044f, .Boot = 0.052f, .Sleeve = 0.45f, .Leg = 0.52f, .Sock = 0.86f, .Loose = 0.55f, .Hands = MDark, .Cell = 0.02f, .FineCell = 0.0115f, .Muscle = 0.35f };
		Dress(c, f);

		// --- Head.
		s.Begin(0.0125f, 1.6f, 0.012f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.105f, 0.0f }, { 0.118f, 0.105f, 0.112f });
		s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.05f }, { { { 0, 0.085f, -0.05f }, 0.07f }, { { 0, 0.06f, -0.14f }, 0.043f }, { { 0, 0.05f, -0.215f }, 0.025f } });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Extra = Jaw }, { 0, 0.028f, -0.1f }, { 0.042f, 0.026f, 0.085f }, Tilt(5.0f));
		// White cheeks, combed out to points.
		s.Blade({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 3.0f }, { 0.055f, 0.07f, -0.045f }, { 0.185f, 0.02f, 0.03f }, { 0.2f, 0.9f, 0.1f }, 0.055f, 0.012f, 0.04f);
		s.Blade({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 3.0f }, { 0.045f, 0.05f, -0.03f }, { 0.13f, -0.05f, 0.02f }, { 0.9f, 0.5f, 0.1f }, 0.05f, 0.01f, 0.04f);
		s.Ball({ .On = Head, .Of = MSkin2 }, { 0, 0.02f, -0.13f }, { 0.075f, 0.043f, 0.15f });
		s.Tint(0.012f);
		s.Ball({ .On = Head, .Of = MDark, .Soft = 0.006f }, { 0, 0.062f, -0.236f }, { 0.018f, 0.014f, 0.015f });
		CutMouth(c, { 0, 0.028f, -0.19f }, 0.036f, 0.006f, 0.02f, 0.085f);
		// A quiff between the ears.
		s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 3.0f }, { { { 0, 0.19f, -0.05f }, 0.045f }, { { 0.012f, 0.245f, -0.05f }, 0.036f }, { { 0.035f, 0.285f, -0.02f }, 0.02f }, { { 0.06f, 0.29f, 0.03f }, 0.006f } });

		s.Begin(0.0135f, 1.2f, 0.006f);
		const int ear = s.Bones.Chains[1].First;
		s.Hull({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true, .Extra = ear }, { { { 0.062f, 0.15f, 0.015f }, 0.05f, 0.04f }, { { 0.074f, 0.215f, 0.018f }, 0.057f, 0.036f }, { { 0.098f, 0.3f, 0.026f }, 0.041f, 0.026f }, { { 0.124f, 0.385f, 0.036f }, 0.014f, 0.012f }, { { 0.13f, 0.405f, 0.038f }, 0.006f, 0.006f } }, 2.0f);
		s.Ball({ .On = Head, .Of = MDark, .Both = true, .Extra = ear }, { 0.126f, 0.385f, 0.034f }, { 0.08f, 0.085f, 0.08f });
		s.Tint(0.012f);
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.01f, .Both = true, .Extra = ear }, { 0.082f, 0.245f, -0.02f }, { 0.036f, 0.085f, 0.032f }, Tilt(3, 0, -15));
		s.Cut();

		Eyes(c, { .Radius = 0.03f, .Turn = 18.0f, .Lid = MSkin, .BrowThick = 0.0f });

		// The visor: one band of light from temple to temple, in a dark frame.
		s.Begin(0.0105f, 1.3f, 0.004f);
		const glm::mat3 level = Tilt(7.0f);
		s.Hull({ .On = Head, .Of = MCloth, .Soft = 0.004f }, { { { 0, 0.074f, -0.012f }, 0.123f, 0.118f }, { { 0, 0.1f, -0.014f }, 0.131f, 0.13f }, { { 0, 0.13f, -0.01f }, 0.124f, 0.122f } }, 2.0f, true);
		s.Slab({ .On = Head, .Of = MCloth, .Soft = 0.01f }, { 0, 0.1f, 0.2f }, { 0.3f, 0.2f, 0.2f }, 0.03f);
		s.Cut();
		s.Slab({ .On = Head, .Of = MGlow }, { 0, 0.102f, -0.12f }, { 0.12f, 0.0155f, 0.13f }, 0.012f, level);
		s.Raise(0.003f, 0.003f);
		s.Disc({ .On = Head, .Of = MMetal, .Soft = 0.003f, .Both = true }, { 0.129f, 0.1f, 0.0f }, 0.021f, 0.011f, 0.005f, Tilt(0, 0, 90));
		s.Matters[MMouth].Color = Hex(0x3A1014);

		// --- The brush of a tail.
		s.Begin(0.0195f, 1.0f, 0.02f);
		const Chain& tail = s.Bones.Chains[0];
		const Brush fluff{ .On = Pelvis, .Of = MSkin, .Soft = 0.02f, .Rough = Relief::Tufts, .Amount = 0.017f, .Often = 1.3f };
		s.Tube(fluff, { { tail.Points[0] + glm::vec3(0, 0, -0.03f), 0.035f, -1.0f, Pelvis }, { tail.Points[1], 0.062f, -1.0f, tail.First }, { tail.Points[2], 0.1f, -1.0f, tail.First + 1 }, { tail.Points[3], 0.112f, -1.0f, tail.First + 2 }, { tail.Points[4], 0.07f, -1.0f, tail.First + 3 }, { tail.Points[4] + glm::vec3(0, 0.12f, -0.02f), 0.012f, -1.0f, tail.First + 3 } });
		s.Ball({ .On = Pelvis, .Of = MSkin2, .Rough = Relief::Tufts, .Amount = 0.03f, .Often = 1.6f }, { 0, 0.42f, 0.515f }, { 0.15f, 0.155f, 0.15f });
		s.Tint(0.015f);

		// --- The courier: a cropped jacket, a bag across it, lit piping.
		s.Begin(0.0155f, 1.0f, 0.016f);
		s.Groups.back().Over = true;
		const float chest = b.Waist + b.Belly;
		s.Hull({ .On = Pelvis, .Of = MCloth, .Soft = 0.02f, .Rough = Relief::Folds, .Amount = 0.006f, .Often = 1.4f }, { { { 0, chest - 0.055f, 0.002f }, f.ChestW + 0.012f, f.ChestD + 0.016f, Spine }, { { 0, chest + 0.03f, 0.0f }, f.ChestW + 0.027f, f.ChestD + 0.028f, Chest }, { { 0, chest + b.Bust * 0.6f, 0.002f }, f.ChestW + 0.018f, f.ChestD + 0.022f, Chest }, { { 0, chest + b.Bust * 0.97f, 0.008f }, 0.096f, 0.088f, Chest } }, 2.4f, true);
		s.Hull({ .On = Neck, .Of = MCloth, .Soft = 0.016f }, { { { 0, -0.03f, 0.008f }, 0.1f, 0.096f }, { { 0, 0.05f, 0.012f }, 0.093f, 0.09f } }, 2.0f, true);
		s.Slab({ .On = Chest, .Of = MCloth, .Soft = 0.012f }, { 0, 0.09f, -0.2f }, { 0.052f, 0.3f, 0.14f }, 0.02f);
		s.Cut();
		s.Hull({ .On = ArmR, .Of = MCloth, .Soft = 0.03f, .Both = true, .Rough = Relief::Folds, .Amount = 0.007f, .Often = 1.9f }, { { { 0, 0.02f, 0 }, 0.082f }, { { 0, -b.UpperArm * 0.35f, 0 }, 0.066f }, { { 0, -b.UpperArm * 0.62f, 0 }, 0.069f } }, 2.0f);
		s.Ring({ .On = ArmR, .Of = MGlow, .Soft = 0.002f, .Both = true, .Hug = 0.0f }, { 0, -b.UpperArm * 0.55f, 0 }, 0.066f, 0.0085f);
		s.Tube({ .On = Chest, .Of = MLeather, .Soft = 0.003f }, { { { -0.17f, -0.23f, 0.03f }, 0.012f, -1.0f, Pelvis }, { { -0.09f, -0.09f, -0.145f }, 0.012f, -1.0f, Spine }, { { 0.03f, 0.07f, -0.15f }, 0.012f }, { { 0.11f, b.Bust * 0.98f, -0.03f }, 0.012f }, { { 0.08f, b.Bust * 0.8f, 0.12f }, 0.012f }, { { -0.06f, 0.0f, 0.155f }, 0.012f }, { { -0.17f, -0.22f, 0.06f }, 0.012f, -1.0f, Pelvis } });
		s.Matters[MLeather] = Make(Hex(0x35D3DF), Hex(0x1F8791), Grain::Canvas, 0.7f);
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.004f }, { -0.2f, 0.0f, 0.045f }, { 0.045f, 0.085f, 0.105f }, 0.022f, Tilt(0, 0, -8));
		s.Slab({ .On = Pelvis, .Of = MLeather }, { -0.245f, 0.04f, 0.045f }, { 0.04f, 0.05f, 0.11f }, 0.012f, Tilt(0, 0, -8));
		s.Raise(0.006f, 0.004f);
		s.Slab({ .On = Pelvis, .Of = MGlow }, { -0.25f, 0.0f, 0.045f }, { 0.04f, 0.008f, 0.06f }, 0.004f, Tilt(0, 0, -8));
		s.Raise(0.004f, 0.003f);
		PaintKit(c, team, Part::Captain, away, f,
			[b](const Spot& spot, Surface& t, int)
			{
				// Dark stockings of fur up the forearms.
				if (spot.Of == MSkin && (spot.Joint == ArmL || spot.Joint == ArmR))
				{
					const float d = -spot.On.y - b.UpperArm * 1.05f + 0.03f * (Noise(spot.On * 60.0f) - 0.5f);
					t.Color = glm::mix(t.Color, Hex(0x2A1A20) * (0.7f + 0.6f * t.Color.r), SmoothStep(-0.012f, 0.03f, d));
				}

				// Lit seams on the jacket's back.
				if (spot.Of == MCloth && spot.At.z > 0.08f && spot.Joint != Head)
				{
					const float zig = std::abs(std::abs(spot.At.x) + (spot.At.y - 1.38f) * 0.8f) - 0.004f;
					t.Glow = glm::mix(t.Glow, Hex(0xFF2E86), SmoothStep(0.002f, -0.002f, zig));
					t.Color = glm::mix(t.Color, Hex(0xFF2E86), SmoothStep(0.002f, -0.002f, zig));
				}
			});
		return c;
	}

	Character MakeMort(int team, bool away)
	{
		const Build b{ .Thigh = 0.5f, .Shin = 0.5f, .Ankle = 0.1f, .HipWide = 0.09f, .Waist = 0.13f, .Belly = 0.17f, .Bust = 0.24f, .Neck = 0.11f, .ShoulderWide = 0.195f, .ShoulderUp = 0.16f, .UpperArm = 0.33f, .Forearm = 0.33f, .Palm = 0.115f,
			.Instep = 0.175f, .Toes = 0.12f, .Heel = 0.085f, .Eye = { 0.04f, 0.125f, -0.078f }, .HeadUp = 0.15f, .HeadRadius = 0.15f, .BodyRadius = 0.13f, .HandRadius = 0.05f, .HeadSize = 1.16f, .Hunch = 13.0f, .Stoop = 7.0f, .ArmsOut = 6.0f, .LegsOut = 2.0f };
		const float waist = b.Waist * 0.5f;
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Pelvis, .Points = Along({ side * 0.07f, waist, 0.085f }, { side * 0.012f, -0.19f, 0.03f }, { 0, 0, 0.05f }, 3), .Stiff = 38.0f, .Damp = 4.0f, .Weight = 0.35f, .Most = 0.9f, .Legs = 0.115f });
		}

		chains.push_back({ .Root = Neck, .Points = Along({ -0.06f, 0.0f, 0.07f }, { -0.02f, -0.13f, 0.05f }, { 0, 0, 0 }, 3), .Stiff = 30.0f, .Damp = 3.5f, .Weight = 0.4f, .Most = 1.1f });
		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.75f, .ArmSwing = 0.8f, .Stride = 1.2f, .Lean = 1.1f, .Sway = 0.7f, .Knees = 1.1f, .Wide = 0.7f, .Idle = 4, .Party = 3 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0xC4CBB4), Hex(0x84917F), Grain::Skin, 0.58f, 0.0f, 1.2f, 1.6f);
		s.Matters[MSkin].Grime = 0.8f;
		s.Matters[MCloth] = Make(Hex(0x1D1924), Hex(0x35303F), Grain::Canvas, 0.86f);
		s.Matters[MCloth].Wear = 0.6f;
		s.Matters[MCloth].Grime = 0.2f;
		s.Matters[MLeather] = Make(glm::mix(k.Shirt, glm::vec3(0.1f), 0.1f), k.Shirt * 0.5f, Grain::Wool, 0.9f);
		s.Matters[MHair] = Make(Hex(0x8E93A0), Hex(0xD6D9DE), Grain::Fur, 0.8f);
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0x8CFF6B), .White = Hex(0x10140C), .IrisSize = 0.42f, .PupilSize = 0.12f, .Glow = 1.0f };
		const Flesh f{ .ChestW = 0.165f, .ChestD = 0.105f, .WaistW = 0.112f, .WaistD = 0.08f, .HipW = 0.125f, .HipD = 0.092f, .Neck = 0.043f, .Shoulder = 0.058f, .Arm = 0.037f, .Fore = 0.036f, .Wrist = 0.027f, .Thigh = 0.064f, .Knee = 0.048f, .Calf = 0.047f,
			.Shank = 0.033f, .Hand = 0.044f, .Boot = 0.05f, .Sleeve = 0.0f, .Leg = 0.62f, .Sock = 0.82f, .Loose = 1.1f, .Cell = 0.021f, .FineCell = 0.0115f, .Muscle = 0.0f };
		Dress(c, f);

		// --- A long face: hollow cheeks, a hook of a nose, eyes far back in the dark.
		s.Begin(0.0115f, 1.7f, 0.014f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.145f, 0.0f }, { 0.088f, 0.115f, 0.102f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.045f, .Extra = Jaw }, { 0, 0.02f, -0.045f }, { 0.052f, 0.065f, 0.052f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Extra = Jaw }, { 0, -0.032f, -0.078f }, { 0.03f, 0.024f, 0.024f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.025f, .Both = true }, { 0.056f, 0.09f, -0.06f }, { 0.026f, 0.018f, 0.032f }, Tilt(0, -25, -12));
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.035f, .Both = true }, { 0.068f, 0.045f, -0.052f }, { 0.024f, 0.036f, 0.03f });
		s.Cut();
		s.Ball({ .On = Head, .Of = MDark, .Soft = 0.028f, .Both = true }, b.Eye + glm::vec3(0.002f, -0.002f, -0.022f), { 0.033f, 0.03f, 0.036f });
		s.Cut();
		s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.018f }, { { { 0, 0.128f, -0.086f }, 0.015f }, { { 0, 0.092f, -0.128f }, 0.0185f }, { { 0, 0.052f, -0.132f }, 0.013f }, { { 0, 0.036f, -0.122f }, 0.006f } });
		CutMouth(c, { 0, 0.008f, -0.1f }, 0.045f, 0.0075f, 0.004f, 0.035f);
		s.Blade({ .On = Head, .Of = MSkin, .Soft = 0.012f, .Both = true }, { 0.08f, 0.1f, 0.01f }, { 0.118f, 0.17f, 0.035f }, { 0.2f, -0.3f, 0.9f }, 0.024f, 0.012f, 0.012f);
		// Side whiskers.
		s.Tube({ .On = Head, .Of = MHair, .Soft = 0.012f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 4.0f }, { { { 0.076f, 0.17f, 0.005f }, 0.024f }, { { 0.084f, 0.09f, -0.014f }, 0.028f }, { { 0.09f, 0.03f, -0.03f }, 0.024f }, { { 0.106f, -0.012f, -0.04f }, 0.007f } });
		s.Tube({ .On = Head, .Of = MHair, .Soft = 0.02f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 4.0f }, { { { 0.05f, 0.16f, 0.07f }, 0.05f }, { { 0.06f, 0.06f, 0.095f }, 0.04f }, { { 0.075f, -0.02f, 0.115f }, 0.012f } });
		s.Begin(0.007f, 1.0f, 0.002f);
		TeethRow(c, { 0, 0.008f, -0.093f }, 0.036f, 0.013f, 0.004f, 0.025f, 6, false);
		Eyes(c, { .Radius = 0.021f, .Turn = 6.0f, .Lid = MDark, .Brow = MHair, .BrowThick = 0.008f, .BrowLong = 1.9f, .BrowUp = 1.9f, .Slant = 12.0f });

		// --- The hat, dented, a band of the club's colour, a feather.
		s.Begin(0.0165f, 1.0f, 0.004f);
		const Brush silk{ .On = Head, .Of = MCloth, .Soft = 0.012f, .Rough = Relief::Dents, .Amount = 0.007f, .Often = 0.8f };
		s.Hull(silk, { { { 0, 0.222f, 0.006f }, 0.103f, 0.112f }, { { 0.004f, 0.32f, 0.012f }, 0.095f, 0.103f }, { { 0.016f, 0.45f, 0.022f }, 0.102f, 0.11f }, { { 0.026f, 0.54f, 0.03f }, 0.118f, 0.126f } }, 2.0f);
		s.Disc({ .On = Head, .Of = MCloth, .Soft = 0.012f }, { 0, 0.222f, 0.004f }, 0.186f, 0.011f, 0.011f, Tilt(-4.0f, 0.0f, 3.0f));
		s.Ring({ .On = Head, .Of = MCloth, .Soft = 0.006f }, { 0, 0.226f, 0.004f }, 0.18f, 0.0125f, Tilt(-4.0f, 0.0f, 3.0f));
		s.Hull({ .On = Head, .Of = MAccent }, { { { 0, 0.24f, 0.006f }, 0.16f }, { { 0, 0.282f, 0.006f }, 0.16f } });
		s.Raise(0.004f, 0.004f);
		s.Matters[MAccent] = Make(k.Shirt, k.Shirt, Grain::Rib, 0.7f);
		s.Begin(0.0105f, 1.0f, 0.004f);
		s.Tube({ .On = Head, .Of = MGlow, .Soft = 0.003f }, { { { 0.108f, 0.235f, 0.02f }, 0.009f }, { { 0.128f, 0.32f, 0.04f }, 0.021f }, { { 0.15f, 0.41f, 0.075f }, 0.02f }, { { 0.185f, 0.475f, 0.125f }, 0.006f } });
		s.Matters[MGlow].Glow = 0.35f;

		// --- Tailcoat: cut away in front, long behind.
		s.Begin(0.018f, 0.95f, 0.025f);
		s.Groups.back().Over = true;
		const float chest = b.Waist + b.Belly;
		const Brush coat{ .On = Pelvis, .Of = MCloth, .Soft = 0.016f, .Rough = Relief::Drape, .Amount = 0.008f, .Often = 0.9f };
		s.Hull(coat, { { { 0, waist - 0.03f, 0.008f }, f.WaistW + 0.03f, f.WaistD + 0.034f, Pelvis }, { { 0, b.Waist + 0.04f, 0.008f }, f.WaistW + 0.034f, f.WaistD + 0.036f, Spine }, { { 0, chest + 0.03f, 0.005f }, f.ChestW + 0.024f, f.ChestD + 0.028f, Chest }, { { 0, chest + b.Bust * 0.6f, 0.005f }, f.ChestW + 0.018f, f.ChestD + 0.022f, Chest }, { { 0, chest + b.Bust * 0.96f, 0.01f }, 0.09f, 0.082f, Chest } }, 2.3f, true);
		s.Rod({ .On = Chest, .Of = MCloth, .Soft = 0.03f, .Both = true }, { f.Neck * 0.75f, b.Bust * 0.95f, 0.012f }, { b.ShoulderWide * 0.92f, b.ShoulderUp + f.Shoulder * 0.35f, 0.004f }, f.Neck * 0.62f + 0.024f, f.Shoulder * 0.72f + 0.024f);
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.012f }, { 0, chest - 0.08f, -0.2f }, { 0.078f, 0.36f, 0.16f }, 0.03f);
		s.Cut();

		for (std::size_t t = 0; t < 2; ++t)
		{
			const Chain& tail = s.Bones.Chains[t];
			const float x = t == 0 ? 1.0f : -1.0f;
			std::vector<Stop> stops;

			for (std::size_t j = 0; j < tail.Points.size(); ++j)
			{
				const float n = static_cast<float>(j) / 3.0f;
				stops.push_back({ tail.Points[j] + glm::vec3(x * 0.004f, 0, -0.012f), glm::mix(0.074f, 0.05f, n * n), glm::mix(0.042f, 0.015f, std::sqrt(n)), tail.First + static_cast<int>(std::min<std::size_t>(j, 2)) });
			}

			s.Hull(coat, stops, 3.0f);
		}

		s.Hull({ .On = ArmR, .Of = MCloth, .Soft = 0.03f, .Both = true, .Rough = Relief::Folds, .Amount = 0.008f, .Often = 1.6f },
			{ { { 0, 0.03f, 0 }, 0.075f }, { { 0, -b.UpperArm * 0.5f, 0 }, 0.056f }, { { 0, -b.UpperArm, 0 }, 0.054f, -1.0f, ForearmR }, { { 0, -b.UpperArm - b.Forearm * 0.5f, 0 }, 0.05f, -1.0f, ForearmR }, { { 0, -b.UpperArm - b.Forearm * 0.86f, 0 }, 0.057f, -1.0f, ForearmR } }, 2.0f);
		s.Ball({ .On = ArmR, .Of = MCloth, .Soft = 0.03f, .Both = true }, { 0.0f, 0.028f, 0 }, { 0.074f, 0.052f, 0.07f });
		// Lapels.
		s.Blade({ .On = Chest, .Of = MLeather, .Soft = 0.006f, .Both = true }, { 0.035f, b.Bust * 0.98f, -0.085f }, { 0.085f, -0.07f, -0.142f }, { 1, 0.2f, 0.2f }, 0.03f, 0.03f, 0.014f);
		s.Begin(0.011f, 0.8f, 0.004f);
		Rivets(c, { .On = Spine, .Of = MMetal, .Soft = 0.002f, .Both = true }, { { 0.1f, 0.03f, -0.105f }, { 0.108f, 0.1f, -0.112f } }, 0.0115f);

		// The scarf.
		s.Begin(0.015f, 0.9f, 0.012f);
		s.Matters[MExtra] = Make(k.Shirt, k.Shirt * 0.7f, Grain::Wool, 0.92f);
		s.Matters[MExtra].Grime = 0.3f;
		s.Ring({ .On = Neck, .Of = MExtra, .Soft = 0.015f, .Rough = Relief::Folds, .Amount = 0.006f, .Often = 2.0f }, { 0, 0.018f, 0.004f }, 0.066f, 0.034f, Tilt(-10.0f), 1.3f);
		s.Ring({ .On = Neck, .Of = MExtra, .Soft = 0.015f }, { 0, 0.055f, 0.0f }, 0.055f, 0.028f, Tilt(8.0f), 1.2f);
		const Chain& scarf = s.Bones.Chains[2];
		s.Hull({ .On = Neck, .Of = MExtra, .Soft = 0.012f, .Rough = Relief::Drape, .Amount = 0.005f, .Often = 1.2f }, { { scarf.Points[0], 0.04f, 0.022f, scarf.First }, { scarf.Points[1], 0.05f, 0.018f, scarf.First }, { scarf.Points[2], 0.054f, 0.017f, scarf.First + 1 }, { scarf.Points[3], 0.058f, 0.016f, scarf.First + 2 } }, 3.0f);
		PaintKit(c, team, Part::Captain, away, f,
			[k](const Spot& spot, Surface& t, int)
			{
				if (spot.Of == MExtra)
				{
					// Club scarf: bars.
					const float bar = std::sin(spot.On.y * 75.0f);
					t.Color = glm::mix(t.Color, k.Trim * (0.4f + 0.7f * glm::length(t.Color) / std::max(glm::length(k.Shirt), 0.1f)), SmoothStep(0.1f, 0.3f, bar) * (spot.On.y < -0.05f ? 1.0f : 0.0f));
				}
			});
		return c;
	}

} // namespace SuperStrikers::Art
