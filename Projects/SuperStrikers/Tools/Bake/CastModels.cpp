#include "Tools/Bake/CastModelsKit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace SuperStrikers::Art
{

	namespace
	{

		enum class Pattern : std::uint8_t
		{
			Plain,
			Hoops,
			Stripes,
			Sash,
			Halves,
			Chevron,
			Yoke,	 // Shoulders of the other colour.
			Fade,	 // Flames, spray, dust: a ragged edge.
			Bolt,
			Checks,
			Pins,
			Rings,
		};

		constexpr std::array<Pattern, TeamCount> Patterns{ Pattern::Yoke, Pattern::Hoops, Pattern::Sash, Pattern::Pins, Pattern::Fade, Pattern::Chevron, Pattern::Yoke, Pattern::Bolt,
			Pattern::Halves, Pattern::Checks, Pattern::Fade, Pattern::Rings };

		float Light(const glm::vec3& c) { return glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f)); }

		glm::vec3 Contrast(const glm::vec3& on, std::initializer_list<glm::vec3> choices)
		{
			glm::vec3 best = Light(on) > 0.5f ? glm::vec3(0.07f) : glm::vec3(0.95f);
			float most = 0.0f;

			for (const glm::vec3& c : choices)
			{
				if (const float d = std::abs(Light(c) - Light(on)) + 0.25f * glm::length(c - on); d > most)
				{
					most = d;
					best = c;
				}
			}

			return best;
		}

		// 1 inside, 0 outside, over half a millimetre or so.
		float Cover(float d, float soft = 0.0018f) { return SmoothStep(soft, -soft, d); }

		void Dye(Surface& s, const glm::vec3& color, const glm::vec3& under, float t)
		{
			// The weave's own light and dark stays.
			const float shade = std::clamp(Light(s.Color) / std::max(Light(under), 0.03f), 0.5f, 1.4f);
			s.Color = glm::mix(s.Color, color * shade, t);
		}

	} // namespace

	KitColors ColorsOf(int team, Part part, bool away)
	{
		const TeamInfo& info = GetTeam(team);
		KitColors k;
		k.Accent = info.Accent;

		if (part == Part::Keeper)
		{
			// Keepers wear what nobody else on the pitch does: the accent, or its opposite when away.
			const glm::vec3 loud = glm::mix(info.Accent, glm::vec3(1.0f), 0.05f);
			k.Shirt = away ? glm::vec3(1.0f) - glm::mix(info.Accent, glm::vec3(0.5f), 0.25f) : loud;
			k.Trim = glm::vec3(0.09f, 0.09f, 0.11f);
			k.Shorts = glm::vec3(0.1f, 0.1f, 0.12f);
			k.Socks = k.Shirt * 0.9f;

			if (glm::length(k.Shirt - info.Primary) < 0.35f)
			{
				k.Shirt = Light(info.Primary) > 0.5f ? glm::vec3(0.13f, 0.14f, 0.17f) : glm::vec3(0.72f, 0.95f, 0.28f);
				k.Trim = Light(info.Primary) > 0.5f ? info.Accent : glm::vec3(0.1f);
				k.Socks = k.Shirt;
			}
		}
		else if (away)
		{
			k.Shirt = Light(info.Secondary) > 0.45f ? info.Secondary : glm::vec3(0.93f, 0.92f, 0.88f);
			k.Trim = info.Primary;
			k.Shorts = glm::mix(info.Primary, glm::vec3(0.05f), 0.25f);
			k.Socks = k.Shirt;
		}
		else
		{
			k.Shirt = info.Primary;
			k.Trim = info.Secondary;
			k.Shorts = info.Secondary;
			k.Socks = info.Primary;
		}

		k.Number = Contrast(k.Shirt, { k.Trim, k.Accent, glm::vec3(0.95f), glm::vec3(0.06f) });
		return k;
	}

	std::vector<glm::vec3> Along(const glm::vec3& from, const glm::vec3& step, const glm::vec3& bend, int joints)
	{
		std::vector<glm::vec3> points{ from };
		glm::vec3 way = step;

		for (int i = 0; i < joints; ++i)
		{
			points.push_back(points.back() + way);
			way = glm::normalize(way + bend) * glm::length(step);
		}

		return points;
	}

	Character Begin(int team, Part part, bool away, const Build& build, std::vector<Chain> chains)
	{
		const KitColors k = ColorsOf(team, part, away);
		Character c{ Sculpture(MakeSkeleton(build, std::move(chains))), Manner{}, 1024 };
		std::vector<Matter>& m = c.Body.Matters;
		m.resize(MStuffCount);
		m[MShirt] = Make(k.Shirt, k.Shirt, Grain::Knit, 0.78f);
		m[MTrim] = Make(k.Trim, k.Trim, Grain::Rib, 0.82f);
		m[MAccent] = Make(k.Accent, k.Accent, Grain::Smooth, 0.55f);
		m[MShorts] = Make(k.Shorts, k.Shorts, Grain::Knit, 0.7f);
		m[MSock] = Make(k.Socks, k.Socks, Grain::Rib, 0.88f, 0.0f, 0.8f, 0.8f);
		m[MBoot] = Make(glm::vec3(0.12f, 0.12f, 0.13f), glm::vec3(0.3f, 0.27f, 0.24f), Grain::Leather, 0.42f);
		m[MBoot].Wear = 0.8f;
		m[MSole] = Make(glm::vec3(0.86f, 0.84f, 0.78f), glm::vec3(0.4f), Grain::Smooth, 0.7f);
		m[MSole].Grime = 0.9f;
		m[MLace] = Make(k.Accent, k.Accent, Grain::Canvas, 0.8f);
		m[MGlove] = Make(k.Accent, glm::vec3(0.1f), Grain::Leather, 0.6f);
		m[MSkin] = Make(glm::vec3(0.72f, 0.5f, 0.36f), glm::vec3(0.62f, 0.32f, 0.24f), Grain::Skin, 0.55f);
		m[MSkin2] = m[MSkin];
		m[MEye] = Make(glm::vec3(0.9f), glm::vec3(0.9f), Grain::Eye, 0.12f);
		m[MMouth] = Make(glm::vec3(0.22f, 0.05f, 0.06f), glm::vec3(0.1f, 0.02f, 0.03f), Grain::Smooth, 0.35f);
		m[MTeeth] = Make(glm::vec3(0.93f, 0.89f, 0.76f), glm::vec3(0.7f, 0.58f, 0.36f), Grain::Bone, 0.3f, 0.0f, 1.0f, 0.4f);
		m[MHair] = Make(glm::vec3(0.2f, 0.13f, 0.09f), glm::vec3(0.36f, 0.25f, 0.17f), Grain::Fur, 0.7f);
		m[MHair2] = m[MHair];
		m[MMetal] = Make(glm::vec3(0.62f, 0.63f, 0.65f), glm::vec3(0.36f, 0.33f, 0.31f), Grain::Brushed, 0.36f, 1.0f);
		m[MMetal].Wear = 1.0f;
		m[MDark] = Make(glm::vec3(0.07f, 0.07f, 0.08f), glm::vec3(0.16f), Grain::Leather, 0.6f);
		m[MDark].Wear = 0.4f;
		m[MGlow] = Make(k.Accent, k.Accent, Grain::Smooth, 0.4f);
		m[MGlow].Glow = 1.0f;
		m[MGlow].Grime = 0.0f;
		m[MCloth] = Make(glm::vec3(0.3f), glm::vec3(0.22f), Grain::Canvas, 0.88f);
		m[MLeather] = Make(glm::vec3(0.36f, 0.2f, 0.11f), glm::vec3(0.55f, 0.36f, 0.2f), Grain::Leather, 0.58f);
		m[MLeather].Wear = 0.9f;
		m[MHorn] = Make(glm::vec3(0.76f, 0.68f, 0.52f), glm::vec3(0.35f, 0.25f, 0.16f), Grain::Bone, 0.5f);
		m[MExtra] = m[MCloth];
		m[MExtra2] = m[MCloth];
		return c;
	}

	void Dress(Character& c, const Flesh& f)
	{
		Sculpture& s = c.Body;
		const Build& b = s.Bones.Body;
		const float spine = b.Waist;
		const float chest = spine + b.Belly;
		const float neck = chest + b.Bust;
		const float slack = 0.011f * f.Loose;
		const Relief folds = f.Loose > 0.05f ? Relief::Folds : Relief::None;
		s.Begin(f.Cell);

		// --- Skin: arms, thighs, knees and calves.
		const float bulge = 1.0f + 0.28f * f.Muscle;
		// Slimmer where a sleeve hides it, so that no fold of the cloth is as deep as the arm.
		const float hid = f.Shirt && f.Sleeve > 0.3f ? 0.74f : 1.0f;
		const float farther = f.Sleeve > 1.0f ? 0.8f : 1.0f;
		std::vector<Stop> arm{ { { 0, 0, 0 }, f.Shoulder * (hid < 1.0f ? 0.82f : 1.0f) }, { { 0, -b.UpperArm * 0.45f, -0.006f }, f.Arm * bulge * hid } };

		if (hid < 1.0f && f.Sleeve < 0.8f)
		{
			arm.push_back({ { 0, -b.UpperArm * (std::max(f.Sleeve, 0.45f) + 0.1f), -0.004f }, f.Arm * bulge * 0.98f });
		}

		arm.push_back({ { 0, -b.UpperArm * 0.9f, 0 }, f.Fore * 0.94f * farther });
		arm.push_back({ { 0, -b.UpperArm - b.Forearm * 0.28f, 0 }, f.Fore * bulge * farther, -1.0f, ForearmR });
		arm.push_back({ { 0, -b.UpperArm - b.Forearm * 0.97f, 0 }, f.Wrist, -1.0f, ForearmR });
		s.Tube({ .On = ArmR, .Of = f.Arms, .Soft = 0.03f, .Both = true }, std::move(arm));

		if (f.Muscle > 0.3f)
		{
			s.Ball({ .On = ArmR, .Of = f.Arms, .Soft = 0.03f, .Both = true }, { 0, -b.UpperArm * 0.45f, -f.Arm * 0.35f * hid }, glm::vec3(f.Arm * 0.9f, b.UpperArm * 0.3f, f.Arm * (0.65f + 0.35f * f.Muscle)) * glm::vec3(hid, 1.0f, hid));
			// The calf: under the sock when there is one.
			s.Ball({ .On = ShinR, .Of = f.Sock > 0.55f ? MatterId{ MSock } : f.Legs, .Soft = 0.03f, .Both = true }, { 0, -b.Shin * 0.36f, f.Calf * 0.36f }, { f.Calf * 0.86f, b.Shin * 0.21f, f.Calf * (0.75f + 0.3f * f.Muscle) });
		}

		s.Tube({ .On = ThighR, .Of = f.Legs, .Soft = 0.03f, .Both = true },
			{ { { 0, 0, 0 }, f.Thigh * (f.Leg > 0.3f ? 0.78f : 0.95f) }, { { 0, -b.Thigh * 0.5f, -0.004f }, f.Thigh * 0.92f }, { { 0, -b.Thigh * 0.92f, -0.004f }, f.Knee }, { { 0, -b.Thigh - b.Shin * 0.28f, 0.004f }, f.Calf, -1.0f, ShinR },
				{ { 0, -b.Thigh - b.Shin * 0.9f, 0.004f }, f.Shank, -1.0f, ShinR } });
		s.Ball({ .On = ShinR, .Of = f.Legs, .Soft = 0.02f, .Both = true, .Hug = 0.5f }, { 0, b.Shin * 0.01f, -f.Knee * 0.55f }, { f.Knee * 0.62f, f.Knee * 0.8f, f.Knee * 0.55f });
		s.Rod({ .On = Neck, .Of = f.Arms, .Soft = 0.04f }, { 0, -0.03f, 0.005f }, { 0, b.Neck, -0.004f }, f.Neck * 1.12f, f.Neck);

		// --- Socks.
		const float top = -b.Shin * (1.0f - f.Sock);
		s.Hull({ .On = ShinR, .Of = MSock, .Soft = 0.006f, .Both = true, .Rough = folds, .Amount = 0.003f, .Often = 2.4f },
			{ { { 0, top, 0.003f }, f.Calf * 1.05f + 0.006f }, { { 0, -b.Shin * 0.45f, 0.006f }, f.Calf * (0.98f + 0.1f * f.Muscle) + 0.006f }, { { 0, -b.Shin * 0.8f, 0.004f }, f.Shank * 1.08f + 0.007f }, { { 0, -b.Shin, 0.002f }, f.Shank + 0.008f } }, 2.0f);
		s.Ring({ .On = ShinR, .Of = MTrim, .Soft = 0.004f, .Both = true }, { 0, top - 0.012f, 0.003f }, f.Calf * 1.05f - 0.001f, 0.013f, glm::mat3(1.0f), 1.5f);

		// --- Shorts: hips, then a leg each side that stands off the thigh.
		s.Hull({ .On = Pelvis, .Of = MShorts, .Soft = 0.03f },
			{ { { 0, -b.HipWide * 0.75f, 0 }, f.HipW * 0.8f, f.HipD * 0.8f }, { { 0, -0.01f, 0.004f }, f.HipW * (f.Shirt ? 0.95f : 1.0f) + slack * 0.5f, f.HipD * (f.Shirt ? 0.95f : 1.0f) + slack * 0.5f },
				{ { 0, spine * 0.75f, 0 }, f.WaistW * (f.Shirt ? 0.92f : 1.04f) + slack * 0.5f, f.WaistD * (f.Shirt ? 0.92f : 1.04f) + slack * 0.5f, Spine } });
		const float hem = -b.Thigh * f.Leg;
		s.Hull({ .On = ThighR, .Of = MShorts, .Soft = 0.035f, .Both = true, .Rough = folds == Relief::None ? Relief::None : Relief::Drape, .Amount = 0.011f * f.Loose, .Often = 1.5f },
			{ { { 0, 0.02f, 0 }, f.Thigh * 1.0f + slack * 0.5f }, { { 0.002f, hem * 0.5f, 0 }, f.Thigh * 1.02f + slack }, { { 0.006f, hem, 0 }, f.Thigh * 1.0f + slack * 2.2f, f.Thigh * 1.08f + slack * 2.2f, f.Leg > 0.95f ? ShinR : ThighR } }, 2.3f);

		// --- The trunk.
		const MatterId shirt = f.Shirt ? MShirt : f.Arms;
		const Relief cloth = f.Shirt ? folds : Relief::None;
		const float hang = f.Shirt ? slack : 0.0f;
		s.Hull({ .On = Pelvis, .Of = shirt, .Soft = f.Shirt ? 0.008f : 0.03f, .Rough = cloth, .Amount = 0.013f * f.Loose, .Often = 0.9f },
			{ { { 0, -0.045f * (0.5f + 0.5f * f.Loose), -f.Belly * 0.2f }, f.HipW + hang * 1.6f, f.HipD + hang * 1.6f }, { { 0, spine * 0.7f, -f.Belly * 0.5f }, std::max(f.WaistW, f.HipW * 0.93f) + hang * 1.4f, f.WaistD + f.Belly * 0.5f + hang * 1.4f, Spine },
				{ { 0, spine + b.Belly * 0.45f, -f.Belly * 0.4f }, glm::mix(f.WaistW, f.ChestW, 0.45f) + hang, glm::mix(f.WaistD, f.ChestD, 0.45f) + f.Belly * 0.42f + hang, Spine }, { { 0, chest + b.Bust * 0.12f, -0.004f }, f.ChestW + hang * 0.5f, f.ChestD + hang * 0.5f, Chest },
				{ { 0, chest + b.Bust * 0.5f, 0.002f }, f.ChestW * 0.98f, f.ChestD * 0.97f, Chest }, { { 0, chest + b.Bust * 0.82f, 0.006f }, glm::mix(f.ChestW, f.Neck, 0.4f), glm::mix(f.ChestD, f.Neck, 0.4f), Chest },
				{ { 0, neck - 0.005f, 0.005f }, f.Neck * 1.28f, f.Neck * 1.25f, Chest } },
			2.35f);

		if (f.Muscle > 0.2f)
		{
			// Chest and shoulder blades push through the cloth.
			s.Ball({ .On = Chest, .Of = shirt, .Soft = 0.05f, .Both = true }, { f.ChestW * 0.45f, b.Bust * 0.42f, -f.ChestD * 0.72f }, { f.ChestW * 0.5f, b.Bust * 0.34f, f.ChestD * 0.36f * (0.6f + f.Muscle) });
			s.Ball({ .On = Chest, .Of = shirt, .Soft = 0.05f, .Both = true }, { f.ChestW * 0.5f, b.Bust * 0.45f, f.ChestD * 0.7f }, { f.ChestW * 0.42f, b.Bust * 0.4f, f.ChestD * 0.34f });
		}

		// Shoulders, and the slope up to the neck.
		s.Ball({ .On = ArmR, .Of = shirt, .Soft = 0.05f, .Both = true, .Hug = 0.8f }, { -0.004f, -0.005f, 0 }, glm::vec3(f.Shoulder * 1.08f + hang * 0.6f));
		s.Rod({ .On = Chest, .Of = shirt, .Soft = 0.05f, .Both = true }, { f.Neck * 0.7f, b.Bust * 0.93f, 0.012f }, { b.ShoulderWide * 0.86f, b.ShoulderUp + f.Shoulder * 0.3f, 0.004f }, f.Neck * 0.62f, f.Shoulder * 0.72f);

		if (f.Shirt && f.Sleeve > 0.0f)
		{
			const float to = f.Sleeve <= 1.0f ? -b.UpperArm * f.Sleeve : -b.UpperArm - b.Forearm * (f.Sleeve - 1.0f);
			const float cuff = f.Sleeve <= 1.0f ? f.Arm * bulge * 1.06f + slack * 1.9f : f.Wrist * 1.12f + slack * 1.2f;
			std::vector<Stop> sleeve{ { { 0, 0.01f, 0 }, f.Shoulder * 1.02f + slack * 0.4f }, { { 0, -b.UpperArm * std::min(f.Sleeve, 1.0f) * 0.5f, 0 }, f.Arm * bulge * 1.05f + slack * 1.5f } };

			if (f.Sleeve > 1.0f)
			{
				sleeve.push_back({ { 0, -b.UpperArm, 0 }, f.Fore * 1.05f + slack * 1.4f, -1.0f, ForearmR });
				sleeve.push_back({ { 0, -b.UpperArm - b.Forearm * 0.35f, 0 }, f.Fore * bulge * 1.02f + slack * 1.2f, -1.0f, ForearmR });
			}

			sleeve.push_back({ { 0, to, 0 }, cuff, -1.0f, f.Sleeve > 1.0f ? ForearmR : ArmR });
			s.Hull({ .On = ArmR, .Of = MShirt, .Soft = 0.03f, .Both = true, .Rough = folds, .Amount = 0.009f * f.Loose, .Often = 1.9f }, std::move(sleeve), 2.0f);
			s.Ring({ .On = ArmR, .Of = MTrim, .Soft = 0.004f, .Both = true, .Hug = 0.0f }, { 0, to + 0.013f, 0 }, cuff - 0.004f, 0.012f, glm::mat3(1.0f), 1.4f);
		}

		if (f.Shirt)
		{
			s.Ring({ .On = Neck, .Of = MTrim, .Soft = 0.006f, .Hug = 0.6f }, { 0, -0.002f, 0.004f }, f.Neck * 1.2f, 0.014f, Tilt(-12.0f), 1.4f);
		}

		// --- Hands and boots, finer.
		s.Begin(f.FineCell, 1.05f, 0.012f);
		const float grow = f.Gloves ? 1.5f : 1.0f;
		const float w = f.Hand * grow;
		const float palm = b.Palm * (f.Gloves ? 1.25f : 1.0f);
		const MatterId hand = f.Gloves ? MGlove : f.Hands;
		s.Slab({ .On = HandR, .Of = hand, .Soft = 0.02f, .Both = true }, { 0, -palm * 0.5f, 0 }, { w * 0.4f, palm * 0.54f, w * 0.96f }, w * 0.36f);
		s.Rod({ .On = HandR, .Of = hand, .Soft = 0.03f, .Both = true }, { 0, 0.02f, 0 }, { 0, -palm * 0.4f, 0 }, f.Wrist * (f.Gloves ? 1.3f : 0.98f), w * 0.5f);
		s.Ball({ .On = HandR, .Of = hand, .Soft = 0.02f, .Both = true }, { -w * 0.16f, -palm * 0.42f, -w * 0.62f }, { w * 0.36f, palm * 0.36f, w * 0.42f });

		for (int i = 0; i < f.Fingers; ++i)
		{
			const float n = f.Fingers > 1 ? static_cast<float>(i) / static_cast<float>(f.Fingers - 1) : 0.5f;
			const float z = glm::mix(-0.76f, 0.76f, n) * w;
			const float r = w * 0.86f / static_cast<float>(f.Fingers) * (f.Gloves ? 1.12f : 1.04f);
			const float length = palm * (f.Fingers == 3 ? 0.85f : 0.98f) * (1.0f - 0.55f * (n - 0.4f) * (n - 0.4f));
			s.Tube({ .On = HandR, .Of = hand, .Soft = 0.008f, .Both = true },
				{ { { 0, -palm * 0.8f, z * 0.95f }, r * 1.06f }, { { -w * 0.02f, -palm - length * 0.35f, z * 1.03f }, r * 1.04f, -1.0f, FingersR }, { { -w * 0.16f, -palm - length * 0.75f, z * 1.03f }, r, -1.0f, FingersR }, { { -w * 0.34f, -palm - length, z * 1.0f }, r * 0.9f, -1.0f, FingersR } });
		}

		s.Tube({ .On = HandR, .Of = hand, .Soft = 0.012f, .Both = true },
			{ { { -w * 0.1f, -palm * 0.28f, -w * 0.7f }, w * 0.34f }, { { -w * 0.22f, -palm * 0.62f, -w * 1.2f }, w * 0.29f, -1.0f, ThumbR }, { { -w * 0.34f, -palm * 1.0f, -w * 1.36f }, w * 0.25f, -1.0f, ThumbR } });

		if (f.Gloves)
		{
			s.Hull({ .On = HandR, .Of = MGlove, .Soft = 0.006f, .Both = true, .Extra = ForearmR }, { { { 0, 0.055f, 0 }, f.Wrist * 1.75f }, { { 0, -0.005f, 0 }, f.Wrist * 1.5f } }, 2.0f);
			s.Ring({ .On = HandR, .Of = MDark, .Soft = 0.003f, .Both = true, .Extra = ForearmR }, { 0, 0.024f, 0 }, f.Wrist * 1.58f, 0.012f, glm::mat3(1.0f), 1.3f);
			// Latex on the palm, a pad on the back.
			s.Slab({ .On = HandR, .Of = MTeeth, .Both = true }, { -w * 0.62f, -palm * 0.95f, 0 }, { w * 0.42f, palm * 1.1f, w * 1.3f }, 0.01f);
			s.Tint();
			s.Slab({ .On = HandR, .Of = MDark, .Both = true }, { w * 0.45f, -palm * 0.45f, 0 }, { w * 0.3f, palm * 0.34f, w * 0.66f }, 0.012f);
			s.Raise(0.005f);
		}

		if (!f.Boots)
		{
			return;
		}

		const float a = b.Ankle;
		const float t = f.Boot;
		const float front = b.Instep + b.Toes;
		const float sole = -a + 0.017f;
		const Brush upper{ .On = FootR, .Of = MBoot, .Soft = 0.025f, .Both = true };
		const Brush toe{ .On = FootR, .Of = MBoot, .Soft = 0.025f, .Both = true, .Extra = ToeR };
		s.Hull(upper, { { { 0, a * 0.42f, 0.004f }, f.Shank * 1.18f + 0.01f }, { { 0, -a * 0.1f, 0.004f }, t * 0.8f, t * 0.95f }, { { 0, -a * 0.62f, 0.004f }, t * 0.86f, t * 1.1f } }, 2.0f);
		s.Ball(upper, { 0, -a * 0.52f, b.Heel - t * 0.86f }, { t * 0.86f, a * 0.5f, t * 0.9f });
		s.Rod(upper, { 0, -a * 0.28f, -t * 0.4f }, { 0, -a * 0.58f, -b.Instep * 0.92f }, t * 0.74f, t * 0.72f);
		s.Ball(toe, { 0, -a * 0.62f, -(front - t * 1.15f) }, { t * 1.0f, a * 0.4f, t * 1.22f });
		// The sole.
		const Brush under{ .On = FootR, .Of = MSole, .Soft = 0.006f, .Both = true };
		const Brush ahead{ .On = FootR, .Of = MSole, .Soft = 0.006f, .Both = true, .Extra = ToeR };
		s.Disc(ahead, { 0, sole, -(front - t * 1.04f) }, t * 1.05f, 0.015f, 0.01f);
		s.Disc(under, { 0, sole, b.Heel - t * 0.86f }, t * 0.9f, 0.015f, 0.01f);
		s.Slab(under, { 0, sole, (b.Heel - front) * 0.5f }, { t * 0.84f, 0.015f, (front + b.Heel) * 0.5f - t * 0.9f }, 0.01f);

		for (const glm::vec2& stud : { glm::vec2(0.55f, 0.72f), glm::vec2(-0.55f, 0.72f), glm::vec2(0.62f, 0.42f), glm::vec2(-0.62f, 0.42f), glm::vec2(0.42f, -0.24f), glm::vec2(-0.42f, -0.24f) })
		{
			const bool forward = stud.y > 0.5f;
			s.Disc(forward ? Brush{ .On = FootR, .Of = MDark, .Soft = 0.003f, .Both = true, .Extra = ToeR } : Brush{ .On = FootR, .Of = MDark, .Soft = 0.003f, .Both = true }, { stud.x * t, -a + 0.006f, -stud.y * front }, t * 0.2f, 0.011f, 0.005f);
		}

		// Toe cap, stripes, laces.
		s.Ball({ .On = FootR, .Of = MAccent, .Both = true }, { 0, -a * 0.75f, -front }, { t * 1.2f, a * 0.42f, t * 0.75f });
		s.Raise(0.002f, 0.004f);

		for (int i = 0; i < 2; ++i)
		{
			s.Slab({ .On = FootR, .Of = MAccent, .Both = true }, { 0, -a * 0.5f, -b.Instep * (0.22f + 0.24f * static_cast<float>(i)) }, { t * 1.5f, a * 0.62f, t * 0.13f }, 0.004f, Tilt(-28.0f));
			s.Tint();
		}

		s.Slab({ .On = FootR, .Of = MDark, .Both = true }, { 0, -a * 0.02f, -b.Instep * 0.55f }, { t * 0.3f, a * 0.5f, b.Instep * 0.5f }, 0.01f, Tilt(-20.0f));
		s.Tint();

		for (int i = 0; i < 4; ++i)
		{
			const float n = static_cast<float>(i) / 3.0f;
			const glm::vec3 mid(0, glm::mix(-a * 0.28f + t * 0.72f, -a * 0.58f + t * 0.7f, n * 0.9f) + 0.002f, glm::mix(-t * 0.55f, -b.Instep * 0.88f, n) - t * 0.18f);
			s.Rod({ .On = FootR, .Of = MLace, .Soft = 0.003f, .Both = true, .Hug = 0.3f }, mid + glm::vec3(-t * 0.42f, -0.006f, 0.006f), mid + glm::vec3(t * 0.42f, -0.006f, -0.006f), 0.0085f, 0.0085f);
		}
	}

	void PaintKit(Character& c, int team, Part part, bool away, const Flesh& f, Painter then)
	{
		const KitColors k = ColorsOf(team, part, away);
		const Build b = c.Body.Bones.Body;
		const float pelvis = c.Body.Bones.Offset[Pelvis].y;
		const float chest = pelvis + b.Waist + b.Belly;
		const float neck = chest + b.Bust;
		const Pattern pattern = part == Part::Keeper ? Pattern::Chevron : Patterns[static_cast<std::size_t>(ClubOf(team))];
		const std::string name = GetTeam(team).Short;
		const float wide = f.ChestW;
		c.Body.Paint = [=](const Spot& spot, Surface& s, int shirt)
		{
			const glm::vec3& p = spot.At;

			if (spot.Of == MShirt)
			{
				const bool trunk = spot.Joint != ArmL && spot.Joint != ArmR && spot.Joint != ForearmL && spot.Joint != ForearmR;
				const float high = (p.y - pelvis) / std::max(neck - pelvis, 0.05f); // 0 hem .. 1 collar.
				const float x = p.x / wide;
				float other = 0.0f;
				const float r = 0.0022f / wide;

				switch (pattern)
				{
				case Pattern::Plain:
					break;
				case Pattern::Hoops:
					other = trunk ? SmoothStep(-0.05f, 0.05f, std::sin(high * 4.0f * 2.0f * Pi + 0.6f)) : SmoothStep(-0.05f, 0.05f, std::sin(spot.On.y * 60.0f / (b.UpperArm / 0.29f)));
					break;
				case Pattern::Stripes:
					other = trunk ? SmoothStep(-0.06f, 0.06f, std::cos(x * 3.0f * Pi)) : 0.0f;
					break;
				case Pattern::Sash:
				{
					const float d = std::abs(x * (p.z < 0.0f ? -0.62f : 0.62f) + high - 0.56f) - 0.13f;
					other = trunk ? Cover(d, r) : 0.0f;
					const float line = std::abs(std::abs(x * (p.z < 0.0f ? -0.62f : 0.62f) + high - 0.56f) - 0.17f) - 0.014f;

					if (trunk)
					{
						Dye(s, k.Accent, k.Shirt, Cover(line, r));
					}

					break;
				}
				case Pattern::Halves:
					other = p.x > 0.0f ? 1.0f : 0.0f;
					other = trunk ? SmoothStep(-r * wide, r * wide, p.x) : other;
					break;
				case Pattern::Chevron:
				{
					const float v = high + 0.42f * std::abs(x);
					other = trunk ? std::max(Cover(std::abs(v - 0.74f) - 0.055f, r), Cover(std::abs(v - 0.56f) - 0.03f, r)) : 0.0f;
					break;
				}
				case Pattern::Yoke:
					other = trunk ? Cover(0.8f - high + 0.1f * std::abs(x), r) : Cover(-spot.On.y - b.UpperArm * 0.16f, r * wide);

					if (trunk)
					{
						Dye(s, k.Accent, k.Shirt, Cover(std::abs(0.77f - high + 0.1f * std::abs(x)) - 0.013f, r));
					}

					break;
				case Pattern::Fade:
				{
					const float edge = 0.36f + 0.2f * (Noise({ p.x * 26.0f, p.y * 5.0f, p.z * 26.0f }) - 0.5f) + 0.16f * (Noise(p * 44.0f) - 0.5f);
					other = trunk ? SmoothStep(edge + 0.02f, edge - 0.02f, high) : 0.0f;
					Dye(s, k.Accent, k.Shirt, trunk ? 0.8f * SmoothStep(edge + 0.075f, edge + 0.05f, high) * (1.0f - other) : 0.0f);
					break;
				}
				case Pattern::Bolt:
				{
					const float zig = std::abs(glm::fract(high * 2.4f) - 0.5f) * 0.9f - 0.22f;
					other = trunk ? Cover(std::abs(x + zig) - 0.15f, r) : 0.0f;
					break;
				}
				case Pattern::Checks:
				{
					const float a = std::sin(x * 2.5f * Pi + Pi * 0.5f) * std::sin(high * 4.0f * Pi);
					other = trunk && high < 0.98f ? SmoothStep(-0.05f, 0.05f, a) * 0.9f : 0.0f;
					break;
				}
				case Pattern::Pins:
					other = trunk ? Cover(std::abs(glm::fract(x * 3.5f + 0.5f) - 0.5f) - 0.05f, r * 3.5f) : 0.0f;
					break;
				case Pattern::Rings:
				{
					const float d = glm::length(glm::vec2(x, (high - 0.62f) * 1.5f));
					other = trunk ? std::max(Cover(std::abs(d - 0.55f) - 0.055f, r), Cover(std::abs(d - 0.86f) - 0.03f, r)) : 0.0f;
					break;
				}
				}

				Dye(s, k.Trim, k.Shirt, other);
				const bool back = p.z > 0.0f;

				if (trunk && std::abs(spot.Normal.z) > 0.25f)
				{
					// A number has a dark edge, so it reads on any pattern.
					const float tall = (neck - pelvis) * 0.52f;
					const glm::vec3 edge = Light(k.Number) > 0.5f ? glm::vec3(0.05f) : glm::vec3(0.95f);

					if (back && shirt > 0)
					{
						const std::string number = std::to_string(shirt);
						const float d = Word(number.c_str(), glm::vec2(p.x, p.y - glm::mix(pelvis, neck, 0.58f)) / tall) * tall;
						Dye(s, edge, k.Shirt, Cover(d - tall * 0.045f));
						s.Color = glm::mix(s.Color, k.Number * (0.92f + 0.08f * Noise(p * 90.0f)), Cover(d));
						s.High += 0.0007f * Cover(d);
						s.Rough = glm::mix(s.Rough, 0.5f, Cover(d));
					}
					else if (!back && part != Part::Captain)
					{
						const float size = (neck - pelvis) * 0.2f;
						const float d = Word(name.c_str(), glm::vec2(-p.x, p.y - glm::mix(pelvis, neck, 0.62f)) / size) * size;
						Dye(s, edge, k.Shirt, Cover(d - size * 0.07f));
						s.Color = glm::mix(s.Color, k.Number, Cover(d));
						s.High += 0.0006f * Cover(d);
					}
				}
			}
			else if (spot.Of == MShorts && (spot.Joint == ThighL || spot.Joint == ThighR))
			{
				// Piping down the side.
				const float side = std::abs(std::atan2(spot.On.z, spot.On.x)) * f.Thigh;
				Dye(s, k.Shirt, k.Shorts, Cover(side - f.Thigh * 0.2f));
				Dye(s, k.Accent, k.Shorts, Cover(std::abs(side - f.Thigh * 0.3f) - 0.004f));
			}
			else if (spot.Of == MSock)
			{
				const float y = -spot.On.y / b.Shin;
				Dye(s, k.Trim, k.Socks, Cover(std::abs(y - (1.0f - f.Sock) - 0.17f) - 0.045f, 0.01f));
			}

			if (then)
			{
				then(spot, s, shirt);
			}
		};
	}

	void Eyes(Character& c, const EyeShape& e)
	{
		Sculpture& s = c.Body;
		// As the head was modelled, before HeadSize.
		const float x = s.Bones.Body.Eye.x / s.Bones.Body.HeadSize;
		const float up = s.Bones.Body.HeadRadius / s.Bones.Body.HeadSize * 0.4f;
		const float r = e.Radius;
		s.Begin(e.Cell > 0.0f ? e.Cell : std::clamp(r * 0.24f, 0.006f, 0.013f), 1.9f, 0.002f);
		s.Ball({ .On = EyeR, .Of = MEye, .Soft = 0.0f, .Both = true }, { 0, 0, 0 }, r * e.Stretch, Tilt(0.0f, -e.Turn));

		if (!e.Lids)
		{
			return;
		}

		s.Begin(std::clamp(r * 0.26f, 0.007f, 0.014f), 1.2f, 0.002f);
		s.Ball({ .On = Lids, .Of = e.Lid, .Soft = 0.0f, .Both = true }, { x, r * e.Stretch.y * 0.36f, r * e.Stretch.z * 0.26f }, r * e.Stretch * glm::vec3(1.13f, 1.08f, 1.1f), Tilt(0.0f, -e.Turn));

		if (e.BrowThick > 0.0f)
		{
			// From the inner end to the outer, bent over the eye.
			const float half = r * e.Stretch.x * e.BrowLong;
			const float lift = r * e.Stretch.y * e.BrowUp - up;
			const float slant = std::tan(glm::radians(e.Slant)) * half;
			const float front = -r * e.Stretch.z * 0.86f;
			s.Tube({ .On = BrowR, .Of = e.Brow, .Soft = 0.0f, .Both = true },
				{ { { -half, lift - slant, front * 0.92f }, e.BrowThick * 1.1f }, { { -half * 0.2f, lift + slant * 0.4f + r * 0.1f, front * 1.12f }, e.BrowThick * 1.25f }, { { half, lift + slant * 0.6f - r * 0.12f, front * 0.5f }, e.BrowThick * 0.6f } });
		}
	}

	void CutMouth(Character& c, const glm::vec3& middle, float half, float open, float smile, float round)
	{
		c.Body.Tube({ .On = Head, .Of = MMouth, .Soft = 0.008f }, { { middle + glm::vec3(-half, smile, round), open * 0.45f }, { middle + glm::vec3(-half * 0.55f, smile * 0.25f, round * 0.3f), open * 0.85f }, { middle, open }, { middle + glm::vec3(half * 0.55f, smile * 0.25f, round * 0.3f), open * 0.85f }, { middle + glm::vec3(half, smile, round), open * 0.45f } });
		c.Body.Cut();
	}

	void TeethRow(Character& c, const glm::vec3& middle, float half, float tall, float smile, float round, int count, bool lower, float sharp)
	{
		for (int i = 0; i < count; ++i)
		{
			const float n = (static_cast<float>(i) + 0.5f) / static_cast<float>(count) * 2.0f - 1.0f;
			const float turn = std::atan2(round * 2.0f * n, half);
			const glm::vec3 at = middle + glm::vec3(n * half, smile * n * n + (lower ? -1.0f : 1.0f) * tall * 0.4f, round * n * n);
			const float wide = half / static_cast<float>(count) * 0.98f;
			const Brush brush{ .On = Head, .Of = MTeeth, .Soft = 0.0f, .Extra = lower ? static_cast<int>(Jaw) : static_cast<int>(Head) };

			if (sharp > 0.0f)
			{
				c.Body.Rod(brush, at + glm::vec3(0, (lower ? -0.4f : 0.4f) * tall, 0), at + glm::vec3(0, (lower ? 0.8f : -0.8f) * tall * (0.6f + sharp * std::abs(n)), -0.002f), wide * 1.05f, wide * 0.15f);
			}
			else
			{
				c.Body.Slab(brush, at, { wide, tall * 0.62f, wide * 0.7f + 0.003f }, 0.003f, glm::mat3_cast(AboutY(glm::degrees(-turn))));
			}
		}
	}

	void Rivets(Character& c, const Brush& brush, const std::vector<glm::vec3>& at, float size)
	{
		for (const glm::vec3& p : at)
		{
			c.Body.Ball(brush, p, glm::vec3(size));
		}
	}

	namespace
	{

		// The same body in the opposite colours, a shade darker, with red eyes that glow. The kit is
		// opposite already, and so is what else is in its colours. What is nearly black, like coats
		// and hats, has no opposite: it takes the shirt's colour, to be told apart from far away.
		void TurnEvil(Character& c, const KitColors& kit)
		{
			std::array<bool, MStuffCount> turns{};

			for (const Stuff what : { MSkin, MSkin2, MHair, MHair2, MHorn, MCloth, MLeather, MExtra, MExtra2 })
			{
				const glm::vec3& color = c.Body.Matters[what].Color;
				turns[what] = std::ranges::none_of(std::array{ kit.Shirt, kit.Trim, kit.Accent, kit.Shorts }, [&](const glm::vec3& own) { return glm::length(own - color) < 0.12f; });
			}

			turns[MCloth] = turns[MCloth] || Light(c.Body.Matters[MCloth].Color) < 0.2f; // Black shorts are no reason.
			c.Body.Eyes.Iris = { 1.0f, 0.12f, 0.05f };
			c.Body.Eyes.White = { 0.1f, 0.03f, 0.04f };
			c.Body.Eyes.Glow = 1.0f;
			c.Body.Glows = true;
			c.Body.Paint = [paint = std::move(c.Body.Paint), turns, dark = kit.Shirt](const Spot& spot, Surface& s, int shirt)
			{
				if (paint)
				{
					paint(spot, s, shirt);
				}

				if (spot.Of >= turns.size() || !turns[spot.Of])
				{
					return;
				}

				const auto across = [](const glm::vec3& color) { return std::max({ color.x, color.y, color.z }) + std::min({ color.x, color.y, color.z }) - color; };
				const float light = Light(s.Color);
				const glm::vec3 turned = across(s.Color) * glm::mix(0.9f, 0.42f, light);
				s.Color = glm::mix(dark * (0.4f + 1.6f * light), turned, SmoothStep(0.14f, 0.3f, light));
				s.Glow = across(s.Glow);
			};
		}

		Character MakeOne(int team, Part part, bool away)
		{
			if (part != Part::Captain)
			{
				return MakeCrew(team, part == Part::Keeper, away);
			}

			switch (ClubOf(team))
			{
			case 0:
				return MakeGantry(team, away);
			case 1:
				return MakeMarlow(team, away);
			case 2:
				return MakeVixa(team, away);
			case 3:
				return MakeMort(team, away);
			case 4:
				return MakeEmber(team, away);
			case 5:
				return MakeTamba(team, away);
			case 6:
				return MakeYrsa(team, away);
			case 7:
				return MakeOhma(team, away);
			case 8:
				return MakeZephra(team, away);
			case 9:
				return MakeBarnaby(team, away);
			case 10:
				return MakeMoss(team, away);
			default:
				return MakeNova(team, away);
			}
		}

	} // namespace

	Character MakeCharacter(int team, Part part, bool away)
	{
		Character c = MakeOne(team, part, away);

		if (IsEvil(team))
		{
			TurnEvil(c, ColorsOf(team, part, away));
		}

		return c;
	}

	Sculpture MakeIceBlock()
	{
		// One metre high, from the ground up; stretched over whoever is in it.
		Build build;
		Sculpture s(MakeSkeleton(build, {}));
		s.Matters.resize(1);
		s.Matters[0] = Make({ 0.78f, 0.92f, 0.98f }, { 0.95f, 0.99f, 1.0f }, Grain::Rock, 0.12f, 0.0f, 2.0f, 0.5f);
		s.Matters[0].Grime = 0.0f;
		s.Begin(0.034f);
		const float down = -s.Bones.Offset[Pelvis].y;
		s.Slab({ .On = Pelvis, .Of = 0, .Rough = Relief::Lumps, .Amount = 0.02f, .Often = 0.5f }, { 0, down + 0.5f, 0 }, { 0.3f, 0.5f, 0.26f }, 0.05f, Tilt(2.0f, 11.0f, -2.0f));

		for (int i = 0; i < 9; ++i)
		{
			const float turn = static_cast<float>(i) * 2.4f;
			const float up = Noise({ turn, 1.0f, 2.0f });
			const glm::vec3 root(std::cos(turn) * 0.22f, down + 0.05f + 0.5f * up, std::sin(turn) * 0.2f);
			s.Blade({ .On = Pelvis, .Of = 0, .Soft = 0.02f }, root, root + glm::vec3(std::cos(turn) * 0.2f, 0.24f + 0.2f * up, std::sin(turn) * 0.18f), glm::vec3(-std::sin(turn), 0, std::cos(turn)), 0.09f, 0.02f, 0.05f);
		}

		return s;
	}

} // namespace SuperStrikers::Art
