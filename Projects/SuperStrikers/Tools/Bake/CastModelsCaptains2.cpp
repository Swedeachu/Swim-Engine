#include "Tools/Bake/CastModelsKit.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>

// Captains 5 to 8: the smith, the drummer, the yeti and the scientist.
namespace SuperStrikers::Art
{

	namespace
	{

		// Cracks in stone or ice: 0 in one, growing away from it.
		float Crack(const glm::vec3& p)
		{
			const glm::vec3 q = p + 0.05f * glm::vec3(Noise(p * 9.0f), Noise(p * 9.0f + 31.0f), Noise(p * 9.0f + 67.0f));
			return std::abs(Cloud(q * 7.5f, 2) - 0.5f);
		}

	} // namespace

	Character MakeEmber(int team, bool away)
	{
		const Build b{ .Thigh = 0.38f, .Shin = 0.39f, .Ankle = 0.115f, .HipWide = 0.125f, .Waist = 0.13f, .Belly = 0.19f, .Bust = 0.27f, .Neck = 0.07f, .ShoulderWide = 0.3f, .ShoulderUp = 0.17f, .UpperArm = 0.31f, .Forearm = 0.33f, .Palm = 0.125f,
			.Instep = 0.165f, .Toes = 0.105f, .Heel = 0.095f, .Eye = { 0.05f, 0.105f, -0.1f }, .HeadUp = 0.11f, .HeadRadius = 0.15f, .BodyRadius = 0.21f, .HandRadius = 0.085f, .HeadSize = 1.1f, .Hunch = 9.0f, .Stoop = 6.0f, .ArmsOut = 13.0f, .LegsOut = 3.0f };
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Pelvis, .Points = Along({ side * 0.09f, 0.03f, -0.2f }, { side * 0.006f, -0.17f, -0.01f }, { 0, 0, 0 }, 2), .Stiff = 60.0f, .Damp = 5.0f, .Weight = 0.45f, .Most = 0.9f });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.8f, .ArmSwing = 1.0f, .Stride = 0.95f, .Lean = 1.05f, .Sway = 1.1f, .Knees = 0.9f, .Wide = 1.25f, .Idle = 1, .Party = 4 };
		s.Matters[MSkin] = Make(Hex(0x2C2A2C), Hex(0x575052), Grain::Rock, 0.82f, 0.0f, 1.0f, 1.4f);
		s.Matters[MSkin].Grime = 0.3f;
		s.Matters[MSkin2] = s.Matters[MSkin];
		s.Matters[MGlow] = Make(Hex(0xFF7A1E), Hex(0xFFD060), Grain::Rock, 0.6f, 0.0f, 1.0f, 0.6f);
		s.Matters[MGlow].Glow = 1.0f;
		s.Matters[MGlow].Grime = 0.0f;
		s.Matters[MMetal] = Make(Hex(0x5B5A5C), Hex(0x33302F), Grain::Brushed, 0.45f, 1.0f, 1.2f, 1.2f);
		s.Matters[MMetal].Wear = 1.0f;
		s.Matters[MLeather] = Make(Hex(0x4A2A18), Hex(0x7A4A2A), Grain::Leather, 0.62f);
		s.Matters[MLeather].Wear = 1.0f;
		s.Matters[MMouth].Color = Hex(0xFF6A10);
		s.Matters[MMouth].Glow = 0.8f;
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0xFFF0A0), .White = Hex(0xFF8A20), .IrisSize = 0.55f, .PupilSize = 0.18f, .Glow = 1.0f };
		const Flesh f{ .ChestW = 0.25f, .ChestD = 0.165f, .WaistW = 0.185f, .WaistD = 0.14f, .HipW = 0.185f, .HipD = 0.145f, .Belly = 0.02f, .Neck = 0.095f, .Shoulder = 0.118f, .Arm = 0.09f, .Fore = 0.092f, .Wrist = 0.068f, .Thigh = 0.105f, .Knee = 0.074f, .Calf = 0.08f,
			.Shank = 0.058f, .Hand = 0.08f, .Boot = 0.068f, .Sleeve = 0.0f, .Leg = 0.72f, .Sock = 0.72f, .Loose = 0.9f, .Fingers = 3, .Muscle = 1.0f };
		Dress(c, f);
		const float chest = b.Waist + b.Belly;

		// --- Lumps of coal grown out of the shoulders and forearms.
		s.Begin(0.0175f, 0.9f, 0.012f);

		for (const auto& [on, at, r] : { std::tuple<Joint, glm::vec3, glm::vec3>{ ArmR, { 0.05f, 0.06f, 0.01f }, { 0.085f, 0.07f, 0.085f } }, { ArmR, { 0.075f, -0.02f, -0.045f }, { 0.06f, 0.06f, 0.055f } }, { ArmR, { 0.07f, -0.01f, 0.06f }, { 0.055f, 0.065f, 0.05f } },
				 { ForearmR, { 0.055f, -0.1f, 0.0f }, { 0.055f, 0.085f, 0.06f } }, { ForearmR, { 0.045f, -0.2f, 0.02f }, { 0.045f, 0.07f, 0.05f } } })
		{
			s.Ball({ .On = on, .Of = MSkin, .Soft = 0.012f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.02f, .Often = 1.1f }, at, r, Tilt(at.z * 400.0f, at.y * 300.0f, at.x * 500.0f));
		}

		// --- Head: an anvil of a jaw, a brow in a block, and the fire for hair.
		s.Begin(0.0135f, 1.5f, 0.012f);
		const Brush rock{ .On = Head, .Of = MSkin, .Soft = 0.022f, .Rough = Relief::Lumps, .Amount = 0.007f, .Often = 1.6f };
		s.Ball(rock, { 0, 0.13f, 0.01f }, { 0.12f, 0.115f, 0.125f });
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.03f }, { 0, 0.163f, -0.085f }, { 0.095f, 0.02f, 0.035f }, 0.018f, Tilt(14.0f));
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.022f, .Both = true }, { 0.075f, 0.075f, -0.07f }, { 0.03f, 0.024f, 0.035f }, 0.014f, Tilt(0, -22, 8));
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.02f }, { 0, 0.092f, -0.125f }, { 0.024f, 0.036f, 0.027f }, 0.014f, Tilt(-16.0f));
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.026f, .Extra = Jaw, .Rough = Relief::Lumps, .Amount = 0.007f, .Often = 1.6f }, { 0, 0.004f, -0.055f }, { 0.092f, 0.042f, 0.072f }, 0.026f, Tilt(4.0f));
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Extra = Jaw }, { 0, -0.018f, -0.125f }, { 0.052f, 0.026f, 0.022f }, 0.014f);
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.012f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.018f), { 0.032f, 0.024f, 0.032f });
		s.Cut();
		CutMouth(c, { 0, 0.036f, -0.13f }, 0.056f, 0.0095f, -0.006f, 0.03f);
		s.Begin(0.008f, 0.9f, 0.002f);
		TeethRow(c, { 0, 0.036f, -0.122f }, 0.045f, 0.016f, -0.006f, 0.025f, 5, true);
		s.Matters[MTeeth] = s.Matters[MMetal];
		Eyes(c, { .Radius = 0.027f, .Turn = 6.0f, .Lid = MSkin, .BrowThick = 0.0f });

		// The crest: shards of fire swept back, and a beard of the same.
		s.Begin(0.0145f, 1.1f, 0.006f);

		for (const auto& [at, tip, r] : { std::tuple<glm::vec3, glm::vec3, float>{ { 0, 0.2f, -0.07f }, { 0, 0.36f, -0.05f }, 0.045f }, { { 0, 0.22f, -0.005f }, { 0.01f, 0.45f, 0.055f }, 0.056f }, { { 0, 0.2f, 0.06f }, { -0.012f, 0.42f, 0.17f }, 0.055f }, { { 0, 0.15f, 0.105f }, { 0.01f, 0.29f, 0.26f }, 0.047f }, { { 0, 0.09f, 0.12f }, { 0, 0.14f, 0.27f }, 0.036f } })
		{
			const glm::vec3 half = glm::mix(at, tip, 0.45f) + glm::vec3(0, 0.012f, -0.02f);
			s.Tube({ .On = Head, .Of = MGlow, .Soft = 0.016f }, { { at, r }, { half, r * 0.72f }, { glm::mix(half, tip, 0.6f), r * 0.36f }, { tip, r * 0.08f } });
			s.Tube({ .On = Head, .Of = MGlow, .Soft = 0.016f, .Both = true }, { { at + glm::vec3(0.042f, -0.012f, 0.01f), r * 0.75f }, { half + glm::vec3(0.066f, -0.035f, 0.012f), r * 0.5f }, { tip * glm::vec3(1, 0.86f, 1) + glm::vec3(0.082f, 0, 0.018f), r * 0.08f } });
		}

		for (const glm::vec3& lick : { glm::vec3(0.0f, -0.035f, 0.13f), glm::vec3(0.042f, -0.03f, 0.11f), glm::vec3(0.08f, -0.012f, 0.085f) })
		{
			const float x = lick.x;
			const float y = lick.y;
			const float hang = lick.z;
			s.Tube({ .On = Head, .Of = MGlow, .Soft = 0.012f, .Both = x > 0.0f, .Extra = Jaw }, { { { x, y, -0.105f + x * 0.5f }, 0.03f }, { { x * 1.1f, y - hang * 0.5f, -0.125f + x * 0.5f }, 0.022f }, { { x * 1.2f, y - hang, -0.105f + x * 0.5f }, 0.004f } });
		}

		// --- The smith: an iron collar, a leather harness and a split apron, bracers, a hammer.
		s.Begin(0.0165f, 1.0f, 0.02f);
		s.Groups.back().Over = true;
		const int right = s.Bones.Chains[0].First;
		s.Hull({ .On = Pelvis, .Of = MLeather, .Soft = 0.01f }, { { { 0, 0.0f, 0.0f }, f.HipW + 0.028f, f.HipD + 0.028f }, { { 0, 0.085f, 0.0f }, f.HipW + 0.024f, f.HipD + 0.026f } }, 2.4f);
		s.Slab({ .On = Pelvis, .Of = MMetal, .Soft = 0.003f }, { 0, 0.043f, -0.178f }, { 0.058f, 0.046f, 0.014f }, 0.01f);
		s.Slab({ .On = Pelvis, .Of = MGlow, .Soft = 0.002f }, { 0, 0.043f, -0.192f }, { 0.03f, 0.008f, 0.006f }, 0.004f);

		for (std::size_t t = 0; t < 2; ++t)
		{
			const Chain& flap = s.Bones.Chains[t];
			const float x = t == 0 ? 1.0f : -1.0f;
			s.Hull({ .On = Pelvis, .Of = MLeather, .Soft = 0.01f, .Rough = Relief::Drape, .Amount = 0.007f, .Often = 0.8f }, { { flap.Points[0] + glm::vec3(0, 0.02f, 0.025f), 0.083f, 0.022f, Pelvis }, { flap.Points[1] + glm::vec3(x * 0.005f, 0, 0), 0.088f, 0.019f, right + static_cast<int>(t) * 2 }, { flap.Points[2] + glm::vec3(x * 0.01f, 0, 0), 0.08f, 0.017f, right + static_cast<int>(t) * 2 + 1 } }, 3.4f);
		}

		s.Tube({ .On = Chest, .Of = MLeather, .Soft = 0.004f }, { { { 0.15f, -0.19f, -0.13f }, 0.024f, -1.0f, Spine }, { { 0.05f, 0.03f, -0.2f }, 0.024f }, { { -0.09f, b.Bust * 0.62f, -0.17f }, 0.024f }, { { -0.17f, b.Bust * 0.95f, -0.02f }, 0.024f }, { { -0.1f, b.Bust * 0.6f, 0.16f }, 0.024f }, { { 0.06f, 0.02f, 0.185f }, 0.024f }, { { 0.16f, -0.19f, 0.13f }, 0.024f, -1.0f, Spine } });
		s.Disc({ .On = Chest, .Of = MMetal, .Soft = 0.003f }, { -0.02f, b.Bust * 0.38f, -0.208f }, 0.047f, 0.014f, 0.008f, Tilt(82.0f, 0, 0));
		s.Ring({ .On = Neck, .Of = MMetal, .Soft = 0.004f, .Rough = Relief::Dents, .Amount = 0.004f, .Often = 1.8f }, { 0, -0.012f, 0.006f }, 0.128f, 0.027f, Tilt(-14.0f), 1.5f);
		const float wrist = -b.Forearm;
		s.Hull({ .On = ForearmR, .Of = MMetal, .Soft = 0.004f, .Both = true, .Rough = Relief::Dents, .Amount = 0.004f, .Often = 1.6f }, { { { 0, wrist * 0.55f, 0 }, 0.106f }, { { 0, wrist * 0.8f, 0 }, 0.09f }, { { 0, wrist * 0.98f, 0 }, 0.092f } }, 2.0f);
		s.Ring({ .On = ForearmR, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0, wrist * 0.56f, 0 }, 0.104f, 0.013f);
		s.Ring({ .On = ForearmR, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0, wrist * 0.97f, 0 }, 0.09f, 0.013f);
		s.Ring({ .On = ForearmR, .Of = MGlow, .Soft = 0.002f, .Both = true, .Hug = 0.0f }, { 0, wrist * 0.77f, 0 }, 0.091f, 0.008f);
		// The hammer.
		s.Rod({ .On = Pelvis, .Of = MHorn, .Soft = 0.004f }, { 0.225f, 0.09f, 0.05f }, { 0.265f, -0.2f, 0.05f }, 0.0145f, 0.0165f);
		s.Slab({ .On = Pelvis, .Of = MMetal, .Soft = 0.004f, .Rough = Relief::Dents, .Amount = 0.003f, .Often = 2.0f }, { 0.224f, 0.105f, 0.05f }, { 0.034f, 0.034f, 0.075f }, 0.01f, Tilt(0, 0, 8));
		(void)chest;
		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of == MSkin)
				{
					const float d = Crack(spot.At);
					const float hot = SmoothStep(0.02f, 0.004f, d) * SmoothStep(0.36f, 0.6f, Cloud(spot.At * 3.1f + 5.0f, 2) + 0.14f);
					const glm::vec3 fire = glm::mix(Hex(0xE03A08), Hex(0xFFC24A), hot * hot);
					t.Glow = glm::max(t.Glow, fire * hot);
					t.Color = glm::mix(t.Color, fire, hot);
					t.High -= 0.004f * SmoothStep(0.03f, 0.0f, d);
				}
				else if (spot.Of == MGlow && spot.Joint == Head)
				{
					// White at the root, red at the tips.
					const float n = std::clamp((glm::length(spot.On - glm::vec3(0, 0.09f, 0.02f)) - 0.12f) / 0.27f + 0.35f * (Noise(spot.At * 40.0f) - 0.5f), 0.0f, 1.0f);
					const glm::vec3 fire = n < 0.4f ? glm::mix(Hex(0xFFD873), Hex(0xFF8A1C), n / 0.4f) : glm::mix(Hex(0xFF8A1C), Hex(0xB3200A), (n - 0.4f) / 0.6f);
					t.Glow = fire * (1.0f - 0.45f * n);
					t.Color = fire;
				}
			});
		return c;
	}

	Character MakeTamba(int team, bool away)
	{
		const Build b{ .Thigh = 0.42f, .Shin = 0.42f, .Ankle = 0.105f, .HipWide = 0.11f, .Waist = 0.13f, .Belly = 0.18f, .Bust = 0.24f, .Neck = 0.06f, .ShoulderWide = 0.235f, .ShoulderUp = 0.145f, .UpperArm = 0.3f, .Forearm = 0.29f, .Palm = 0.105f,
			.Instep = 0.16f, .Toes = 0.105f, .Heel = 0.085f, .Eye = { 0.058f, 0.12f, -0.108f }, .HeadUp = 0.12f, .HeadRadius = 0.155f, .BodyRadius = 0.17f, .HandRadius = 0.062f, .HeadSize = 1.2f, .Hunch = 5.0f, .Stoop = 6.0f, .ArmsOut = 9.0f, .LegsOut = 2.0f };
		std::vector<Chain> chains;
		chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.02f, 0.12f }, { 0, -0.1f, 0.24f }, { 0, -0.14f, 0.39f }, { 0, -0.03f, 0.52f }, { 0, 0.13f, 0.57f }, { 0, 0.27f, 0.52f } }, .Stiff = 45.0f, .Damp = 4.5f, .Weight = 0.15f, .Most = 0.8f, .Alive = Chain::Life::Wave });

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Head, .Points = Along({ side * 0.02f, 0.165f, 0.14f }, { side * 0.03f, -0.08f, 0.07f }, { 0, -0.2f, 0 }, 2), .Stiff = 25.0f, .Damp = 3.0f, .Weight = 0.5f, .Most = 1.2f });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 1.15f, .ArmSwing = 1.15f, .Stride = 1.05f, .Lean = 1.0f, .Sway = 1.3f, .Knees = 1.1f, .Wide = 1.0f, .Idle = 5, .Party = 5 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0xE58A2B), Hex(0xF7B65A), Grain::Fur, 0.74f, 0.0f, 0.8f, 0.5f);
		s.Matters[MSkin].Grime = 0.25f;
		s.Matters[MSkin2] = Make(Hex(0xF6EBD6), Hex(0xFFFFFF), Grain::Fur, 0.76f, 0.0f, 0.8f, 0.5f);
		s.Matters[MSkin2].Grime = 0.25f;
		s.Matters[MHair] = s.Matters[MSkin2];
		s.Matters[MHorn] = Make(Hex(0xF2E3BF), Hex(0xC9A87A), Grain::Leather, 0.6f); // Drum skins.
		s.Matters[MExtra] = Make(k.Accent, k.Accent * 0.6f, Grain::Canvas, 0.75f);	   // Headband.
		s.Matters[MExtra2] = Make(Hex(0x8A2F1C), Hex(0xB2552C), Grain::Wood, 0.45f);
		s.Eyes = { .Iris = Hex(0x8FD13C), .White = Hex(0xF4F1D8), .IrisSize = 0.78f, .PupilSize = 0.34f };
		const Flesh f{ .ChestW = 0.215f, .ChestD = 0.14f, .WaistW = 0.145f, .WaistD = 0.11f, .HipW = 0.155f, .HipD = 0.125f, .Neck = 0.078f, .Shoulder = 0.092f, .Arm = 0.066f, .Fore = 0.064f, .Wrist = 0.046f, .Thigh = 0.096f, .Knee = 0.065f, .Calf = 0.07f,
			.Shank = 0.046f, .Hand = 0.06f, .Boot = 0.06f, .Sleeve = 0.3f, .Leg = 0.66f, .Sock = 0.78f, .Loose = 0.8f, .Hands = MSkin2, .Muscle = 0.85f };
		Dress(c, f);

		// --- Head.
		s.Begin(0.0135f, 1.6f, 0.012f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.125f, 0.0f }, { 0.138f, 0.122f, 0.13f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.04f }, { 0, 0.115f, -0.11f }, { 0.042f, 0.052f, 0.055f });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.025f, .Both = true }, { 0.034f, 0.056f, -0.138f }, { 0.046f, 0.038f, 0.042f });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Extra = Jaw }, { 0, 0.008f, -0.1f }, { 0.058f, 0.034f, 0.06f });
		s.Ball({ .On = Head, .Of = MDark, .Soft = 0.008f }, { 0, 0.092f, -0.17f }, { 0.027f, 0.018f, 0.018f });
		s.Ball({ .On = Head, .Of = MSkin2, .Both = true }, b.Eye + glm::vec3(0.0f, 0.03f, -0.01f), { 0.042f, 0.03f, 0.06f });
		s.Tint(0.01f);
		// Cheek ruffs.
		s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.009f, .Often = 2.4f }, { { { 0.1f, 0.1f, -0.02f }, 0.055f }, { { 0.135f, 0.045f, -0.005f }, 0.042f }, { { 0.17f, -0.03f, 0.0f }, 0.008f } });
		s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.009f, .Often = 2.4f }, { { { 0.08f, 0.05f, -0.02f }, 0.05f }, { { 0.1f, -0.01f, -0.012f }, 0.036f }, { { 0.115f, -0.075f, -0.015f }, 0.007f } });
		// Round ears.
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true }, { 0.105f, 0.235f, 0.01f }, { 0.048f, 0.052f, 0.026f }, Tilt(0, 0, -30));
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.008f, .Both = true }, { 0.105f, 0.235f, -0.022f }, { 0.03f, 0.034f, 0.024f }, Tilt(0, 0, -30));
		s.Cut();
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.01f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.012f), { 0.034f, 0.03f, 0.034f });
		s.Cut();
		CutMouth(c, { 0, 0.03f, -0.165f }, 0.058f, 0.009f, 0.018f, 0.055f);
		s.Begin(0.0075f, 0.9f, 0.002f);

		for (const glm::vec3& t : { glm::vec3(0.036f, 0.046f, -0.152f), glm::vec3(0.03f, 0.02f, -0.148f) })
		{
			const bool up = t.y > 0.03f;
			s.Rod({ .On = Head, .Of = MTeeth, .Soft = 0.003f, .Both = true, .Extra = up ? -1 : static_cast<int>(Jaw) }, t, t + glm::vec3(0, up ? -0.034f : 0.022f, -0.004f), 0.0095f, 0.003f);
		}

		Eyes(c, { .Radius = 0.032f, .Turn = 13.0f, .Lid = MSkin, .Brow = MDark, .BrowThick = 0.0095f, .BrowLong = 1.3f, .BrowUp = 1.35f, .Slant = 16.0f });

		// --- The band round his brow, knotted behind.
		s.Begin(0.0135f, 1.0f, 0.006f);
		s.Hull({ .On = Head, .Of = MExtra, .Soft = 0.004f, .Rough = Relief::Folds, .Amount = 0.004f, .Often = 2.0f }, { { { 0, 0.163f, 0.002f }, 0.141f, 0.136f }, { { 0, 0.198f, 0.004f }, 0.129f, 0.124f } }, 2.0f);
		s.Ball({ .On = Head, .Of = MExtra, .Soft = 0.01f }, { 0, 0.172f, 0.142f }, { 0.03f, 0.024f, 0.022f });

		for (std::size_t t = 1; t < 3; ++t)
		{
			const Chain& tail = s.Bones.Chains[t];
			s.Tube({ .On = Head, .Of = MExtra, .Soft = 0.006f }, { { tail.Points[0] / b.HeadSize, 0.011f, -1.0f, Head }, { tail.Points[1] / b.HeadSize, 0.0135f, -1.0f, tail.First }, { tail.Points[2] / b.HeadSize, 0.013f, -1.0f, tail.First + 1 } });
		}

		// --- Tail.
		s.Begin(0.0165f, 0.9f, 0.02f);
		const Chain& tail = s.Bones.Chains[0];
		std::vector<Stop> stops;

		for (std::size_t j = 0; j < tail.Points.size(); ++j)
		{
			stops.push_back({ tail.Points[j], j + 1 == tail.Points.size() ? 0.03f : 0.041f - 0.002f * static_cast<float>(j), -1.0f, tail.First + static_cast<int>(std::min<std::size_t>(j, 4)) });
		}

		s.Tube({ .On = Pelvis, .Of = MSkin, .Soft = 0.02f, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 2.0f }, stops);

		// --- The drum on his hip, its strap, sticks across the back, beads and wrist wraps.
		s.Begin(0.0165f, 1.05f, 0.012f);
		const glm::mat3 lean = Tilt(12.0f, 0.0f, 14.0f);
		const glm::vec3 drum(0.245f, -0.03f, 0.05f);
		s.Hull({ .On = Pelvis, .Of = MExtra2, .Soft = 0.003f }, { { drum + glm::vec3(0.028f, -0.125f, -0.02f), 0.071f }, { drum + glm::vec3(0.008f, -0.05f, -0.008f), 0.083f }, { drum + glm::vec3(-0.012f, 0.03f, 0.006f), 0.096f }, { drum + glm::vec3(-0.026f, 0.1f, 0.018f), 0.105f } }, 2.0f);
		s.Disc({ .On = Pelvis, .Of = MHorn, .Soft = 0.004f }, drum + glm::vec3(-0.027f, 0.105f, 0.02f), 0.106f, 0.013f, 0.01f, lean);
		s.Ring({ .On = Pelvis, .Of = MMetal, .Soft = 0.003f }, drum + glm::vec3(-0.024f, 0.088f, 0.017f), 0.107f, 0.011f, lean);
		s.Ring({ .On = Pelvis, .Of = MMetal, .Soft = 0.003f }, drum + glm::vec3(0.027f, -0.115f, -0.019f), 0.074f, 0.01f, lean);
		s.Tube({ .On = Chest, .Of = MLeather, .Soft = 0.004f }, { { { 0.2f, -0.2f, -0.05f }, 0.017f, -1.0f, Pelvis }, { { 0.1f, -0.04f, -0.155f }, 0.017f, -1.0f, Spine }, { { -0.04f, 0.12f, -0.185f }, 0.017f }, { { -0.13f, b.Bust * 0.96f, -0.03f }, 0.017f }, { { -0.08f, b.Bust * 0.65f, 0.15f }, 0.017f }, { { 0.06f, -0.02f, 0.165f }, 0.017f }, { { 0.19f, -0.2f, 0.09f }, 0.017f, -1.0f, Pelvis } });

		for (const float x : { 1.0f, -1.0f })
		{
			s.Rod({ .On = Chest, .Of = MHorn, .Soft = 0.003f }, { x * 0.14f, -0.12f, 0.17f }, { -x * 0.14f, 0.24f, 0.19f + x * 0.012f }, 0.0115f, 0.0135f);
			s.Ball({ .On = Chest, .Of = MExtra, .Soft = 0.004f }, { -x * 0.146f, 0.255f, 0.19f + x * 0.012f }, glm::vec3(0.0245f));
		}

		for (int i = 0; i < 11; ++i)
		{
			const float a = glm::radians(-105.0f + 21.0f * static_cast<float>(i));
			s.Ball({ .On = Neck, .Of = i % 2 == 0 ? MExtra2 : MHorn, .Soft = 0.002f, .Hug = 0.3f }, { std::sin(a) * 0.115f, -0.03f - 0.045f * std::cos(a), -0.02f - std::cos(a) * 0.105f }, glm::vec3(i == 5 ? 0.022f : 0.0165f));
		}

		s.Hull({ .On = ForearmR, .Of = MExtra, .Soft = 0.004f, .Both = true, .Rough = Relief::Folds, .Amount = 0.004f, .Often = 3.0f }, { { { 0, -b.Forearm * 0.62f, 0 }, 0.064f }, { { 0, -b.Forearm * 0.98f, 0 }, 0.056f } }, 2.0f);
		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of != MSkin && !(spot.Of == MSkin2 && spot.Joint == Head))
				{
					return;
				}

				// Stripes: round the limbs and the tail; on the head fanning out of the brow.
				const glm::vec3 p = spot.On;
				const float wobble = 0.9f * (Noise(spot.At * 17.0f) - 0.5f);
				float band = 0.0f;

				if (spot.Joint == Head || spot.Joint == Jaw)
				{
					const float side = std::abs(p.x);
					const float a = std::atan2(p.y - 0.09f, side + 0.001f);
					band = std::sin((a * 5.6f + glm::length(glm::vec2(side, p.y - 0.09f)) * 9.0f + p.z * 14.0f) + wobble * 2.0f) - 0.4f;
					band = side < 0.028f && p.y > 0.17f ? std::sin(p.y * 170.0f + wobble) - 0.1f : band;
					band = p.z < -0.115f || (spot.Of == MSkin2 && side < 0.085f) ? -1.0f : band;
				}
				else if (spot.Joint == Pelvis || spot.Joint >= CoreJoints)
				{
					band = std::sin(glm::length(glm::vec2(p.y + 0.05f, p.z)) * 62.0f + std::atan2(p.y, p.z) * 7.0f + wobble) - 0.15f;
					band = p.y > 0.19f * 1.0f && p.z > 0.4f ? 1.0f : band;
				}
				else
				{
					band = std::sin(p.y * 74.0f + wobble * 3.4f + std::abs(p.x) * 22.0f) - 0.5f + 0.5f * (Noise(spot.At * 21.0f + 9.0f) - 0.5f);
				}

				t.Color = glm::mix(t.Color, Hex(0x1E1512) * (0.8f + 0.5f * t.Color.r), SmoothStep(-0.09f, 0.09f, band));
			});
		return c;
	}

	Character MakeYrsa(int team, bool away)
	{
		const Build b{ .Thigh = 0.41f, .Shin = 0.41f, .Ankle = 0.135f, .HipWide = 0.16f, .Waist = 0.17f, .Belly = 0.24f, .Bust = 0.31f, .Neck = 0.04f, .ShoulderWide = 0.36f, .ShoulderUp = 0.17f, .UpperArm = 0.4f, .Forearm = 0.42f, .Palm = 0.15f,
			.Instep = 0.19f, .Toes = 0.13f, .Heel = 0.11f, .Eye = { 0.05f, 0.105f, -0.135f }, .HeadUp = 0.1f, .HeadRadius = 0.17f, .BodyRadius = 0.27f, .HandRadius = 0.095f, .HeadSize = 1.12f, .Hunch = 14.0f, .Stoop = 9.0f, .ArmsOut = 16.0f, .LegsOut = 4.0f };
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Head, .Points = Along({ side * 0.125f, 0.05f, -0.075f }, { side * 0.022f, -0.11f, -0.028f }, { 0, 0, 0.1f }, 3), .Stiff = 30.0f, .Damp = 3.5f, .Weight = 0.5f, .Most = 1.0f });
		}

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Chest, .Points = Along({ side * 0.13f, 0.2f, 0.2f }, { side * 0.02f, -0.2f, 0.05f }, { 0, 0, -0.1f }, 3), .Stiff = 35.0f, .Damp = 4.5f, .Weight = 0.4f, .Most = 0.8f, .Body = 0.325f, .Legs = 0.24f });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.7f, .ArmSwing = 0.85f, .Stride = 0.95f, .Lean = 0.9f, .Sway = 1.35f, .Knees = 0.75f, .Wide = 1.4f, .Idle = 6, .Party = 6 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0xDCE8F2), Hex(0xFFFFFF), Grain::Fur, 0.85f, 0.0f, 1.3f, 0.9f);
		s.Matters[MSkin].Grime = 0.35f;
		s.Matters[MSkin2] = Make(Hex(0x7FA6C4), Hex(0x54759A), Grain::Skin, 0.55f, 0.0f, 1.0f, 1.3f);
		s.Matters[MHair] = Make(Hex(0xB9CEE2), Hex(0xF2F8FF), Grain::Fur, 0.85f, 0.0f, 1.3f, 0.9f);
		s.Matters[MCloth] = Make(k.Shirt * 0.55f, k.Shirt * 0.4f, Grain::Wool, 0.92f);
		s.Matters[MExtra] = Make(Hex(0x8FDCFF), Hex(0xE8FBFF), Grain::Rock, 0.12f, 0.0f, 0.8f, 0.5f); // Ice.
		s.Matters[MExtra].Glow = 0.14f;
		s.Matters[MExtra].Grime = 0.0f;
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0x36C8FF), .White = Hex(0xEAF4F8), .IrisSize = 0.7f, .PupilSize = 0.3f, .Glow = 0.15f };
		const Flesh f{ .ChestW = 0.31f, .ChestD = 0.215f, .WaistW = 0.26f, .WaistD = 0.2f, .HipW = 0.25f, .HipD = 0.195f, .Belly = 0.05f, .Neck = 0.125f, .Shoulder = 0.145f, .Arm = 0.11f, .Fore = 0.118f, .Wrist = 0.088f, .Thigh = 0.14f, .Knee = 0.1f, .Calf = 0.108f,
			.Shank = 0.082f, .Hand = 0.09f, .Boot = 0.088f, .Sleeve = 0.0f, .Leg = 0.62f, .Sock = 0.45f, .Loose = 1.1f, .Hands = MSkin2, .Muscle = 0.9f };
		Dress(c, f);

		// --- Shag over the shoulders, arms and shins.
		s.Begin(0.0215f, 0.8f, 0.03f);
		const auto shag = [&](Joint on, float amount) { return Brush{ .On = on, .Of = MSkin, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = amount, .Often = 0.95f }; };
		s.Ball(shag(ArmR, 0.03f), { 0.005f, 0.0f, 0 }, { 0.17f, 0.16f, 0.17f });
		s.Hull(shag(ArmR, 0.028f), { { { 0, -0.02f, 0 }, 0.148f }, { { 0, -b.UpperArm * 0.6f, 0 }, 0.137f }, { { 0, -b.UpperArm * 1.05f, 0 }, 0.128f, -1.0f, ForearmR } }, 2.0f);
		s.Hull(shag(ForearmR, 0.032f), { { { 0, -0.0f, 0 }, 0.122f }, { { 0, -b.Forearm * 0.5f, 0.01f }, 0.152f }, { { 0, -b.Forearm * 0.97f, 0.012f }, 0.158f } }, 2.0f);
		s.Hull(shag(ShinR, 0.028f), { { { 0, 0.03f, 0 }, 0.108f }, { { 0, -b.Shin * 0.35f, 0.004f }, 0.13f }, { { 0, -b.Shin * 0.62f, 0.006f }, 0.142f } }, 2.0f);

		// --- Head: low between the shoulders, a blue face in a white mane.
		s.Begin(0.0155f, 1.4f, 0.014f);
		s.Ball({ .On = Head, .Of = MSkin2 }, { 0, 0.1f, -0.03f }, { 0.12f, 0.12f, 0.125f });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.03f }, { 0, 0.142f, -0.13f }, { 0.095f, 0.024f, 0.035f }, Tilt(12.0f));
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.02f }, { 0, 0.082f, -0.163f }, { 0.036f, 0.03f, 0.033f });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Both = true }, { 0.067f, 0.066f, -0.12f }, { 0.036f, 0.03f, 0.036f });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.035f, .Extra = Jaw }, { 0, -0.005f, -0.095f }, { 0.092f, 0.048f, 0.078f });
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.01f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.012f), { 0.031f, 0.026f, 0.03f });
		s.Cut();
		s.Ball({ .On = Head, .Of = MDark, .Soft = 0.006f, .Both = true }, { 0.015f, 0.071f, -0.193f }, glm::vec3(0.0105f));
		s.Cut();
		CutMouth(c, { 0, 0.026f, -0.165f }, 0.07f, 0.009f, 0.008f, 0.045f);

		// Mane.
		s.Begin(0.0195f, 1.0f, 0.016f);
		const Brush mane{ .On = Head, .Of = MSkin, .Soft = 0.03f, .Rough = Relief::Tufts, .Amount = 0.026f, .Often = 1.05f };
		s.Ball(mane, { 0, 0.135f, 0.045f }, { 0.165f, 0.155f, 0.15f });
		s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.018f, .Often = 1.2f }, { { { 0.0f, 0.215f, -0.06f }, 0.058f }, { { 0.092f, 0.18f, -0.06f }, 0.05f }, { { 0.135f, 0.09f, -0.05f }, 0.05f }, { { 0.12f, 0.0f, -0.055f }, 0.046f, -1.0f, Jaw }, { { 0.06f, -0.062f, -0.09f }, 0.05f, -1.0f, Jaw } });
		s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Extra = Jaw, .Rough = Relief::Tufts, .Amount = 0.018f, .Often = 1.2f }, { { { 0, -0.045f, -0.125f }, 0.05f }, { { 0, -0.12f, -0.14f }, 0.048f }, { { 0, -0.2f, -0.115f }, 0.012f } });
		s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Rough = Relief::Tufts, .Amount = 0.02f, .Often = 1.3f }, { { { 0, 0.26f, -0.03f }, 0.06f }, { { 0.03f, 0.33f, -0.01f }, 0.04f }, { { 0.085f, 0.36f, 0.05f }, 0.01f } });

		// Tusks, up from the jaw.
		s.Begin(0.0115f, 1.0f, 0.003f);
		s.Matters[MHorn] = Make(Hex(0xF0E6CC), Hex(0xB59A6C), Grain::Bone, 0.35f);
		s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.004f, .Both = true, .Extra = Jaw }, { { { 0.052f, 0.014f, -0.158f }, 0.019f }, { { 0.066f, 0.05f, -0.185f }, 0.0175f }, { { 0.07f, 0.098f, -0.19f }, 0.012f }, { { 0.062f, 0.13f, -0.182f }, 0.003f } });
		s.Ring({ .On = Head, .Of = MMetal, .Soft = 0.002f, .Both = true, .Extra = Jaw }, { 0.066f, 0.05f, -0.185f }, 0.0175f, 0.006f, Tilt(-14.0f));
		s.Matters[MMetal].Color = Hex(0xD8B25A);
		Eyes(c, { .Radius = 0.027f, .Turn = 9.0f, .Lid = MSkin2, .Brow = MHair, .BrowThick = 0.016f, .BrowLong = 1.7f, .BrowUp = 1.5f, .Slant = 12.0f });

		// Braids, bound with bands.
		s.Begin(0.0155f, 0.9f, 0.01f);

		for (std::size_t t = 0; t < 2; ++t)
		{
			const Chain& braid = s.Bones.Chains[t];

			for (int i = 0; i < 9; ++i)
			{
				const float n = static_cast<float>(i) / 9.0f * 3.0f;
				const std::size_t j = std::min(static_cast<std::size_t>(n), std::size_t{ 2 });
				const glm::vec3 p = glm::mix(braid.Points[j], braid.Points[j + 1], n - static_cast<float>(j)) / b.HeadSize;
				s.Ball({ .On = Head, .Of = MHair, .Soft = 0.006f, .Extra = braid.First + static_cast<int>(j) }, p, glm::vec3(0.031f, 0.026f, 0.029f) * (1.0f - 0.03f * static_cast<float>(i)), Tilt(0, 0, i % 2 == 0 ? 28.0f : -28.0f));
			}

			const glm::vec3 end = braid.Points[3] / b.HeadSize;
			s.Ring({ .On = Head, .Of = MMetal, .Soft = 0.003f, .Extra = braid.First + 2 }, glm::mix(braid.Points[2] / b.HeadSize, end, 0.75f), 0.021f, 0.011f, glm::mat3(1.0f), 1.6f);
			s.Tube({ .On = Head, .Of = MHair, .Soft = 0.006f, .Extra = braid.First + 2 }, { { end, 0.024f }, { end + glm::vec3(0, -0.05f, 0), 0.006f } });
		}

		// --- Ice grown on the shoulders and up the back.
		s.Begin(0.0165f, 0.9f, 0.004f);

		for (const auto& [at, tip, r] : { std::tuple<glm::vec3, glm::vec3, float>{ { 0.07f, 0.09f, 0.02f }, { 0.17f, 0.34f, 0.05f }, 0.048f }, { { 0.12f, 0.05f, -0.05f }, { 0.28f, 0.2f, -0.07f }, 0.038f }, { { 0.11f, 0.05f, 0.09f }, { 0.24f, 0.21f, 0.18f }, 0.038f }, { { 0.0f, 0.1f, 0.07f }, { 0.04f, 0.27f, 0.13f }, 0.036f } })
		{
			s.Tube({ .On = ArmR, .Of = MExtra, .Soft = 0.003f, .Both = true, .Extra = ShoulderR }, { { at, r }, { glm::mix(at, tip, 0.62f), r * 0.86f }, { tip, r * 0.07f } });
		}

		// --- The cape, a pelt's edge round the neck, a rune disc to hold it.
		s.Begin(0.0225f, 0.8f, 0.03f);
		const int right = s.Bones.Chains[2].First;
		const int left = s.Bones.Chains[3].First;

		for (const bool other : { false, true })
		{
			const Chain& cape = s.Bones.Chains[other ? 3 : 2];
			const int first = other ? left : right;
			const float x = other ? -1.0f : 1.0f;
			s.Hull({ .On = Chest, .Of = MCloth, .Soft = 0.02f, .Rough = Relief::Drape, .Amount = 0.016f, .Often = 0.7f },
				{ { cape.Points[0], 0.15f, 0.035f, Chest }, { cape.Points[1], 0.17f, 0.028f, first }, { cape.Points[2] + glm::vec3(x * 0.01f, 0, 0), 0.19f, 0.026f, first + 1 }, { cape.Points[3] + glm::vec3(x * 0.02f, 0, 0), 0.2f, 0.024f, first + 2 } }, 3.0f);
		}

		s.Tube({ .On = Chest, .Of = MSkin, .Soft = 0.03f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.03f, .Often = 1.0f }, { { { 0.0f, b.Bust * 0.78f, 0.2f }, 0.085f }, { { 0.17f, b.Bust * 0.84f, 0.12f }, 0.085f }, { { 0.24f, b.Bust * 0.8f, -0.04f }, 0.08f }, { { 0.13f, b.Bust * 0.68f, -0.215f }, 0.066f }, { { 0.03f, b.Bust * 0.58f, -0.245f }, 0.045f } });
		s.Disc({ .On = Chest, .Of = MMetal, .Soft = 0.004f }, { 0, b.Bust * 0.56f, -0.235f }, 0.058f, 0.017f, 0.01f, Tilt(80.0f));
		s.Disc({ .On = Chest, .Of = MExtra, .Soft = 0.002f }, { 0, b.Bust * 0.56f + 0.003f, -0.25f }, 0.03f, 0.013f, 0.01f, Tilt(80.0f));
		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of == MExtra)
				{
					// Clear ice: pale edges, cracks inside.
					const float d = Crack(spot.At * 1.6f);
					t.Color = glm::mix(t.Color, glm::vec3(0.95f, 0.99f, 1.0f), SmoothStep(0.025f, 0.0f, d) * 0.8f);
				}
			});
		return c;
	}

	Character MakeOhma(int team, bool away)
	{
		const Build b{ .Thigh = 0.42f, .Shin = 0.42f, .Ankle = 0.095f, .HipWide = 0.09f, .Waist = 0.13f, .Belly = 0.17f, .Bust = 0.21f, .Neck = 0.09f, .ShoulderWide = 0.175f, .ShoulderUp = 0.13f, .UpperArm = 0.28f, .Forearm = 0.28f, .Palm = 0.1f,
			.Instep = 0.155f, .Toes = 0.105f, .Heel = 0.08f, .Eye = { 0.046f, 0.12f, -0.092f }, .HeadUp = 0.13f, .HeadRadius = 0.15f, .BodyRadius = 0.14f, .HandRadius = 0.06f, .HeadSize = 1.22f, .Hunch = 8.0f, .Stoop = 5.0f, .ArmsOut = 7.0f, .LegsOut = 1.5f };
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Pelvis, .Points = Along({ side * 0.085f, 0.04f, 0.06f }, { side * 0.022f, -0.19f, 0.03f }, { 0, 0, 0 }, 3), .Stiff = 40.0f, .Damp = 4.0f, .Weight = 0.35f, .Most = 0.9f, .Legs = 0.12f });
		}

		// Three coils of hair that wobble.
		for (const auto& [from, to] : { std::pair<glm::vec3, glm::vec3>{ { 0.075f, 0.2f, 0.02f }, { 0.215f, 0.4f, 0.045f } }, { { -0.075f, 0.2f, 0.02f }, { -0.215f, 0.4f, 0.045f } }, { { 0, 0.22f, 0.03f }, { 0, 0.5f, 0.085f } } })
		{
			chains.push_back({ .Root = Head, .Points = { from, glm::mix(from, to, 0.5f), to }, .Stiff = 170.0f, .Damp = 5.0f, .Weight = 0.1f, .Most = 0.5f });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 1.1f, .ArmSwing = 0.95f, .Stride = 1.0f, .Lean = 1.15f, .Sway = 0.9f, .Knees = 1.2f, .Wide = 0.8f, .Idle = 7, .Party = 7 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0xD9A77E), Hex(0xB4664C), Grain::Skin, 0.52f, 0.0f, 1.0f, 1.0f);
		s.Matters[MCloth] = Make(Hex(0xE9EDEB), Hex(0xCBD4D2), Grain::Canvas, 0.82f);
		s.Matters[MCloth].Grime = 0.6f;
		s.Matters[MCloth].Wear = 0.2f;
		s.Matters[MHair] = Make(Hex(0xE6E9EE), Hex(0x9AA3B4), Grain::Fur, 0.7f, 0.0f, 1.0f, 0.8f);
		s.Matters[MExtra] = Make(Hex(0xC8743A), Hex(0x7A3E1C), Grain::Brushed, 0.28f, 1.0f); // Copper.
		s.Matters[MExtra2] = Make(Hex(0x1C2126), Hex(0x3A4148), Grain::Smooth, 0.5f);		   // Rubber.
		s.Matters[MGlow].Color = Hex(0x7CE8FF);
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0x3AA0E8), .White = Hex(0xF6F6F0), .IrisSize = 0.45f, .PupilSize = 0.17f };
		const Flesh f{ .ChestW = 0.155f, .ChestD = 0.11f, .WaistW = 0.125f, .WaistD = 0.095f, .HipW = 0.13f, .HipD = 0.1f, .Belly = 0.02f, .Neck = 0.052f, .Shoulder = 0.063f, .Arm = 0.044f, .Fore = 0.042f, .Wrist = 0.032f, .Thigh = 0.07f, .Knee = 0.052f, .Calf = 0.052f,
			.Shank = 0.037f, .Hand = 0.058f, .Boot = 0.056f, .Sleeve = 0.0f, .Leg = 0.75f, .Sock = 0.78f, .Loose = 1.0f, .Hands = MExtra2, .Cell = 0.021f, .FineCell = 0.0125f, .Muscle = 0.1f };
		Dress(c, f);

		// --- Head: a long chin, big ears, a moustache like a wire brush.
		s.Begin(0.0125f, 1.6f, 0.012f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.145f, 0.0f }, { 0.103f, 0.118f, 0.112f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.04f, .Extra = Jaw }, { 0, 0.03f, -0.05f }, { 0.062f, 0.06f, 0.058f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Extra = Jaw }, { 0, -0.015f, -0.095f }, { 0.031f, 0.026f, 0.027f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f }, { 0, 0.097f, -0.128f }, { 0.024f, 0.027f, 0.033f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.025f, .Both = true }, { 0.056f, 0.082f, -0.082f }, { 0.031f, 0.024f, 0.029f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.012f, .Both = true }, { 0.118f, 0.11f, 0.012f }, { 0.018f, 0.042f, 0.029f }, Tilt(0, 24, -12));
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.006f, .Both = true }, { 0.13f, 0.112f, -0.004f }, { 0.012f, 0.026f, 0.015f }, Tilt(0, 24, -12));
		s.Cut();
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.01f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.012f), { 0.036f, 0.034f, 0.034f });
		s.Cut();
		CutMouth(c, { 0, 0.034f, -0.113f }, 0.045f, 0.011f, 0.018f, 0.032f);
		s.Tube({ .On = Head, .Of = MHair, .Soft = 0.012f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 4.0f }, { { { 0.0f, 0.064f, -0.138f }, 0.017f }, { { 0.042f, 0.057f, -0.13f }, 0.018f }, { { 0.082f, 0.068f, -0.108f }, 0.012f }, { { 0.11f, 0.098f, -0.09f }, 0.004f } });
		s.Begin(0.007f, 0.9f, 0.002f);
		TeethRow(c, { 0, 0.036f, -0.108f }, 0.037f, 0.015f, 0.018f, 0.026f, 8, false);
		Eyes(c, { .Radius = 0.033f, .Turn = 5.0f, .Lid = MSkin, .Brow = MHair, .BrowThick = 0.011f, .BrowLong = 1.3f, .BrowUp = 1.65f, .Slant = -6.0f });

		// Goggles pushed up on the brow, lit.
		s.Begin(0.0115f, 1.2f, 0.004f);
		s.Ring({ .On = Head, .Of = MExtra2, .Soft = 0.004f }, { 0, 0.196f, 0.002f }, 0.103f, 0.0125f, Tilt(-9.0f), 1.9f);

		for (const float x : { 1.0f, -1.0f })
		{
			const glm::mat3 out = Tilt(72.0f, 0.0f, 0.0f);
			s.Disc({ .On = Head, .Of = MExtra, .Soft = 0.004f }, { x * 0.041f, 0.205f, -0.102f }, 0.036f, 0.021f, 0.008f, out);
			s.Disc({ .On = Head, .Of = MGlow, .Soft = 0.002f }, { x * 0.041f, 0.212f, -0.121f }, 0.027f, 0.008f, 0.006f, out);
		}

		// --- The hair: white tufts at the sides and three wound coils with a spark on each.
		s.Begin(0.0145f, 1.0f, 0.01f);
		const Brush tuft{ .On = Head, .Of = MHair, .Soft = 0.02f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.013f, .Often = 1.8f };
		s.Tube(tuft, { { { 0.085f, 0.13f, 0.035f }, 0.045f }, { { 0.135f, 0.135f, 0.05f }, 0.038f }, { { 0.19f, 0.165f, 0.07f }, 0.007f } });
		s.Tube(tuft, { { { 0.07f, 0.08f, 0.065f }, 0.045f }, { { 0.115f, 0.065f, 0.09f }, 0.034f }, { { 0.165f, 0.055f, 0.12f }, 0.007f } });
		s.Ball({ .On = Head, .Of = MHair, .Soft = 0.02f, .Rough = Relief::Tufts, .Amount = 0.013f, .Often = 1.8f }, { 0, 0.15f, 0.06f }, { 0.103f, 0.105f, 0.078f });
		s.Begin(0.0135f, 1.1f, 0.004f);

		for (std::size_t t = 2; t < 5; ++t)
		{
			const Chain& coil = s.Bones.Chains[t];
			const glm::vec3 from = coil.Points[0] / b.HeadSize;
			const glm::vec3 to = coil.Points[2] / b.HeadSize;
			const glm::vec3 way = glm::normalize(to - from);
			const glm::mat3 turn = glm::mat3_cast(TurnBetween({ 0, 1, 0 }, way));
			const float r = t == 4 ? 0.045f : 0.037f;
			s.Tube({ .On = Head, .Of = MHair, .Soft = 0.006f }, { { from - way * 0.02f, r * 0.95f, -1.0f, coil.First }, { glm::mix(from, to, 0.5f), r * 0.72f, -1.0f, coil.First }, { to, r * 0.45f, -1.0f, coil.First + 1 } });

			for (int i = 0; i < 7; ++i)
			{
				const float n = 0.06f + 0.13f * static_cast<float>(i);
				s.Ring({ .On = Head, .Of = MExtra, .Soft = 0.003f, .Extra = coil.First + (n > 0.5f ? 1 : 0) }, glm::mix(from, to, n), glm::mix(r * 1.02f, r * 0.52f, n), 0.0098f, turn);
			}

			s.Ball({ .On = Head, .Of = MGlow, .Soft = 0.003f, .Extra = coil.First + 1 }, to + way * 0.026f, glm::vec3(t == 4 ? 0.036f : 0.03f));
			s.Ring({ .On = Head, .Of = MMetal, .Soft = 0.002f, .Extra = coil.First + 1 }, to + way * 0.004f, r * 0.55f, 0.01f, turn);
		}

		// --- The lab coat.
		s.Begin(0.0185f, 0.95f, 0.025f);
		s.Groups.back().Over = true;
		const float chest = b.Waist + b.Belly;
		const Brush coat{ .On = Pelvis, .Of = MCloth, .Soft = 0.018f, .Rough = Relief::Drape, .Amount = 0.009f, .Often = 0.9f };
		s.Hull(coat, { { { 0, 0.02f, 0.008f }, f.HipW + 0.045f, f.HipD + 0.05f }, { { 0, b.Waist + 0.03f, 0.006f }, f.WaistW + 0.042f, f.WaistD + 0.046f, Spine }, { { 0, chest + 0.03f, 0.005f }, f.ChestW + 0.03f, f.ChestD + 0.034f, Chest }, { { 0, chest + b.Bust * 0.6f, 0.005f }, f.ChestW + 0.02f, f.ChestD + 0.026f, Chest }, { { 0, chest + b.Bust * 0.97f, 0.01f }, 0.092f, 0.084f, Chest } }, 2.3f);

		for (std::size_t t = 0; t < 2; ++t)
		{
			const Chain& tail = s.Bones.Chains[t];
			const float x = t == 0 ? 1.0f : -1.0f;
			std::vector<Stop> stops;

			for (std::size_t j = 0; j < tail.Points.size(); ++j)
			{
				const float n = static_cast<float>(j) / 3.0f;
				stops.push_back({ tail.Points[j] + glm::vec3(x * 0.01f, 0, -0.055f), glm::mix(0.112f, 0.155f, n), glm::mix(0.145f, 0.195f, n), tail.First + static_cast<int>(std::min<std::size_t>(j, 2)) });
			}

			s.Hull(coat, stops, 2.4f, true);
		}

		s.Rod({ .On = Chest, .Of = MCloth, .Soft = 0.03f, .Both = true }, { f.Neck * 0.75f, b.Bust * 0.95f, 0.012f }, { b.ShoulderWide * 0.92f, b.ShoulderUp + f.Shoulder * 0.35f, 0.004f }, f.Neck * 0.62f + 0.024f, f.Shoulder * 0.72f + 0.024f);
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.012f }, { 0, chest - 0.35f, -0.26f }, { 0.068f, 0.66f, 0.225f }, 0.03f);
		s.Cut();
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.012f }, { 0, -0.3f, 0.2f }, { 0.012f, 0.3f, 0.2f }, 0.01f);
		s.Cut();
		s.Hull({ .On = ArmR, .Of = MCloth, .Soft = 0.03f, .Both = true, .Rough = Relief::Folds, .Amount = 0.009f, .Often = 1.6f },
			{ { { 0, 0.02f, 0 }, 0.082f }, { { 0, -b.UpperArm * 0.5f, 0 }, 0.068f }, { { 0, -b.UpperArm, 0 }, 0.066f, -1.0f, ForearmR }, { { 0, -b.UpperArm - b.Forearm * 0.45f, 0 }, 0.068f, -1.0f, ForearmR }, { { 0, -b.UpperArm - b.Forearm * 0.62f, 0 }, 0.075f, -1.0f, ForearmR } }, 2.0f);
		s.Blade({ .On = Chest, .Of = MCloth, .Soft = 0.006f, .Both = true }, { 0.04f, b.Bust * 1.0f, -0.09f }, { 0.085f, 0.0f, -0.15f }, { 1, 0.2f, 0.2f }, 0.034f, 0.026f, 0.02f);
		// Pocket and pens; long gloves, a coil round each; a battery on the belt behind.
		s.Begin(0.0115f, 0.9f, 0.008f);
		s.Slab({ .On = Chest, .Of = MCloth, .Soft = 0.003f }, { -0.1f, 0.05f, -0.14f }, { 0.035f, 0.04f, 0.012f }, 0.008f, Tilt(0, 28, 0));

		for (int i = 0; i < 3; ++i)
		{
			s.Rod({ .On = Chest, .Of = i == 1 ? MatterId{ MGlow } : i == 0 ? MatterId{ MAccent } : MatterId{ MMetal }, .Soft = 0.002f }, { -0.082f - 0.018f * static_cast<float>(i), 0.05f, -0.146f + 0.009f * static_cast<float>(i) }, { -0.082f - 0.018f * static_cast<float>(i), 0.115f, -0.146f + 0.009f * static_cast<float>(i) }, 0.0075f, 0.0075f);
		}

		s.Hull({ .On = ForearmR, .Of = MExtra2, .Soft = 0.004f, .Both = true }, { { { 0, -b.Forearm * 0.58f, 0 }, 0.056f }, { { 0, -b.Forearm * 0.75f, 0 }, 0.05f }, { { 0, -b.Forearm, 0 }, 0.045f } }, 2.0f);

		for (int i = 0; i < 4; ++i)
		{
			s.Ring({ .On = ForearmR, .Of = MExtra, .Soft = 0.002f, .Both = true }, { 0, -b.Forearm * (0.7f + 0.075f * static_cast<float>(i)), 0 }, 0.052f - 0.0015f * static_cast<float>(i), 0.0085f);
		}

		PaintKit(c, team, Part::Captain, away, f,
			[k, b](const Spot& spot, Surface& t, int shirt)
			{
				if (spot.Of == MCloth && spot.Normal.z > 0.3f && shirt > 0 && (spot.Joint == Chest || spot.Joint == Spine || spot.Joint == Pelvis))
				{
					// The number again, on the back of the coat.
					const std::string number = std::to_string(shirt);
					const float d = Word(number.c_str(), glm::vec2(spot.At.x, spot.At.y - (b.HipHeight() + b.Waist + b.Belly + 0.02f)) / 0.24f) * 0.24f;
					t.Color = glm::mix(t.Color, k.Shirt * 0.9f, SmoothStep(0.0018f, -0.0018f, d));
				}
			});
		return c;
	}

} // namespace SuperStrikers::Art
