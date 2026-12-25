#include "Tools/Bake/CastModelsKit.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>

// Captains 9 to 12: the viper, the pigeon king, the golem and the pilot from elsewhere.
namespace SuperStrikers::Art
{

	Character MakeZephra(int team, bool away)
	{
		const Build b{ .Thigh = 0.45f, .Shin = 0.44f, .Ankle = 0.095f, .HipWide = 0.095f, .Waist = 0.13f, .Belly = 0.17f, .Bust = 0.2f, .Neck = 0.1f, .ShoulderWide = 0.18f, .ShoulderUp = 0.125f, .UpperArm = 0.28f, .Forearm = 0.28f, .Palm = 0.09f,
			.Instep = 0.15f, .Toes = 0.1f, .Heel = 0.08f, .Eye = { 0.056f, 0.085f, -0.1f }, .HeadUp = 0.09f, .HeadRadius = 0.13f, .BodyRadius = 0.135f, .HandRadius = 0.047f, .HeadSize = 1.2f, .Hunch = 6.0f, .Stoop = 7.0f, .ArmsOut = 7.0f, .LegsOut = 2.0f };
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Pelvis, .Points = Along({ side * 0.1f, 0.05f, side > 0.0f ? -0.09f : -0.08f }, { side * 0.012f, -0.15f, -0.012f }, { 0, 0, 0 }, 3), .Stiff = 28.0f, .Damp = 3.0f, .Weight = 0.45f, .Most = 1.2f });
		}

		chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.02f, 0.1f }, { 0, -0.13f, 0.22f }, { 0, -0.3f, 0.34f }, { 0, -0.42f, 0.5f }, { 0, -0.46f, 0.67f }, { 0, -0.4f, 0.82f } }, .Stiff = 45.0f, .Damp = 4.5f, .Weight = 0.15f, .Most = 0.7f, .Alive = Chain::Life::Wave });
		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.8f, .ArmSwing = 0.95f, .Stride = 1.15f, .Lean = 1.25f, .Sway = 1.35f, .Knees = 1.0f, .Wide = 0.65f, .Idle = 8, .Party = 8 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0x4C8F45), Hex(0x2B5B30), Grain::Scale, 0.4f, 0.0f, 1.0f, 1.0f);
		s.Matters[MSkin2] = Make(Hex(0xEBD9A0), Hex(0xCBA962), Grain::Scale, 0.42f, 0.0f, 1.6f, 0.8f);
		s.Matters[MCloth] = Make(k.Accent, k.Accent * 0.6f, Grain::Canvas, 0.8f);
		s.Matters[MExtra] = Make(Hex(0xE2CDA2), Hex(0xB89868), Grain::Canvas, 0.9f); // Wraps.
		s.Matters[MMetal] = Make(Hex(0xE0AE48), Hex(0x8A5E22), Grain::Brushed, 0.28f, 1.0f);
		s.Matters[MMetal].Wear = 0.6f;
		s.Eyes = { .Iris = Hex(0xFFC21F), .White = Hex(0xF4C93A), .IrisSize = 1.0f, .PupilSize = 0.5f, .Shape = 1 };
		const Flesh f{ .ChestW = 0.16f, .ChestD = 0.112f, .WaistW = 0.108f, .WaistD = 0.088f, .HipW = 0.14f, .HipD = 0.112f, .Neck = 0.058f, .Shoulder = 0.066f, .Arm = 0.046f, .Fore = 0.045f, .Wrist = 0.034f, .Thigh = 0.085f, .Knee = 0.054f, .Calf = 0.057f,
			.Shank = 0.038f, .Hand = 0.045f, .Boot = 0.052f, .Sleeve = 0.0f, .Leg = 0.55f, .Sock = 0.8f, .Loose = 0.6f, .Cell = 0.02f, .FineCell = 0.0115f, .Muscle = 0.45f };
		Dress(c, f);

		// --- Head: a flat wedge, and the hood spread wide behind it down to the shoulders.
		s.Begin(0.0125f, 1.6f, 0.012f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.095f, 0.01f }, { 0.098f, 0.075f, 0.105f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.045f }, { 0, 0.075f, -0.105f }, { 0.066f, 0.042f, 0.085f }, Tilt(8.0f));
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true }, { 0.05f, 0.122f, -0.085f }, { 0.04f, 0.017f, 0.052f }, Tilt(12, -18, 6));
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.022f, .Extra = Jaw }, { 0, 0.034f, -0.085f }, { 0.06f, 0.026f, 0.09f }, Tilt(5.0f));
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.01f), { 0.03f, 0.022f, 0.032f });
		s.Cut();
		s.Ball({ .On = Head, .Of = MDark, .Soft = 0.004f, .Both = true }, { 0.018f, 0.085f, -0.188f }, { 0.006f, 0.0045f, 0.01f });
		s.Cut();
		CutMouth(c, { 0, 0.05f, -0.18f }, 0.065f, 0.0065f, 0.012f, 0.1f);

		s.Begin(0.0165f, 1.3f, 0.02f);
		const Brush hood{ .On = Head, .Of = MSkin, .Soft = 0.02f };
		s.Hull(hood, { { { 0, -0.15f, 0.045f }, 0.085f, 0.04f, Neck }, { { 0, -0.09f, 0.055f }, 0.15f, 0.036f, Neck }, { { 0, 0.0f, 0.062f }, 0.215f, 0.032f }, { { 0, 0.09f, 0.062f }, 0.218f, 0.032f }, { { 0, 0.165f, 0.05f }, 0.15f, 0.034f }, { { 0, 0.2f, 0.035f }, 0.05f, 0.02f } }, 2.1f);
		// Hollow to the front, ribs in it.
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.014f, .Both = true }, { 0.125f, 0.035f, -0.02f }, { 0.068f, 0.115f, 0.068f }, Tilt(0, 0, -8));
		s.Cut();
		s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true }, { { { 0.17f, 0.15f, 0.05f }, 0.016f }, { { 0.225f, 0.06f, 0.045f }, 0.02f }, { { 0.205f, -0.03f, 0.045f }, 0.018f }, { { 0.13f, -0.12f, 0.045f }, 0.014f } });

		s.Begin(0.0065f, 0.9f, 0.002f);
		s.Tube({ .On = Head, .Of = MTeeth, .Soft = 0.003f, .Both = true }, { { { 0.031f, 0.054f, -0.166f }, 0.0085f }, { { 0.032f, 0.03f, -0.172f }, 0.006f }, { { 0.032f, 0.008f, -0.165f }, 0.0025f } });
		Eyes(c, { .Radius = 0.028f, .Turn = 26.0f, .Lid = MSkin, .BrowThick = 0.0f });

		// A gold circlet with a green stone, gold on the hood's edge.
		s.Begin(0.0105f, 1.0f, 0.004f);
		s.Tube({ .On = Head, .Of = MMetal, .Soft = 0.003f, .Both = true }, { { { 0.0f, 0.15f, -0.082f }, 0.0105f }, { { 0.05f, 0.162f, -0.05f }, 0.0095f }, { { 0.095f, 0.145f, 0.01f }, 0.009f }, { { 0.12f, 0.12f, 0.035f }, 0.009f } });
		s.Ball({ .On = Head, .Of = MAccent, .Soft = 0.003f }, { 0, 0.154f, -0.088f }, { 0.015f, 0.021f, 0.0125f }, Tilt(-30.0f));

		// --- Tail.
		s.Begin(0.0175f, 0.9f, 0.02f);
		const Chain& tail = s.Bones.Chains[2];
		std::vector<Stop> stops{ { { 0, 0.05f, 0.02f }, 0.07f, -1.0f, Pelvis } };

		for (std::size_t j = 0; j < tail.Points.size(); ++j)
		{
			stops.push_back({ tail.Points[j], glm::mix(0.074f, 0.014f, static_cast<float>(j) / 5.0f), -1.0f, tail.First + static_cast<int>(std::min<std::size_t>(j, 4)) });
		}

		s.Tube({ .On = Pelvis, .Of = MSkin, .Soft = 0.02f }, stops);

		for (int i = 0; i < 3; ++i)
		{
			s.Ring({ .On = Pelvis, .Of = MMetal, .Soft = 0.003f, .Extra = tail.First + 3 }, glm::mix(tail.Points[3], tail.Points[4], 0.2f + 0.24f * static_cast<float>(i)), 0.036f - 0.004f * static_cast<float>(i), 0.009f, Tilt(80.0f));
		}

		// --- The duellist: a crossed sash, its two long ends, a shoulder of gold scales, wraps.
		s.Begin(0.0155f, 1.0f, 0.016f);
		s.Hull({ .On = Pelvis, .Of = MCloth, .Soft = 0.006f, .Rough = Relief::Folds, .Amount = 0.007f, .Often = 1.6f }, { { { 0, 0.0f, 0 }, f.HipW + 0.026f, f.HipD + 0.028f }, { { 0, 0.055f, 0 }, f.HipW + 0.016f, f.HipD + 0.022f }, { { 0, 0.105f, 0 }, f.WaistW + 0.03f, f.WaistD + 0.032f, Spine } }, 2.2f);
		s.Ball({ .On = Pelvis, .Of = MCloth, .Soft = 0.01f }, { 0.1f, 0.05f, -0.095f }, { 0.034f, 0.03f, 0.026f });

		for (std::size_t t = 0; t < 2; ++t)
		{
			const Chain& end = s.Bones.Chains[t];
			const glm::vec3 shift = t == 1 ? glm::vec3(0.16f, 0.0f, -0.01f) : glm::vec3(0.0f);
			std::vector<Stop> cloth;

			for (std::size_t j = 0; j < end.Points.size(); ++j)
			{
				cloth.push_back({ end.Points[j] + shift * (1.0f - 0.33f * static_cast<float>(j)) + glm::vec3(0, 0, -0.03f), 0.036f + 0.007f * static_cast<float>(j), 0.017f, end.First + static_cast<int>(std::min<std::size_t>(j, 2)) });
			}

			s.Hull({ .On = Pelvis, .Of = MCloth, .Soft = 0.008f, .Rough = Relief::Drape, .Amount = 0.006f, .Often = 1.3f }, cloth, 3.0f);
		}

		for (int i = 0; i < 3; ++i)
		{
			const float n = static_cast<float>(i);
			s.Ball({ .On = ArmR, .Of = MMetal, .Soft = 0.004f }, { 0.012f + 0.014f * n, 0.026f - 0.045f * n, 0 }, { 0.083f - 0.006f * n, 0.04f, 0.09f - 0.004f * n }, Tilt(0, 0, -24.0f - 9.0f * n));
		}

		s.Tube({ .On = Chest, .Of = MLeather, .Soft = 0.004f }, { { { 0.13f, b.Bust * 0.9f, -0.05f }, 0.013f }, { { 0.05f, 0.06f, -0.14f }, 0.013f }, { { -0.11f, -0.1f, -0.085f }, 0.013f, -1.0f, Spine }, { { -0.11f, -0.1f, 0.085f }, 0.013f, -1.0f, Spine }, { { 0.03f, 0.05f, 0.135f }, 0.013f }, { { 0.13f, b.Bust * 0.9f, 0.05f }, 0.013f } });

		for (int i = 0; i < 6; ++i)
		{
			const float n = static_cast<float>(i);
			s.Ring({ .On = ForearmR, .Of = MExtra, .Soft = 0.005f, .Both = true }, { 0, -b.Forearm * (0.38f + 0.115f * n), 0 }, 0.045f - 0.0017f * n, 0.0165f, Tilt(0, 0, i % 2 == 0 ? 9.0f : -7.0f), 1.2f);
		}

		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of != MSkin)
				{
					return;
				}

				// Diamonds down the back, bars on the limbs, a pale belly to the tail.
				float dark = 0.0f;

				if (spot.Joint >= CoreJoints || spot.Joint == Pelvis)
				{
					dark = SmoothStep(-0.1f, 0.15f, std::sin(glm::length(spot.At * glm::vec3(0.4f, 1, 1)) * 42.0f) - 1.6f * std::abs(spot.Own.x) * 10.0f + 0.2f);
					t.Color = glm::mix(t.Color, Hex(0xE4CF92) * (0.6f + 0.8f * t.Color.g), SmoothStep(0.25f, 0.7f, -spot.Normal.y));
				}
				else if (spot.Joint == Head || spot.Joint == Neck)
				{
					// The two rings on the back of the hood.
					const glm::vec2 p(std::abs(spot.On.x) - 0.095f, spot.On.y - 0.04f);
					const float d = std::abs(glm::length(p * glm::vec2(1.0f, 0.8f)) - 0.042f) - 0.013f;
					const float back = SmoothStep(0.2f, 0.5f, spot.Normal.z);
					t.Color = glm::mix(t.Color, Hex(0xF0C040), SmoothStep(0.004f, 0.0f, d) * back);
					t.Color = glm::mix(t.Color, Hex(0x17301C), SmoothStep(0.004f, 0.0f, glm::length(p) - 0.019f) * back);
					dark = SmoothStep(0.0f, 0.3f, std::sin(spot.On.y * 120.0f + std::abs(spot.On.x) * 50.0f) - 0.55f) * 0.6f * (spot.On.y > 0.1f ? 1.0f : 0.0f) * (1.0f - back);
				}
				else
				{
					dark = SmoothStep(0.1f, 0.4f, std::sin(spot.On.y * 64.0f) + 0.6f * std::sin(std::atan2(spot.On.z, spot.On.x) * 3.0f) - 0.55f);
				}

				t.Color = glm::mix(t.Color, t.Color * glm::vec3(0.28f, 0.36f, 0.32f), dark);
			});
		return c;
	}

	Character MakeBarnaby(int team, bool away)
	{
		const Build b{ .Thigh = 0.31f, .Shin = 0.35f, .Ankle = 0.105f, .HipWide = 0.115f, .Waist = 0.17f, .Belly = 0.22f, .Bust = 0.2f, .Neck = 0.11f, .ShoulderWide = 0.215f, .ShoulderUp = 0.09f, .UpperArm = 0.25f, .Forearm = 0.24f, .Palm = 0.095f,
			.Instep = 0.155f, .Toes = 0.11f, .Heel = 0.085f, .Eye = { 0.082f, 0.105f, -0.055f }, .HeadUp = 0.1f, .HeadRadius = 0.13f, .BodyRadius = 0.24f, .HandRadius = 0.055f, .HeadSize = 1.22f, .Hunch = -3.0f, .Stoop = 8.0f, .ArmsOut = 13.0f, .LegsOut = 2.0f };
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Chest, .Points = { { side * 0.13f, 0.1f, 0.17f }, { side * 0.27f, 0.02f, 0.25f }, { side * 0.31f, -0.2f, 0.3f }, { side * 0.27f, -0.44f, 0.33f } }, .Stiff = 120.0f, .Damp = 9.0f, .Weight = 0.1f, .Most = 0.6f, .Alive = Chain::Life::Wing });
		}

		chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.04f, 0.17f }, { 0, -0.04f, 0.32f }, { 0, -0.1f, 0.5f } }, .Stiff = 120.0f, .Damp = 7.0f, .Weight = 0.1f, .Most = 0.5f, .Alive = Chain::Life::Ear });
		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 1.2f, .ArmSwing = 0.8f, .Stride = 0.85f, .Lean = 0.7f, .Sway = 1.5f, .Knees = 1.1f, .Wide = 1.15f, .Idle = 9, .Party = 9 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0x8B95A8), Hex(0x5D6579), Grain::Feather, 0.62f, 0.0f, 1.0f, 1.0f);
		s.Matters[MSkin].Grime = 0.3f;
		s.Matters[MSkin2] = Make(Hex(0x3E7D72), Hex(0x7A4E96), Grain::Feather, 0.32f, 0.35f, 0.8f, 0.8f); // The shimmering neck.
		s.Matters[MHorn] = Make(Hex(0xE79A3C), Hex(0xB46A24), Grain::Smooth, 0.4f);
		s.Matters[MHair] = Make(Hex(0xF4EFE4), Hex(0xFFFFFF), Grain::Fur, 0.85f, 0.0f, 0.8f, 0.7f); // Ermine.
		s.Matters[MHair].Grime = 0.3f;
		s.Matters[MMetal] = Make(Hex(0xF2BE4A), Hex(0x9A6A20), Grain::Brushed, 0.24f, 1.0f);
		s.Matters[MMetal].Wear = 0.5f;
		s.Matters[MCloth] = Make(k.Shirt * 0.75f, k.Shirt * 0.5f, Grain::Canvas, 0.75f);
		s.Matters[MExtra] = Make(Hex(0xC3132F), Hex(0x7A0818), Grain::Smooth, 0.1f); // Jewels.
		s.Eyes = { .Iris = Hex(0xFF7A1A), .White = Hex(0xF6E7C8), .IrisSize = 0.82f, .PupilSize = 0.42f };
		const Flesh f{ .ChestW = 0.215f, .ChestD = 0.185f, .WaistW = 0.225f, .WaistD = 0.195f, .HipW = 0.19f, .HipD = 0.165f, .Belly = 0.075f, .Neck = 0.092f, .Shoulder = 0.082f, .Arm = 0.058f, .Fore = 0.052f, .Wrist = 0.038f, .Thigh = 0.092f, .Knee = 0.056f, .Calf = 0.056f,
			.Shank = 0.04f, .Hand = 0.053f, .Boot = 0.06f, .Sleeve = 0.55f, .Leg = 0.7f, .Sock = 0.62f, .Loose = 1.0f, .Fingers = 3, .Muscle = 0.2f };
		Dress(c, f);

		// --- Head: small and round over a long shimmering throat, a proud beak.
		s.Begin(0.0135f, 1.6f, 0.014f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.11f, 0.0f }, { 0.102f, 0.1f, 0.108f });
		s.Hull({ .On = Head, .Of = MSkin2, .Soft = 0.03f, .Rough = Relief::Tufts, .Amount = 0.008f, .Often = 1.8f }, { { { 0, -0.13f, 0.0f }, 0.128f, 0.125f, Neck }, { { 0, -0.05f, 0.0f }, 0.105f, 0.105f, Neck }, { { 0, 0.05f, 0.0f }, 0.088f, 0.092f }, { { 0, 0.1f, 0.0f }, 0.07f, 0.08f } }, 2.0f);
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.03f }, { 0, -0.1f, -0.075f }, { 0.115f, 0.08f, 0.075f }); // A puffed crop.
		s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.01f }, { { { 0, 0.09f, -0.085f }, 0.038f }, { { 0, 0.088f, -0.135f }, 0.029f }, { { 0, 0.072f, -0.182f }, 0.018f }, { { 0, 0.044f, -0.2f }, 0.005f } });
		s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.006f, .Extra = Jaw }, { { { 0, 0.055f, -0.08f }, 0.027f }, { { 0, 0.05f, -0.13f }, 0.018f }, { { 0, 0.043f, -0.168f }, 0.006f } });
		s.Ball({ .On = Head, .Of = MHair, .Soft = 0.006f, .Both = true }, { 0.016f, 0.124f, -0.108f }, { 0.018f, 0.015f, 0.023f }); // The cere.
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.006f, .Both = true }, b.Eye + glm::vec3(0.004f, 0, -0.008f), { 0.034f, 0.034f, 0.034f });
		s.Cut();
		s.Matters[MMouth].Color = Hex(0xB5563C);
		Eyes(c, { .Radius = 0.031f, .Turn = 38.0f, .Lid = MSkin, .Brow = MSkin, .BrowThick = 0.013f, .BrowLong = 1.35f, .BrowUp = 1.15f, .Slant = 15.0f });

		// --- The crown: five points, jewels, a rim of ermine.
		s.Begin(0.0125f, 1.2f, 0.003f);
		const glm::vec3 seat(0.0f, 0.205f, 0.012f);
		const glm::mat3 rake = Tilt(9.0f, 0.0f, -7.0f);
		s.Ring({ .On = Head, .Of = MHair, .Soft = 0.004f, .Rough = Relief::Tufts, .Amount = 0.005f, .Often = 3.0f }, seat, 0.086f, 0.0215f, rake);
		s.Hull({ .On = Head, .Of = MMetal, .Soft = 0.004f }, { { seat + glm::vec3(0, 0.0f, 0), 0.087f }, { seat + glm::vec3(0.008f, 0.066f, 0.01f), 0.098f } }, 2.0f);
		s.Ball({ .On = Head, .Of = MCloth, .Soft = 0.004f }, seat + glm::vec3(0.008f, 0.075f, 0.01f), { 0.084f, 0.056f, 0.084f });

		for (int i = 0; i < 5; ++i)
		{
			const float a = 2.0f * Pi * (static_cast<float>(i) / 5.0f) + Pi;
			const glm::vec3 out(std::sin(a), 0.0f, std::cos(a));
			const glm::vec3 root = seat + rake * (out * 0.096f + glm::vec3(0, 0.05f, 0));
			const glm::vec3 tip = seat + rake * (out * 0.118f + glm::vec3(0, 0.155f, 0));
			s.Tube({ .On = Head, .Of = MMetal, .Soft = 0.008f }, { { root, 0.028f }, { glm::mix(root, tip, 0.5f), 0.0175f }, { tip, 0.0085f } });
			s.Ball({ .On = Head, .Of = MMetal, .Soft = 0.003f }, tip, glm::vec3(0.0175f));
			s.Ball({ .On = Head, .Of = MExtra, .Soft = 0.002f }, seat + rake * (out * 0.099f + glm::vec3(0, 0.034f, 0)), { 0.015f, 0.019f, 0.015f });
		}

		s.Ball({ .On = Head, .Of = MMetal, .Soft = 0.003f }, seat + rake * glm::vec3(0.0f, 0.145f, 0.0f), glm::vec3(0.019f));

		// --- Wings: a round shoulder and three rows of feathers a side.
		s.Begin(0.0195f, 0.9f, 0.014f);

		for (std::size_t w = 0; w < 1; ++w)
		{
			const Chain& wing = s.Bones.Chains[w];
			const auto at = [&](float n) -> glm::vec3
			{
				const std::size_t j = std::min(static_cast<std::size_t>(n), std::size_t{ 2 });
				return glm::mix(wing.Points[j], wing.Points[j + 1], n - static_cast<float>(j));
			};
			s.Tube({ .On = Chest, .Of = MSkin, .Soft = 0.015f, .Both = true }, { { at(0.0f), 0.05f, -1.0f, wing.First }, { at(1.0f), 0.062f, -1.0f, wing.First }, { at(2.0f), 0.045f, -1.0f, wing.First + 1 }, { at(3.0f), 0.022f, -1.0f, wing.First + 2 } });

			for (int i = 0; i < 9; ++i)
			{
				const float n = 0.35f + 0.3f * static_cast<float>(i);
				const glm::vec3 root = at(std::min(n, 2.95f));
				const float length = 0.23f + 0.022f * static_cast<float>(i);
				const glm::vec3 way = glm::normalize(glm::vec3(-0.22f + 0.035f * static_cast<float>(i), -1.0f, 0.34f - 0.02f * static_cast<float>(i)));
				s.Tube({ .On = Chest, .Of = i % 3 == 2 ? MatterId{ MDark } : MatterId{ MSkin }, .Soft = 0.006f, .Both = true, .Extra = wing.First + std::min(static_cast<int>(n), 2) },
					{ { root, 0.026f }, { root + way * length * 0.5f, 0.034f }, { root + way * length * 0.88f, 0.024f }, { root + way * length, 0.008f } });
			}
		}

		s.Matters[MDark] = Make(Hex(0x343A49), Hex(0x4D566B), Grain::Feather, 0.6f);
		// The fan behind.
		const Chain& fan = s.Bones.Chains[2];

		for (int i = 0; i < 7; ++i)
		{
			const float a = glm::radians(-42.0f + 14.0f * static_cast<float>(i));
			const glm::vec3 root = fan.Points[0];
			const glm::vec3 way(std::sin(a), -0.34f + 0.1f * std::cos(a), std::cos(a));
			s.Tube({ .On = Pelvis, .Of = MSkin, .Soft = 0.006f }, { { root, 0.034f, -1.0f, fan.First }, { root + way * 0.18f, 0.037f, -1.0f, fan.First }, { root + way * 0.34f, 0.04f, -1.0f, fan.First + 1 }, { root + way * 0.41f, 0.014f, -1.0f, fan.First + 1 } });
		}

		// --- The king's collar and chain.
		s.Begin(0.0185f, 1.0f, 0.02f);
		s.Tube({ .On = Chest, .Of = MHair, .Soft = 0.02f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.011f, .Often = 2.2f }, { { { 0.0f, b.Bust * 1.0f, 0.13f }, 0.055f }, { { 0.13f, b.Bust * 0.98f, 0.07f }, 0.055f }, { { 0.165f, b.Bust * 0.85f, -0.06f }, 0.05f }, { { 0.09f, b.Bust * 0.62f, -0.18f }, 0.045f }, { { 0.0f, b.Bust * 0.5f, -0.215f }, 0.04f } });
		s.Begin(0.0115f, 0.8f, 0.01f);

		for (int i = 0; i < 13; ++i)
		{
			const float a = glm::radians(-78.0f + 13.0f * static_cast<float>(i));
			s.Ball({ .On = Chest, .Of = MMetal, .Soft = 0.003f, .Hug = 0.4f }, { std::sin(a) * 0.175f, b.Bust * 0.36f - 0.085f * std::cos(a) + 0.02f, -0.105f - 0.145f * std::cos(a) }, { 0.0175f, 0.0125f, 0.0125f }, Tilt(0, 0, 45.0f * std::sin(a)));
		}

		s.Disc({ .On = Chest, .Of = MMetal, .Soft = 0.003f }, { 0, b.Bust * 0.36f - 0.1f, -0.262f }, 0.04f, 0.012f, 0.007f, Tilt(86.0f));
		s.Ball({ .On = Chest, .Of = MExtra, .Soft = 0.002f }, { 0, b.Bust * 0.36f - 0.1f, -0.272f }, { 0.019f, 0.019f, 0.013f });
		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of == MHair && spot.Joint == Chest)
				{
					// Ermine's black tails.
					const glm::vec3 cell = glm::fract(spot.At * glm::vec3(17.0f, 14.0f, 17.0f)) - 0.5f;
					const float d = glm::length(cell * glm::vec3(1.6f, 0.7f, 1.6f)) - 0.17f;
					t.Color = glm::mix(t.Color, glm::vec3(0.07f), SmoothStep(0.03f, -0.03f, d));
				}
				else if (spot.Of == MSkin2)
				{
					const float n = 0.5f + 0.5f * std::sin(spot.At.y * 60.0f + spot.Normal.x * 4.0f);
					t.Color = glm::mix(Hex(0x2F8F72), Hex(0x8A4FB0), n) * (0.55f + 0.7f * glm::length(t.Color));
				}
				else if (spot.Of == MSkin && spot.Joint >= CoreJoints)
				{
					// Bars across the wings and the fan's end.
					const float bar = spot.Joint >= CoreJoints + 6 ? SmoothStep(0.44f, 0.46f, spot.On.z) : SmoothStep(0.5f, 0.6f, std::sin(spot.At.y * 26.0f));
					t.Color = glm::mix(t.Color, Hex(0x2C313E), bar * 0.85f);
				}
			});
		return c;
	}

	Character MakeMoss(int team, bool away)
	{
		const Build b{ .Thigh = 0.31f, .Shin = 0.33f, .Ankle = 0.14f, .HipWide = 0.17f, .Waist = 0.19f, .Belly = 0.28f, .Bust = 0.36f, .Neck = 0.0f, .ShoulderWide = 0.42f, .ShoulderUp = 0.2f, .UpperArm = 0.42f, .Forearm = 0.46f, .Palm = 0.16f,
			.Instep = 0.19f, .Toes = 0.13f, .Heel = 0.12f, .Eye = { 0.062f, 0.11f, -0.13f }, .HeadUp = 0.1f, .HeadRadius = 0.17f, .BodyRadius = 0.31f, .HandRadius = 0.11f, .HeadSize = 1.15f, .Hunch = 15.0f, .Stoop = 8.0f, .ArmsOut = 17.0f, .LegsOut = 3.0f };
		std::vector<Chain> chains;

		// Hanging moss from the arms, and reeds on the back.
		for (const auto& [root, from, step] : { std::tuple<Joint, glm::vec3, glm::vec3>{ ForearmR, { 0.02f, -0.12f, 0.12f }, { 0.0f, -0.11f, 0.03f } }, { ForearmL, { -0.02f, -0.12f, 0.12f }, { 0.0f, -0.11f, 0.03f } } })
		{
			chains.push_back({ .Root = root, .Points = Along(from, step, { 0, 0, 0 }, 2), .Stiff = 25.0f, .Damp = 3.0f, .Weight = 0.6f, .Most = 1.2f });
		}

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Chest, .Points = Along({ side * 0.17f, 0.31f, 0.14f }, { side * 0.05f, 0.18f, 0.06f }, { side * 0.1f, 0, 0.1f }, 2), .Stiff = 60.0f, .Damp = 2.5f, .Weight = 0.1f, .Most = 0.7f });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 0.7f, .ArmSwing = 0.8f, .Stride = 0.9f, .Lean = 0.85f, .Sway = 1.4f, .Knees = 0.7f, .Wide = 1.4f, .Idle = 10, .Party = 10 };
		s.Matters[MSkin] = Make(Hex(0x6B5B41), Hex(0x3F3626), Grain::Rock, 0.9f, 0.0f, 1.2f, 1.6f);
		s.Matters[MHair] = Make(Hex(0x6E9A2E), Hex(0x3F6B22), Grain::Moss, 0.95f, 0.0f, 1.0f, 1.6f);
		s.Matters[MHair].Grime = 0.4f;
		s.Matters[MHair2] = Make(Hex(0x8FB23E), Hex(0x5C7F2A), Grain::Fur, 0.9f);
		s.Matters[MExtra] = Make(Hex(0xD9542B), Hex(0xF07A3A), Grain::Slime, 0.35f); // Toadstool caps.
		s.Matters[MExtra2] = Make(Hex(0xEADFC4), Hex(0xC7B48C), Grain::Skin, 0.7f);
		s.Matters[MHorn] = Make(Hex(0x6A4A2C), Hex(0x3E2A18), Grain::Wood, 0.85f);
		s.Matters[MGlow] = Make(Hex(0xFFD34A), Hex(0xFFD34A), Grain::Smooth, 0.4f);
		s.Matters[MGlow].Glow = 1.0f;
		s.Matters[MMouth] = Make(Hex(0x17130C), Hex(0x0A0805), Grain::Smooth, 0.6f);
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0xFFE27A), .White = Hex(0xD98A1C), .IrisSize = 0.75f, .PupilSize = 0.25f, .Glow = 0.9f };
		const Flesh f{ .ChestW = 0.36f, .ChestD = 0.255f, .WaistW = 0.27f, .WaistD = 0.215f, .HipW = 0.26f, .HipD = 0.205f, .Belly = 0.06f, .Neck = 0.14f, .Shoulder = 0.165f, .Arm = 0.118f, .Fore = 0.142f, .Wrist = 0.112f, .Thigh = 0.142f, .Knee = 0.108f, .Calf = 0.115f,
			.Shank = 0.088f, .Hand = 0.118f, .Boot = 0.094f, .Sleeve = 0.0f, .Leg = 0.8f, .Sock = 0.5f, .Loose = 1.0f, .Fingers = 3, .FineCell = 0.0165f, .Muscle = 0.7f };
		Dress(c, f);

		// --- Boulders for forearms and shoulders, moss lying on what faces up.
		s.Begin(0.0225f, 0.85f, 0.016f);
		const auto stone = [](Joint on) { return Brush{ .On = on, .Of = MSkin, .Soft = 0.025f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.022f, .Often = 0.7f }; };
		s.Ball(stone(ArmR), { 0.02f, 0.04f, 0 }, { 0.2f, 0.18f, 0.2f });
		s.Ball(stone(ForearmR), { 0.01f, -b.Forearm * 0.35f, 0 }, { 0.165f, 0.2f, 0.17f });
		s.Ball(stone(ForearmR), { 0.015f, -b.Forearm * 0.8f, 0 }, { 0.15f, 0.12f, 0.155f });
		const Brush moss{ .On = ArmR, .Of = MHair, .Soft = 0.018f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.018f, .Often = 1.9f };
		s.Ball(moss, { 0.0f, 0.105f, 0.0f }, { 0.185f, 0.13f, 0.19f });
		s.Ball({ .On = ForearmR, .Of = MHair, .Soft = 0.018f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.018f, .Often = 1.9f }, { 0.055f, -b.Forearm * 0.3f, 0.055f }, { 0.13f, 0.16f, 0.135f });
		// The strands.
		for (int t = 0; t < 2; ++t)
		{
			const Chain& hang = s.Bones.Chains[static_cast<std::size_t>(t)];
			const Joint on = t == 0 ? ForearmR : ForearmL;

			for (const glm::vec3& shift : { glm::vec3(0.0f), glm::vec3(0.035f, 0.05f, -0.03f), glm::vec3(-0.03f, 0.08f, 0.01f) })
			{
				s.Tube({ .On = on, .Of = MHair2, .Soft = 0.012f }, { { hang.Points[0] + shift, 0.036f, -1.0f, on }, { hang.Points[1] + shift, 0.026f, -1.0f, hang.First }, { hang.Points[2] + shift, 0.01f, -1.0f, hang.First + 1 } });
			}
		}

		// --- Head: a boulder sunk between the shoulders with a slot of a mouth.
		s.Begin(0.0165f, 1.4f, 0.012f);
		s.Ball({ .On = Head, .Of = MSkin, .Rough = Relief::Lumps, .Amount = 0.012f, .Often = 1.2f }, { 0, 0.1f, 0.0f }, { 0.165f, 0.13f, 0.15f });
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Rough = Relief::Lumps, .Amount = 0.009f, .Often = 1.4f }, { 0, 0.15f, -0.115f }, { 0.125f, 0.026f, 0.04f }, 0.02f, Tilt(14.0f));
		s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Extra = Jaw, .Rough = Relief::Lumps, .Amount = 0.011f, .Often = 1.2f }, { 0, -0.01f, -0.07f }, { 0.14f, 0.052f, 0.1f }, 0.035f);
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f }, { 0, 0.085f, -0.155f }, { 0.04f, 0.042f, 0.04f });
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.012f, .Both = true }, b.Eye + glm::vec3(0, 0, -0.02f), { 0.042f, 0.029f, 0.035f });
		s.Cut();
		CutMouth(c, { 0, 0.036f, -0.165f }, 0.1f, 0.011f, -0.014f, 0.055f);
		s.Ball({ .On = Head, .Of = MHair, .Soft = 0.016f, .Rough = Relief::Lumps, .Amount = 0.016f, .Often = 2.0f }, { 0, 0.185f, 0.03f }, { 0.158f, 0.08f, 0.15f });
		s.Tube({ .On = Head, .Of = MHair2, .Soft = 0.02f, .Extra = Jaw, .Rough = Relief::Tufts, .Amount = 0.01f, .Often = 2.0f }, { { { 0, -0.04f, -0.15f }, 0.045f }, { { 0.0f, -0.12f, -0.16f }, 0.032f }, { { 0.01f, -0.19f, -0.14f }, 0.008f } });
		s.Tube({ .On = Head, .Of = MHair2, .Soft = 0.02f, .Both = true, .Extra = Jaw, .Rough = Relief::Tufts, .Amount = 0.01f, .Often = 2.0f }, { { { 0.075f, -0.035f, -0.135f }, 0.04f }, { { 0.085f, -0.1f, -0.14f }, 0.027f }, { { 0.09f, -0.15f, -0.12f }, 0.007f } });
		s.Begin(0.0085f, 0.8f, 0.002f);
		s.Matters[MTeeth] = Make(Hex(0xB9A77C), Hex(0x6E5B34), Grain::Rock, 0.7f);
		TeethRow(c, { 0, 0.032f, -0.156f }, 0.083f, 0.021f, -0.014f, 0.048f, 5, true);
		Eyes(c, { .Radius = 0.03f, .Turn = 8.0f, .Lid = MSkin, .BrowThick = 0.0f });

		// --- What grows on him: toadstools, reeds, a stump, roots round the waist.
		s.Begin(0.0165f, 1.0f, 0.004f);

		for (const auto& [on, extra, at, r] : { std::tuple<Joint, int, glm::vec3, float>{ Head, -1, { 0.07f, 0.215f, 0.0f }, 0.062f }, { Head, -1, { 0.005f, 0.225f, 0.06f }, 0.042f }, { ArmR, ShoulderR, { -0.02f, 0.205f, 0.06f }, 0.082f }, { ArmR, ShoulderR, { 0.09f, 0.185f, 0.0f }, 0.053f }, { ArmL, ShoulderL, { -0.05f, 0.205f, 0.03f }, 0.068f } })
		{
			s.Rod({ .On = on, .Of = MExtra2, .Soft = 0.008f, .Extra = extra }, at + glm::vec3(0, -0.06f, 0), at + glm::vec3(0, r * 0.75f, 0), r * 0.36f, r * 0.28f);
			s.Ball({ .On = on, .Of = MExtra, .Soft = 0.004f, .Extra = extra }, at + glm::vec3(0, r * 0.75f, 0), { r, r * 0.66f, r });
			s.Ball({ .On = on, .Of = MExtra2, .Soft = 0.006f, .Extra = extra }, at + glm::vec3(0, r * 0.3f, 0), { r * 0.85f, r * 0.42f, r * 0.85f });
			s.Cut();
		}

		for (std::size_t t = 2; t < 4; ++t)
		{
			const Chain& reed = s.Bones.Chains[t];

			for (const glm::vec3& shift : { glm::vec3(0.0f), glm::vec3(0.05f, -0.03f, 0.04f), glm::vec3(-0.055f, -0.05f, 0.015f) })
			{
				s.Tube({ .On = Chest, .Of = MHair2, .Soft = 0.006f }, { { reed.Points[0] + shift - glm::vec3(0, 0.05f, 0), 0.0155f, -1.0f, Chest }, { reed.Points[1] + shift, 0.0135f, -1.0f, reed.First }, { reed.Points[2] + shift, 0.0125f, -1.0f, reed.First + 1 } });
				s.Rod({ .On = Chest, .Of = MHorn, .Soft = 0.003f, .Extra = reed.First + 1 }, glm::mix(reed.Points[1], reed.Points[2], 0.5f) + shift, reed.Points[2] + shift, 0.026f, 0.024f);
			}
		}

		s.Begin(0.0195f, 0.9f, 0.02f);
		s.Tube({ .On = Pelvis, .Of = MHorn, .Soft = 0.012f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.006f, .Often = 2.0f }, { { { 0.0f, 0.07f, -0.29f }, 0.03f }, { { 0.17f, 0.09f, -0.23f }, 0.034f }, { { 0.295f, 0.07f, 0.0f }, 0.032f }, { { 0.18f, 0.05f, 0.21f }, 0.032f }, { { 0.0f, 0.07f, 0.245f }, 0.03f } });
		s.Tube({ .On = Pelvis, .Of = MHorn, .Soft = 0.012f }, { { { 0.03f, 0.06f, -0.29f }, 0.027f }, { { 0.06f, -0.06f, -0.29f }, 0.021f }, { { 0.04f, -0.16f, -0.27f }, 0.007f } });
		s.Tube({ .On = Pelvis, .Of = MHorn, .Soft = 0.012f }, { { { -0.03f, 0.06f, -0.29f }, 0.027f }, { { -0.075f, -0.03f, -0.285f }, 0.02f }, { { -0.095f, -0.11f, -0.26f }, 0.006f } });
		s.Ball({ .On = Chest, .Of = MHair, .Soft = 0.02f, .Rough = Relief::Lumps, .Amount = 0.018f, .Often = 1.8f }, { 0.0f, 0.3f, 0.12f }, { 0.31f, 0.12f, 0.2f });
		PaintKit(c, team, Part::Captain, away, f,
			[](const Spot& spot, Surface& t, int)
			{
				if (spot.Of == MExtra)
				{
					// White warts.
					const glm::vec3 cell = glm::fract(spot.At * 27.0f) - 0.5f;
					const float d = glm::length(cell) - 0.27f;
					t.Color = glm::mix(t.Color, Hex(0xF6EFD8), SmoothStep(0.05f, -0.03f, d));
					t.High += 0.002f * SmoothStep(0.05f, -0.05f, d);
				}
				else if (spot.Of == MSkin)
				{
					// Moss creeps over whatever faces up; the wet runs down.
					const float n = SmoothStep(0.42f, 0.62f, 0.5f * spot.Normal.y + 0.75f * Cloud(spot.At * 11.0f));
					t.Color = glm::mix(t.Color, glm::mix(Hex(0x4C7026), Hex(0x86A63A), Noise(spot.At * 130.0f)), n);
					t.High += 0.003f * n * Noise(spot.At * 210.0f);
				}
				else if (spot.Of == MShirt || spot.Of == MShorts)
				{
					const float mud = SmoothStep(0.52f, 0.72f, Cloud(spot.At * 7.0f + 3.0f));
					t.Color = glm::mix(t.Color, Hex(0x4A3A24), mud * 0.7f);
				}
			});
		return c;
	}

	Character MakeNova(int team, bool away)
	{
		const Build b{ .Thigh = 0.43f, .Shin = 0.43f, .Ankle = 0.1f, .HipWide = 0.09f, .Waist = 0.12f, .Belly = 0.16f, .Bust = 0.2f, .Neck = 0.11f, .ShoulderWide = 0.165f, .ShoulderUp = 0.12f, .UpperArm = 0.29f, .Forearm = 0.3f, .Palm = 0.095f,
			.Instep = 0.15f, .Toes = 0.1f, .Heel = 0.08f, .Eye = { 0.068f, 0.115f, -0.095f }, .HeadUp = 0.14f, .HeadRadius = 0.17f, .BodyRadius = 0.13f, .HandRadius = 0.05f, .HeadSize = 1.2f, .Hunch = 2.0f, .Stoop = 5.0f, .ArmsOut = 6.0f, .LegsOut = 1.0f };
		std::vector<Chain> chains;

		for (const float side : { 1.0f, -1.0f })
		{
			chains.push_back({ .Root = Head, .Points = { { side * 0.05f, 0.27f, 0.0f }, { side * 0.09f, 0.37f, 0.0f }, { side * 0.15f, 0.45f, -0.02f }, { side * 0.225f, 0.475f, -0.05f } }, .Stiff = 90.0f, .Damp = 4.0f, .Weight = 0.15f, .Most = 0.8f, .Alive = Chain::Life::Wave });
		}

		Character c = Begin(team, Part::Captain, away, b, std::move(chains));
		Sculpture& s = c.Body;
		c.Style = { .Bounce = 1.0f, .ArmSwing = 0.9f, .Stride = 1.15f, .Lean = 1.0f, .Sway = 0.8f, .Knees = 1.1f, .Wide = 0.6f, .Idle = 11, .Party = 11 };
		const KitColors k = ColorsOf(team, Part::Captain, away);
		s.Matters[MSkin] = Make(Hex(0x9C7BE0), Hex(0x6A4DB8), Grain::Skin, 0.4f, 0.0f, 1.0f, 0.8f);
		s.Matters[MSkin].Grime = 0.2f;
		s.Matters[MSkin2] = Make(Hex(0xD8C4F8), Hex(0xB59AE8), Grain::Skin, 0.4f, 0.0f, 1.0f, 0.6f);
		s.Matters[MCloth] = Make(Hex(0xE6E8EE), Hex(0xB4B9C4), Grain::Smooth, 0.36f); // Shell of the suit.
		s.Matters[MCloth].Wear = 0.4f;
		s.Matters[MExtra] = Make(Hex(0x23263A), Hex(0x3C4160), Grain::Rib, 0.6f, 0.0f, 1.6f, 1.0f); // Its joints.
		s.Matters[MGlow] = Make(k.Accent, k.Accent, Grain::Smooth, 0.3f);
		s.Matters[MGlow].Glow = 1.0f;
		s.Glows = true;
		s.Eyes = { .Iris = Hex(0x1B1230), .White = Hex(0x120A24), .IrisSize = 0.4f, .PupilSize = 0.1f, .Shape = 0 };
		const Flesh f{ .ChestW = 0.15f, .ChestD = 0.108f, .WaistW = 0.104f, .WaistD = 0.085f, .HipW = 0.13f, .HipD = 0.105f, .Neck = 0.044f, .Shoulder = 0.062f, .Arm = 0.044f, .Fore = 0.045f, .Wrist = 0.036f, .Thigh = 0.076f, .Knee = 0.052f, .Calf = 0.055f,
			.Shank = 0.04f, .Hand = 0.046f, .Boot = 0.056f, .Sleeve = 1.9f, .Leg = 0.55f, .Sock = 0.9f, .Loose = 0.35f, .Fingers = 3, .Legs = MExtra, .Cell = 0.02f, .FineCell = 0.0115f, .Muscle = 0.3f };
		Dress(c, f);

		// --- Head: a great smooth bulb, wide dark eyes, a small mouth, gills for ears.
		s.Begin(0.0135f, 1.6f, 0.014f);
		s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.185f, 0.025f }, { 0.155f, 0.128f, 0.15f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.07f }, { 0, 0.07f, -0.035f }, { 0.085f, 0.075f, 0.075f });
		s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.03f, .Extra = Jaw }, { 0, 0.012f, -0.06f }, { 0.042f, 0.03f, 0.036f });
		s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.014f, .Both = true }, b.Eye + glm::vec3(0.002f, 0.0f, -0.012f), { 0.055f, 0.046f, 0.036f }, Tilt(0, -20, 26));
		s.Cut();
		s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.004f, .Both = true }, { 0.0095f, 0.062f, -0.112f }, { 0.0038f, 0.0075f, 0.008f });
		s.Cut();
		CutMouth(c, { 0, 0.034f, -0.102f }, 0.029f, 0.007f, 0.007f, 0.02f);

		for (int i = 0; i < 3; ++i)
		{
			const float n = static_cast<float>(i);
			s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.01f, .Both = true }, { { { 0.115f - 0.012f * n, 0.12f - 0.034f * n, 0.03f }, 0.016f }, { { 0.158f - 0.01f * n, 0.125f - 0.036f * n, 0.055f }, 0.0135f }, { { 0.19f - 0.012f * n, 0.14f - 0.04f * n, 0.085f }, 0.005f } });
		}

		// Eyes that shine back: big, black, a ring of light in them.
		s.Eyes = { .Iris = Hex(0x57F0FF), .White = Hex(0x140B2A), .IrisSize = 0.5f, .PupilSize = 0.4f, .Glow = 0.8f };
		Eyes(c, { .Radius = 0.04f, .Stretch = { 1.2f, 1.0f, 0.8f }, .Turn = 20.0f, .Lid = MSkin, .BrowThick = 0.0f });

		// Antennae with lights on them.
		s.Begin(0.0125f, 1.0f, 0.004f);

		{
			const Chain& feeler = s.Bones.Chains[0];
			std::vector<Stop> stops;

			for (std::size_t j = 0; j < feeler.Points.size(); ++j)
			{
				stops.push_back({ feeler.Points[j] / b.HeadSize, 0.019f - 0.0025f * static_cast<float>(j), -1.0f, feeler.First + static_cast<int>(std::min<std::size_t>(j, 2)) });
			}

			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.01f, .Both = true }, stops);
			s.Ball({ .On = Head, .Of = MGlow, .Soft = 0.004f, .Both = true, .Extra = feeler.First + 2 }, feeler.Points.back() / b.HeadSize, { 0.031f, 0.029f, 0.031f });
		}

		// --- The flight suit: a collar ring, a chest plate with a lamp, pauldrons, bracers, a jet pack.
		s.Begin(0.0155f, 1.05f, 0.012f);
		s.Groups.back().Over = true;
		s.Ring({ .On = Neck, .Of = MCloth, .Soft = 0.006f }, { 0, 0.0f, 0.004f }, 0.105f, 0.027f, Tilt(-9.0f), 1.1f);
		s.Ring({ .On = Neck, .Of = MGlow, .Soft = 0.002f, .Hug = 0.0f }, { 0, 0.022f, 0.002f }, 0.1f, 0.011f, Tilt(-9.0f));
		s.Hull({ .On = Chest, .Of = MCloth, .Soft = 0.01f }, { { { 0, -0.02f, 0.0f }, 0.13f, f.ChestD + 0.014f }, { { 0, 0.05f, 0.0f }, 0.158f, f.ChestD + 0.024f }, { { 0, b.Bust * 0.72f, 0.0f }, 0.128f, f.ChestD + 0.012f }, { { 0, b.Bust * 0.9f, 0.0f }, 0.09f, 0.092f } }, 2.6f);
		s.Disc({ .On = Chest, .Of = MExtra, .Soft = 0.004f }, { 0, 0.07f, -0.133f }, 0.037f, 0.011f, 0.006f, Tilt(88.0f));
		s.Disc({ .On = Chest, .Of = MGlow, .Soft = 0.002f }, { 0, 0.07f, -0.142f }, 0.025f, 0.01f, 0.006f, Tilt(88.0f));
		s.Ball({ .On = ArmR, .Of = MCloth, .Soft = 0.006f, .Both = true, .Extra = ShoulderR }, { 0.016f, 0.012f, 0 }, { 0.084f, 0.07f, 0.085f }, Tilt(0, 0, -22));
		s.Ring({ .On = ArmR, .Of = MExtra, .Soft = 0.004f, .Both = true }, { 0, -b.UpperArm, 0 }, 0.05f, 0.0165f, glm::mat3(1.0f), 1.6f);
		s.Hull({ .On = ForearmR, .Of = MCloth, .Soft = 0.006f, .Both = true }, { { { 0, -b.Forearm * 0.42f, 0 }, 0.062f }, { { 0, -b.Forearm * 0.62f, 0 }, 0.066f }, { { 0, -b.Forearm * 0.97f, 0 }, 0.053f } }, 2.2f);
		s.Slab({ .On = ForearmR, .Of = MGlow, .Soft = 0.002f, .Both = true, .Hug = 0.0f }, { 0.062f, -b.Forearm * 0.66f, 0 }, { 0.009f, 0.05f, 0.011f }, 0.006f);
		s.Hull({ .On = Pelvis, .Of = MExtra, .Soft = 0.004f }, { { { 0, 0.02f, 0 }, f.HipW + 0.021f, f.HipD + 0.021f }, { { 0, 0.07f, 0 }, f.HipW + 0.012f, f.HipD + 0.016f } }, 2.3f);
		s.Slab({ .On = Pelvis, .Of = MCloth, .Soft = 0.003f }, { 0, 0.045f, -0.128f }, { 0.036f, 0.026f, 0.012f }, 0.008f);
		// The pack.
		s.Slab({ .On = Chest, .Of = MCloth, .Soft = 0.01f }, { 0, 0.05f, 0.175f }, { 0.082f, 0.115f, 0.05f }, 0.036f);
		s.Hull({ .On = Chest, .Of = MCloth, .Soft = 0.008f, .Both = true }, { { { 0.093f, -0.135f, 0.19f }, 0.036f }, { { 0.093f, -0.06f, 0.19f }, 0.05f }, { { 0.093f, 0.09f, 0.19f }, 0.05f }, { { 0.093f, 0.17f, 0.18f }, 0.022f } }, 2.0f);
		s.Ring({ .On = Chest, .Of = MExtra, .Soft = 0.003f, .Both = true }, { 0.093f, -0.142f, 0.19f }, 0.037f, 0.0125f);
		s.Disc({ .On = Chest, .Of = MGlow, .Soft = 0.002f, .Both = true }, { 0.093f, -0.147f, 0.19f }, 0.03f, 0.011f, 0.005f);
		s.Slab({ .On = Chest, .Of = MGlow, .Soft = 0.002f }, { 0, 0.07f, 0.226f }, { 0.036f, 0.0095f, 0.008f }, 0.005f);
		PaintKit(c, team, Part::Captain, away, f,
			[k](const Spot& spot, Surface& t, int shirt)
			{
				if (spot.Of == MSkin && spot.Joint == Head)
				{
					// Stars on the brow.
					const float d = Cloud(spot.At * 34.0f, 2);
					t.Color = glm::mix(t.Color, Hex(0xE8DAFF), SmoothStep(0.66f, 0.74f, d) * SmoothStep(0.12f, 0.24f, spot.On.y));
				}
				else if (spot.Of == MCloth && spot.Joint == Chest && spot.At.z < 0.0f && shirt > 0)
				{
					// The number, small, on the plate.
					const std::string number = std::to_string(shirt);
					const float d = Word(number.c_str(), glm::vec2(-spot.At.x - 0.075f, spot.On.y - 0.1f) / 0.05f) * 0.05f;
					t.Color = glm::mix(t.Color, k.Shirt, SmoothStep(0.0014f, -0.0014f, d));
				}
			});
		return c;
	}

} // namespace SuperStrikers::Art
