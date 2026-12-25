#include "Tools/Bake/CastModelsKit.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>

// The crews: one small body for each side, and the same kind grown up to keep goal in big gloves.
namespace SuperStrikers::Art
{

	namespace
	{

		// What a kind starts from: its proportions as a minion; a keeper is them grown.
		struct Kind
		{
			Build Shape;
			Flesh Body;
			std::vector<Chain> Chains;
		};

		Build Small()
		{
			return { .Thigh = 0.235f, .Shin = 0.235f, .Ankle = 0.085f, .HipWide = 0.075f, .Waist = 0.09f, .Belly = 0.11f, .Bust = 0.14f, .Neck = 0.035f, .ShoulderWide = 0.135f, .ShoulderUp = 0.09f, .UpperArm = 0.18f, .Forearm = 0.175f, .Palm = 0.066f, .Instep = 0.115f,
				.Toes = 0.075f, .Heel = 0.062f, .Eye = { 0.055f, 0.13f, -0.12f }, .HeadUp = 0.13f, .HeadRadius = 0.15f, .BodyRadius = 0.12f, .HandRadius = 0.036f, .Hunch = 4.0f, .Stoop = 6.0f, .ArmsOut = 9.0f, .LegsOut = 2.0f };
		}

		Flesh Slight()
		{
			return { .ChestW = 0.122f, .ChestD = 0.096f, .WaistW = 0.11f, .WaistD = 0.092f, .HipW = 0.112f, .HipD = 0.094f, .Belly = 0.015f, .Neck = 0.045f, .Shoulder = 0.05f, .Arm = 0.036f, .Fore = 0.034f, .Wrist = 0.026f, .Thigh = 0.056f, .Knee = 0.041f, .Calf = 0.043f, .Shank = 0.031f,
				.Hand = 0.038f, .Boot = 0.046f, .Sleeve = 0.6f, .Leg = 0.75f, .Sock = 0.75f, .Loose = 0.75f, .Fingers = 3, .Cell = 0.0185f, .FineCell = 0.0115f, .Muscle = 0.15f };
		}

		void Grow(Kind& kind, float by)
		{
			Build& b = kind.Shape;
			// Longer in arm and leg than all over: they are to look like keepers, not like toys enlarged.
			const float limb = by * 1.12f;
			b.Thigh *= limb;
			b.Shin *= limb;
			b.UpperArm *= limb * 1.08f;
			b.Forearm *= limb * 1.08f;

			for (float* length : { &b.Ankle, &b.HipWide, &b.Waist, &b.Belly, &b.Bust, &b.Neck, &b.ShoulderUp, &b.Palm, &b.Instep, &b.Toes, &b.Heel, &b.BodyRadius, &b.HandRadius })
			{
				*length *= by;
			}

			b.ShoulderWide *= by * 1.15f;
			b.HandRadius *= 1.3f;
			b.HeadSize *= 1.0f + (by - 1.0f) * 0.68f;
			Flesh& f = kind.Body;

			for (float* width : { &f.ChestD, &f.WaistW, &f.WaistD, &f.HipW, &f.HipD, &f.Belly, &f.Neck, &f.Arm, &f.Fore, &f.Wrist, &f.Thigh, &f.Knee, &f.Calf, &f.Shank, &f.Hand, &f.Boot })
			{
				*width *= by;
			}

			f.ChestW *= by * 1.14f;
			f.Shoulder *= by * 1.12f;
			f.Muscle = std::max(f.Muscle, 0.55f);
			f.Gloves = true;
			f.Fingers = std::max(f.Fingers, 4);
			f.Sleeve = 1.85f;
			f.Sock = 0.8f;
			f.Cell = 0.0205f;
			f.FineCell = 0.0145f;

			for (Chain& chain : kind.Chains)
			{
				if (chain.Root < Head || chain.Root > BrowR)
				{
					for (glm::vec3& point : chain.Points)
					{
						point *= by;
					}
				}
			}
		}

		Kind KindOf(int team)
		{
			Kind kind{ Small(), Slight(), {} };
			Build& b = kind.Shape;
			Flesh& f = kind.Body;
			const auto pair = [&](Joint root, const glm::vec3& from, const glm::vec3& step, const glm::vec3& bend, int joints, float stiff, Chain::Life life)
			{
				for (const float side : { 1.0f, -1.0f })
				{
					const glm::vec3 x(side, 1, 1);
					kind.Chains.push_back({ .Root = root, .Points = Along(from * x, step * x, bend * x, joints), .Stiff = stiff, .Damp = 5.0f, .Weight = 0.15f, .Most = 0.7f, .Alive = life });
				}
			};

			switch (team)
			{
			case 0: // Boltlings.
				b.Eye = { 0.056f, 0.115f, -0.112f };
				kind.Chains.push_back({ .Root = Head, .Points = { { 0.05f, 0.235f, 0.02f }, { 0.055f, 0.31f, 0.025f }, { 0.06f, 0.385f, 0.03f } }, .Stiff = 220.0f, .Damp = 4.0f, .Weight = 0.0f, .Most = 0.6f });
				f.Fingers = 3;
				break;
			case 1: // Barnacles: a crab under a shell.
				b.Eye = { 0.062f, 0.235f, -0.06f };
				b.Belly = 0.09f;
				b.ShoulderWide = 0.15f;
				f.ChestW = 0.14f;
				f.WaistW = 0.135f;
				f.HipW = 0.125f;
				f.Hand = 0.047f;
				break;
			case 2: // Fox kits.
				b.Eye = { 0.056f, 0.12f, -0.108f };
				kind.Chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.0f, 0.08f }, { 0, 0.0f, 0.2f }, { 0, 0.1f, 0.3f }, { 0, 0.23f, 0.33f } }, .Stiff = 60.0f, .Damp = 5.0f, .Weight = 0.1f, .Most = 0.8f, .Alive = Chain::Life::Wave });
				pair(Head, { 0.08f, 0.2f, 0.01f }, { 0.036f, 0.085f, 0.01f }, { 0, 0, 0 }, 2, 170.0f, Chain::Life::Ear);
				f.ChestW = 0.108f;
				f.WaistW = 0.092f;
				break;
			case 3: // Bonelets.
				b.Eye = { 0.052f, 0.125f, -0.092f };
				b.Neck = 0.06f;
				f.ChestW = 0.11f;
				f.WaistW = 0.08f;
				f.WaistD = 0.07f;
				f.HipW = 0.092f;
				f.Neck = 0.026f;
				f.Shoulder = 0.041f;
				f.Arm = 0.0215f;
				f.Fore = 0.0225f;
				f.Wrist = 0.021f;
				f.Thigh = 0.031f;
				f.Knee = 0.033f;
				f.Calf = 0.029f;
				f.Shank = 0.026f;
				f.Muscle = 0.0f;
				f.Loose = 1.25f;
				break;
			case 4: // Coalies.
				b.Eye = { 0.056f, 0.12f, -0.128f };
				b.ShoulderWide = 0.15f;
				f.ChestW = 0.14f;
				f.WaistW = 0.135f;
				f.Arm = 0.044f;
				f.Fore = 0.047f;
				f.Hand = 0.047f;
				break;
			case 5: // Frogs.
				b.Eye = { 0.082f, 0.19f, -0.045f };
				b.Thigh = 0.25f;
				b.Shin = 0.25f;
				b.Stoop = 12.0f;
				f.Belly = 0.035f;
				f.WaistW = 0.125f;
				f.Fingers = 3;
				break;
			case 6: // Snowcaps.
				b.Eye = { 0.048f, 0.105f, -0.125f };
				b.ShoulderWide = 0.15f;
				f.ChestW = 0.14f;
				f.WaistW = 0.14f;
				f.Belly = 0.03f;
				f.Arm = 0.046f;
				f.Fore = 0.048f;
				f.Wrist = 0.038f;
				f.Hand = 0.044f;
				kind.Chains.push_back({ .Root = Head, .Points = { { 0.0f, 0.245f, 0.02f }, { 0.035f, 0.32f, 0.05f }, { 0.1f, 0.345f, 0.1f } }, .Stiff = 45.0f, .Damp = 4.0f, .Weight = 0.4f, .Most = 1.0f });
				break;
			case 7: // Battery imps.
				b.Eye = { 0.05f, 0.125f, -0.1f };
				kind.Chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.0f, 0.08f }, { 0, -0.06f, 0.17f }, { 0, -0.02f, 0.28f }, { 0, 0.09f, 0.33f } }, .Stiff = 60.0f, .Damp = 4.0f, .Weight = 0.1f, .Most = 0.8f, .Alive = Chain::Life::Wave });
				f.ChestW = 0.105f;
				f.WaistW = 0.092f;
				f.HipW = 0.1f;
				break;
			case 8: // Scarabs.
				b.Eye = { 0.078f, 0.12f, -0.085f };
				pair(Head, { 0.045f, 0.2f, -0.06f }, { 0.035f, 0.065f, -0.045f }, { 0.5f, 0, 0.2f }, 2, 110.0f, Chain::Life::Ear);
				f.Arm = 0.032f;
				f.Fore = 0.034f;
				f.Fingers = 3;
				break;
			case 9: // Pigeon pawns.
				b.Eye = { 0.074f, 0.125f, -0.066f };
				b.Neck = 0.055f;
				kind.Chains.push_back({ .Root = Pelvis, .Points = { { 0, 0.03f, 0.09f }, { 0, 0.0f, 0.19f }, { 0, -0.02f, 0.3f } }, .Stiff = 130.0f, .Damp = 7.0f, .Weight = 0.1f, .Most = 0.5f, .Alive = Chain::Life::Ear });
				f.Belly = 0.045f;
				f.ChestW = 0.128f;
				f.WaistW = 0.125f;
				f.Neck = 0.056f;
				f.Fingers = 3;
				break;
			case 10: // Peatlings.
				b.Eye = { 0.055f, 0.12f, -0.12f };
				b.ShoulderWide = 0.155f;
				kind.Chains.push_back({ .Root = Head, .Points = { { 0.0f, 0.24f, 0.0f }, { 0.01f, 0.32f, 0.01f }, { 0.02f, 0.4f, 0.03f } }, .Stiff = 70.0f, .Damp = 3.0f, .Weight = 0.1f, .Most = 0.9f });
				f.ChestW = 0.145f;
				f.WaistW = 0.145f;
				f.WaistD = 0.115f;
				f.HipW = 0.13f;
				f.Arm = 0.045f;
				f.Fore = 0.05f;
				f.Hand = 0.05f;
				f.Fingers = 3;
				break;
			default: // Blips.
				b.Eye = { 0.0f, 0.15f, -0.105f };
				b.Thigh = 0.25f;
				b.Shin = 0.25f;
				kind.Chains.push_back({ .Root = Head, .Points = { { 0.0f, 0.275f, 0.0f }, { 0.0f, 0.345f, 0.015f }, { 0.0f, 0.4f, 0.06f } }, .Stiff = 90.0f, .Damp = 3.5f, .Weight = 0.1f, .Most = 0.8f, .Alive = Chain::Life::Wave });
				f.ChestW = 0.1f;
				f.WaistW = 0.09f;
				f.HipW = 0.098f;
				f.Fingers = 3;
				break;
			}

			return kind;
		}

		// --- Heads and whatever else they have --------------------------------------------------------

		void Boltling(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Eyes = { .Iris = Hex(0xFFF0B0), .White = Hex(0xFFB21E), .IrisSize = 0.5f, .PupilSize = 0.0f, .Shape = 0, .Glow = 1.0f };
			s.Matters[MGlow].Color = Hex(0xFF5A1E);
			// A bucket of a head with a pressed brow, a grille and bolts for ears.
			s.Begin(0.0135f, 1.5f, 0.006f);
			s.Hull({ .On = Head, .Of = MSkin, .Soft = 0.01f }, { { { 0, 0.035f, 0 }, 0.115f, 0.108f }, { { 0, 0.05f, 0 }, 0.128f, 0.12f }, { { 0, 0.175f, 0 }, 0.135f, 0.126f }, { { 0, 0.235f, 0.004f }, 0.105f, 0.1f }, { { 0, 0.258f, 0.006f }, 0.05f, 0.05f } }, 2.7f);
			s.Slab({ .On = Head, .Of = MDark, .Soft = 0.006f }, { 0, 0.115f, -0.135f }, { 0.108f, 0.046f, 0.03f }, 0.03f);
			s.Cut();
			s.Ring({ .On = Head, .Of = MMetal, .Soft = 0.004f }, { 0, 0.187f, 0 }, 0.1265f, 0.0135f, glm::mat3(1.0f), 1.2f);
			s.Disc({ .On = Head, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0.142f, 0.115f, 0.0f }, 0.042f, 0.019f, 0.008f, Tilt(0, 0, 90));
			s.Disc({ .On = Head, .Of = MSkin2, .Soft = 0.003f, .Both = true }, { 0.163f, 0.115f, 0.0f }, 0.022f, 0.016f, 0.005f, Tilt(0, 0, 90));
			s.Slab({ .On = Head, .Of = MMetal, .Soft = 0.008f, .Extra = Jaw }, { 0, 0.028f, -0.062f }, { 0.092f, 0.032f, 0.076f }, 0.02f);

			for (int i = 0; i < 5; ++i)
			{
				s.Slab({ .On = Head, .Of = MDark, .Extra = Jaw }, { -0.056f + 0.028f * static_cast<float>(i), 0.03f, -0.138f }, { 0.0075f, 0.018f, 0.014f }, 0.004f);
				s.Cut();
			}

			Rivets(c, { .On = Head, .Of = MMetal, .Soft = 0.002f, .Both = true }, { { 0.045f, 0.21f, -0.108f }, { 0.098f, 0.208f, -0.066f } }, 0.0105f);
			const Chain& aerial = s.Bones.Chains[0];
			s.Tube({ .On = Head, .Of = MMetal, .Soft = 0.004f }, { { aerial.Points[0] / b.HeadSize, 0.0115f, -1.0f, aerial.First }, { aerial.Points[1] / b.HeadSize, 0.0095f, -1.0f, aerial.First }, { aerial.Points[2] / b.HeadSize, 0.0095f, -1.0f, aerial.First + 1 } });
			s.Ball({ .On = Head, .Of = MGlow, .Soft = 0.003f, .Extra = aerial.First + 1 }, aerial.Points[2] / b.HeadSize, glm::vec3(0.0235f));
			Eyes(c, { .Radius = 0.031f, .Turn = 5.0f, .Lid = MSkin, .Brow = MMetal, .BrowThick = 0.009f, .BrowLong = 1.2f, .BrowUp = 1.35f, .Slant = 10.0f });
			// Rings at the elbows and knees, a winding key behind.
			s.Begin(0.0135f, 0.9f, 0.006f);
			s.Ball({ .On = ForearmR, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0, 0, 0 }, glm::vec3(0.044f * by));
			s.Ball({ .On = ShinR, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0, 0, -0.012f * by }, glm::vec3(0.044f * by));
			const float back = b.BodyRadius * 0.9f + 0.03f * by;
			s.Rod({ .On = Chest, .Of = MMetal, .Soft = 0.003f }, { 0, 0.04f * by, b.BodyRadius * 0.5f }, { 0, 0.04f * by, back + 0.02f }, 0.0135f * by, 0.0135f * by);
			s.Ring({ .On = Chest, .Of = MMetal, .Soft = 0.004f, .Both = true }, { 0.034f * by, 0.04f * by, back + 0.03f }, 0.028f * by, 0.0105f * by, Tilt(90));
			(void)k;
		}

		void Barnacle(Character& c, float by)
		{
			Sculpture& s = c.Body;
			s.Eyes = { .Iris = Hex(0x2D2418), .White = Hex(0xFBF4DC), .IrisSize = 0.6f, .PupilSize = 0.42f };
			const Build& b = s.Bones.Body;
			// A flat, wide crab's face, its eyes on stalks, feelers at the mouth.
			s.Begin(0.0135f, 1.5f, 0.01f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.085f, -0.01f }, { 0.158f, 0.09f, 0.125f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.02f, .Extra = Jaw }, { 0, 0.028f, -0.05f }, { 0.112f, 0.04f, 0.085f });
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true }, { { { 0.05f, 0.13f, -0.06f }, 0.026f }, { { 0.062f, 0.2f, -0.058f }, 0.021f }, { b.Eye / b.HeadSize + glm::vec3(0, -0.004f, 0.012f), 0.036f } });
			CutMouth(c, { 0, 0.055f, -0.13f }, 0.07f, 0.0095f, 0.012f, 0.045f);

			for (const float x : { 0.085f, 0.115f, 0.138f })
			{
				s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.01f, .Both = true }, { { { x, 0.13f - x * 0.25f, 0.0f }, 0.02f }, { { x * 1.18f, 0.182f - x * 0.45f, 0.012f }, 0.004f } }); // Spines of the shell.
			}

			s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.008f, .Both = true, .Extra = Jaw }, { { { 0.044f, 0.02f, -0.122f }, 0.0155f }, { { 0.062f, -0.015f, -0.145f }, 0.0135f }, { { 0.034f, -0.032f, -0.158f }, 0.005f } });
			Eyes(c, { .Radius = 0.034f, .Turn = 6.0f, .Lid = MSkin, .BrowThick = 0.0f });
			// The shell on the back, with barnacles on it.
			s.Begin(0.0185f, 1.0f, 0.02f);
			s.Matters[MExtra] = Make(Hex(0xC9A877), Hex(0x8A6440), Grain::Bone, 0.55f, 0.0f, 1.4f, 1.3f);
			s.Matters[MExtra2] = Make(Hex(0xE7E1D0), Hex(0xA9A592), Grain::Rock, 0.8f);
			const glm::vec3 shell(0.0f, 0.03f * by, 0.115f * by);
			s.Ball({ .On = Chest, .Of = MExtra, .Soft = 0.01f }, shell, glm::vec3(0.15f, 0.165f, 0.105f) * by, Tilt(-10.0f));

			for (int i = 0; i < 3; ++i)
			{
				const float n = static_cast<float>(i);
				s.Ring({ .On = Chest, .Of = MExtra, .Soft = 0.018f }, shell + glm::vec3(0.0f, 0.012f * n, 0.03f + 0.026f * n) * by, (0.128f - 0.036f * n) * by, 0.0165f * by, Tilt(80.0f));
			}

			for (const glm::vec3& at : { glm::vec3(0.07f, 0.07f, 0.075f), glm::vec3(0.1f, 0.02f, 0.05f), glm::vec3(-0.085f, -0.035f, 0.065f), glm::vec3(-0.05f, 0.1f, 0.06f), glm::vec3(0.035f, -0.08f, 0.078f) })
			{
				const glm::vec3 way = glm::normalize(at * glm::vec3(1.0f, 1.0f, 1.8f));
				const glm::vec3 root = shell + at * by;
				s.Rod({ .On = Chest, .Of = MExtra2, .Soft = 0.006f }, root - way * 0.012f * by, root + way * 0.026f * by, 0.03f * by, 0.0175f * by);
				s.Ball({ .On = Chest, .Of = MMouth, .Soft = 0.003f }, root + way * 0.042f * by, glm::vec3(0.0155f * by));
				s.Cut();
			}
		}

		void FoxKit(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Eyes = { .Iris = Hex(0x35D3DF), .White = Hex(0xFAF6EC), .IrisSize = 0.8f, .PupilSize = 0.42f };
			s.Matters[MGlow].Color = k.Accent;
			s.Begin(0.0135f, 1.5f, 0.012f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.12f, 0.0f }, { 0.142f, 0.12f, 0.126f });
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.04f }, { { { 0, 0.09f, -0.07f }, 0.06f }, { { 0, 0.072f, -0.15f }, 0.032f }, { { 0, 0.07f, -0.175f }, 0.022f } });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.022f, .Extra = Jaw }, { 0, 0.042f, -0.1f }, { 0.042f, 0.022f, 0.062f });
			s.Ball({ .On = Head, .Of = MDark, .Soft = 0.005f }, { 0, 0.086f, -0.196f }, { 0.018f, 0.0135f, 0.0135f });
			s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.028f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.006f, .Often = 2.4f }, { { { 0.09f, 0.085f, -0.035f }, 0.05f }, { { 0.142f, 0.06f, -0.015f }, 0.032f }, { { 0.188f, 0.05f, 0.012f }, 0.006f } });
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.01f), { 0.036f, 0.036f, 0.034f });
			s.Cut();
			CutMouth(c, { 0, 0.052f, -0.16f }, 0.034f, 0.0065f, 0.014f, 0.055f);
			const int ear = s.Bones.Chains[1].First;
			s.Hull({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Both = true, .Extra = ear }, { { { 0.076f, 0.17f, 0.01f }, 0.055f, 0.036f }, { { 0.092f, 0.24f, 0.012f }, 0.056f, 0.032f }, { { 0.128f, 0.32f, 0.02f }, 0.03f, 0.02f }, { { 0.15f, 0.37f, 0.026f }, 0.006f, 0.006f } }, 2.0f);
			s.Ball({ .On = Head, .Of = MDark, .Both = true, .Extra = ear }, { 0.148f, 0.355f, 0.02f }, { 0.07f, 0.065f, 0.07f });
			s.Tint(0.01f);
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.01f, .Both = true, .Extra = ear }, { 0.098f, 0.25f, -0.024f }, { 0.034f, 0.066f, 0.032f }, Tilt(0, 0, -20));
			s.Cut();
			Eyes(c, { .Radius = 0.036f, .Turn = 14.0f, .Lid = MSkin, .Brow = MDark, .BrowThick = 0.0075f, .BrowLong = 0.8f, .BrowUp = 1.5f, .Slant = 12.0f });
			// Lit headphones pushed over the ears, the tail.
			s.Begin(0.0145f, 1.0f, 0.02f);
			s.Matters[MCloth] = Make(Hex(0x1C1A2C), Hex(0x2E2B45), Grain::Smooth, 0.4f);
			s.Tube({ .On = Head, .Of = MCloth, .Soft = 0.004f, .Both = true }, { { { 0.0f, 0.242f, 0.035f }, 0.0155f }, { { 0.075f, 0.226f, 0.045f }, 0.0155f }, { { 0.13f, 0.17f, 0.04f }, 0.0145f }, { { 0.147f, 0.12f, 0.03f }, 0.0145f } });
			s.Disc({ .On = Head, .Of = MCloth, .Soft = 0.004f, .Both = true }, { 0.146f, 0.105f, 0.025f }, 0.042f, 0.02f, 0.012f, Tilt(0, 0, 90));
			s.Ring({ .On = Head, .Of = MGlow, .Soft = 0.002f, .Both = true }, { 0.166f, 0.105f, 0.025f }, 0.026f, 0.0075f, Tilt(0, 0, 90));
			const Chain& tail = s.Bones.Chains[0];
			s.Tube({ .On = Pelvis, .Of = MSkin, .Soft = 0.02f, .Rough = Relief::Tufts, .Amount = 0.01f * by, .Often = 1.8f }, { { tail.Points[0] - glm::vec3(0, 0, 0.02f), 0.028f * by, -1.0f, Pelvis }, { tail.Points[1], 0.052f * by, -1.0f, tail.First }, { tail.Points[2], 0.07f * by, -1.0f, tail.First + 1 }, { tail.Points[3], 0.046f * by, -1.0f, tail.First + 2 }, { tail.Points[3] + glm::vec3(0, 0.075f, -0.01f) * by, 0.008f, -1.0f, tail.First + 2 } });
			s.Ball({ .On = Pelvis, .Of = MSkin2 }, tail.Points[3] + glm::vec3(0, 0.035f, 0) * by, glm::vec3(0.095f, 0.085f, 0.095f) * by);
			s.Tint(0.012f);
		}

		void Bonelet(Character& c, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Eyes = { .Iris = Hex(0x9BFF6E), .White = Hex(0x0C100A), .IrisSize = 0.62f, .PupilSize = 0.0f, .Glow = 1.0f };
			s.Begin(0.0125f, 1.6f, 0.008f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.155f, 0.01f }, { 0.135f, 0.122f, 0.135f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.03f }, { 0, 0.07f, -0.06f }, { 0.072f, 0.052f, 0.058f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.022f, .Both = true }, { 0.078f, 0.09f, -0.07f }, { 0.034f, 0.021f, 0.036f }, Tilt(0, -28, 0));
			s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.012f, .Extra = Jaw }, { 0, 0.008f, -0.055f }, { 0.064f, 0.022f, 0.05f }, 0.02f);
			s.Ball({ .On = Head, .Of = MDark, .Soft = 0.014f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0.003f, 0, -0.022f), { 0.044f, 0.041f, 0.044f });
			s.Cut();
			s.Ball({ .On = Head, .Of = MDark, .Soft = 0.004f, .Both = true }, { 0.0095f, 0.085f, -0.122f }, { 0.008f, 0.0155f, 0.02f }, Tilt(0, 0, 18));
			s.Cut();
			s.Slab({ .On = Head, .Of = MDark }, { 0, 0.033f, -0.12f }, { 0.058f, 0.0055f, 0.05f }, 0.003f);
			s.Cut();
			s.Begin(0.0075f, 0.8f, 0.002f);
			TeethRow(c, { 0, 0.042f, -0.109f }, 0.044f, 0.0145f, 0.0f, 0.03f, 6, false);
			TeethRow(c, { 0, 0.021f, -0.1f }, 0.04f, 0.0135f, 0.0f, 0.028f, 6, true);
			Eyes(c, { .Radius = 0.029f, .Turn = 5.0f, .Lid = MDark, .BrowThick = 0.0f });
			// Knobs at the joints, a battered little bowler, a scrap of scarf.
			s.Begin(0.0135f, 0.9f, 0.006f);
			s.Ball({ .On = ForearmR, .Of = MSkin, .Soft = 0.012f, .Both = true }, { 0.0f, 0.004f, 0 }, glm::vec3(0.034f, 0.031f, 0.031f) * by);
			s.Ball({ .On = ShinR, .Of = MSkin, .Soft = 0.012f, .Both = true }, { 0.0f, 0.002f, -0.01f * by }, glm::vec3(0.037f, 0.034f, 0.034f) * by);
			s.Matters[MCloth] = Make(Hex(0x2A2433), Hex(0x4A4256), Grain::Wool, 0.9f);
			const glm::mat3 cocked = Tilt(-6.0f, 0.0f, -13.0f);
			s.Ball({ .On = Head, .Of = MCloth, .Soft = 0.01f }, { 0.018f, 0.278f, 0.022f }, { 0.082f, 0.066f, 0.082f }, cocked);
			s.Disc({ .On = Head, .Of = MCloth, .Soft = 0.012f }, { 0.012f, 0.255f, 0.018f }, 0.118f, 0.0095f, 0.009f, cocked);
			s.Ring({ .On = Head, .Of = MAccent, .Soft = 0.003f }, { 0.014f, 0.268f, 0.019f }, 0.082f, 0.0105f, cocked, 1.6f);
		}

		void Coaly(Character& c, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Eyes = { .Iris = Hex(0xFFF3B8), .White = Hex(0xFF8E22), .IrisSize = 0.6f, .PupilSize = 0.2f, .Glow = 1.0f };
			s.Matters[MMouth] = Make(Hex(0xFF7414), Hex(0xFFC040), Grain::Smooth, 0.6f);
			s.Matters[MMouth].Glow = 0.9f;
			s.Matters[MGlow] = Make(Hex(0xFF8A1E), Hex(0xFFD060), Grain::Rock, 0.6f);
			s.Matters[MGlow].Glow = 1.0f;
			s.Begin(0.0145f, 1.5f, 0.01f);
			const Brush coal{ .On = Head, .Of = MSkin, .Soft = 0.012f, .Rough = Relief::Lumps, .Amount = 0.018f, .Often = 1.1f };
			s.Slab(coal, { 0, 0.125f, 0.0f }, { 0.13f, 0.112f, 0.118f }, 0.07f, Tilt(6, 14, -5));
			s.Ball(coal, { 0.06f, 0.2f, 0.035f }, { 0.085f, 0.07f, 0.08f }, Tilt(20, 0, 30));
			s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.014f, .Extra = Jaw, .Rough = Relief::Lumps, .Amount = 0.01f, .Often = 1.4f }, { 0, 0.028f, -0.045f }, { 0.098f, 0.034f, 0.082f }, 0.028f);
			s.Slab({ .On = Head, .Of = MSkin, .Soft = 0.014f }, { 0, 0.168f, -0.115f }, { 0.1f, 0.016f, 0.026f }, 0.012f, Tilt(10));
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.018f), { 0.037f, 0.031f, 0.034f });
			s.Cut();
			CutMouth(c, { 0, 0.06f, -0.135f }, 0.062f, 0.0105f, 0.016f, 0.03f);
			Eyes(c, { .Radius = 0.032f, .Turn = 6.0f, .Lid = MSkin, .BrowThick = 0.0f });
			s.Begin(0.0135f, 1.0f, 0.004f);

			for (const auto& [at, tip, r] : { std::tuple<glm::vec3, glm::vec3, float>{ { 0.0f, 0.23f, 0.0f }, { 0.01f, 0.37f, 0.035f }, 0.036f }, { { 0.042f, 0.235f, 0.02f }, { 0.085f, 0.33f, 0.06f }, 0.03f }, { { -0.04f, 0.215f, 0.015f }, { -0.07f, 0.315f, 0.055f }, 0.03f } })
			{
				s.Tube({ .On = Head, .Of = MGlow, .Soft = 0.012f }, { { at, r }, { glm::mix(at, tip, 0.5f), r * 0.65f }, { tip, r * 0.1f } });
			}

			s.Begin(0.0165f, 0.9f, 0.012f);
			const auto lump = [](Joint on) { return Brush{ .On = on, .Of = MSkin, .Soft = 0.01f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.012f, .Often = 1.4f }; };
			s.Ball(lump(ForearmR), glm::vec3(0.012f, -0.09f, 0.0f) * by, glm::vec3(0.056f, 0.07f, 0.058f) * by);
			s.Ball(lump(ShinR), glm::vec3(0.0f, 0.004f, -0.01f) * by, glm::vec3(0.052f, 0.046f, 0.05f) * by);
		}

		void Frog(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Eyes = { .Iris = Hex(0xF2B21C), .White = Hex(0xF5E9A8), .IrisSize = 0.9f, .PupilSize = 0.42f, .Shape = 2 };
			s.Begin(0.0135f, 1.5f, 0.012f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.105f, -0.015f }, { 0.165f, 0.088f, 0.135f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.025f, .Extra = Jaw }, { 0, 0.05f, -0.03f }, { 0.148f, 0.05f, 0.125f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.022f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, -0.008f, 0.014f), { 0.052f, 0.05f, 0.05f });
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.004f, .Both = true }, { 0.015f, 0.125f, -0.148f }, { 0.0055f, 0.0045f, 0.01f });
			s.Cut();
			s.Matters[MMouth].Color = Hex(0x9C3038);
			CutMouth(c, { 0, 0.072f, -0.15f }, 0.135f, 0.0085f, 0.02f, 0.1f);
			Eyes(c, { .Radius = 0.041f, .Turn = 24.0f, .Lid = MSkin, .BrowThick = 0.0f });
			// A sweatband in the club's colour, the throat sac, wristbands.
			s.Begin(0.0145f, 1.0f, 0.012f);
			s.Matters[MExtra] = Make(k.Accent, k.Accent * 0.7f, Grain::Rib, 0.9f);
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.02f, .Extra = Jaw }, { 0, 0.01f, -0.065f }, { 0.085f, 0.048f, 0.07f });
			s.Tube({ .On = Head, .Of = MExtra, .Soft = 0.004f }, { { { -0.158f, 0.128f, 0.03f }, 0.0175f }, { { -0.095f, 0.175f, 0.055f }, 0.0185f }, { { 0.0f, 0.19f, 0.045f }, 0.0195f }, { { 0.095f, 0.175f, 0.055f }, 0.0185f }, { { 0.158f, 0.128f, 0.03f }, 0.0175f } });

			if (by < 1.1f)
			{
				s.Hull({ .On = ForearmR, .Of = MExtra, .Soft = 0.004f, .Both = true }, { { { 0, -b.Forearm * 0.68f, 0 }, 0.041f }, { { 0, -b.Forearm * 0.96f, 0 }, 0.037f } }, 2.0f);
			}
		}

		void Snowcap(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Eyes = { .Iris = Hex(0x1C2A44), .White = Hex(0xF4FAFF), .IrisSize = 0.75f, .PupilSize = 0.5f };
			// A ball of snowy wool with a small blue face, a woolly hat with a bobble.
			s.Begin(0.0165f, 1.35f, 0.014f);
			s.Ball({ .On = Head, .Of = MSkin, .Rough = Relief::Tufts, .Amount = 0.016f, .Often = 1.6f }, { 0, 0.115f, 0.01f }, { 0.162f, 0.14f, 0.145f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.012f }, { 0, 0.095f, -0.095f }, { 0.104f, 0.078f, 0.054f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.012f, .Extra = Jaw }, { 0, 0.045f, -0.105f }, { 0.055f, 0.024f, 0.036f });
			s.Rod({ .On = Head, .Of = MHorn, .Soft = 0.008f }, { 0, 0.086f, -0.14f }, { 0.006f, 0.08f, -0.215f }, 0.0215f, 0.0065f);
			s.Matters[MHorn] = Make(Hex(0xF08428), Hex(0xB85A14), Grain::Smooth, 0.6f);
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.012f), { 0.03f, 0.031f, 0.03f });
			s.Cut();
			CutMouth(c, { 0, 0.051f, -0.14f }, 0.034f, 0.007f, 0.009f, 0.02f);
			Eyes(c, { .Radius = 0.029f, .Turn = 6.0f, .Lid = MSkin2, .Brow = MSkin, .BrowThick = 0.0125f, .BrowLong = 1.3f, .BrowUp = 1.5f, .Slant = 6.0f });
			s.Begin(0.0165f, 1.0f, 0.012f);
			s.Matters[MCloth] = Make(k.Shirt, k.Shirt * 0.7f, Grain::Wool, 0.94f);
			s.Matters[MExtra] = Make(k.Trim, k.Trim * 0.8f, Grain::Wool, 0.94f);
			const Chain& hat = s.Bones.Chains[0];
			const glm::vec3 top = hat.Points[2] / b.HeadSize;
			s.Tube({ .On = Head, .Of = MCloth, .Soft = 0.02f }, { { { 0, 0.19f, 0.015f }, 0.128f }, { hat.Points[0] / b.HeadSize, 0.092f, -1.0f, Head }, { hat.Points[1] / b.HeadSize, 0.055f, -1.0f, hat.First }, { top, 0.024f, -1.0f, hat.First + 1 } });
			s.Ring({ .On = Head, .Of = MExtra, .Soft = 0.006f, .Rough = Relief::Folds, .Amount = 0.004f, .Often = 2.5f }, { 0, 0.185f, 0.012f }, 0.128f, 0.0255f, Tilt(-6.0f), 1.2f);
			s.Ball({ .On = Head, .Of = MExtra, .Soft = 0.004f, .Extra = hat.First + 1, .Rough = Relief::Tufts, .Amount = 0.012f, .Often = 2.6f }, top + glm::vec3(0.02f, -0.008f, 0.016f), glm::vec3(0.042f));
			// Shaggy cuffs of its own on arms and shins.
			const auto shag = [by](Joint on) { return Brush{ .On = on, .Of = MSkin, .Soft = 0.015f, .Both = true, .Rough = Relief::Tufts, .Amount = 0.011f * by, .Often = 1.8f }; };
			s.Hull(shag(ForearmR), { { { 0, -b.Forearm * 0.25f, 0 }, 0.048f * by }, { { 0, -b.Forearm * 0.92f, 0 }, 0.058f * by } }, 2.0f);
			s.Hull(shag(ShinR), { { { 0, 0.03f * by, 0 }, 0.05f * by }, { { 0, -b.Shin * 0.26f, 0 }, 0.059f * by } }, 2.0f);
		}

		void Sparky(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Eyes = { .Iris = Hex(0xEFFFFF), .White = Hex(0x36C8FF), .IrisSize = 0.55f, .PupilSize = 0.0f, .Glow = 1.0f };
			s.Matters[MGlow].Color = Hex(0x8CF0FF);
			// A battery with a face: jacket below, copper cap above, the terminal on top.
			s.Begin(0.0125f, 1.5f, 0.008f);
			s.Hull({ .On = Head, .Of = MSkin, .Soft = 0.004f }, { { { 0, 0.02f, 0 }, 0.108f }, { { 0, 0.03f, 0 }, 0.118f }, { { 0, 0.225f, 0 }, 0.118f }, { { 0, 0.238f, 0 }, 0.106f } }, 2.0f);
			s.Hull({ .On = Head, .Of = MExtra, .Soft = 0.003f }, { { { 0, 0.2f, 0 }, 0.1215f }, { { 0, 0.246f, 0 }, 0.1215f }, { { 0, 0.262f, 0 }, 0.104f } }, 2.0f);
			s.Hull({ .On = Head, .Of = MMetal, .Soft = 0.004f }, { { { 0, 0.25f, 0 }, 0.05f }, { { 0, 0.295f, 0 }, 0.047f }, { { 0, 0.303f, 0 }, 0.036f } }, 2.0f);
			s.Matters[MExtra] = Make(Hex(0xC8743A), Hex(0x7A3E1C), Grain::Brushed, 0.28f, 1.0f);
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.015f }, { 0, 0.105f, -0.075f }, { 0.095f, 0.078f, 0.056f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.012f, .Extra = Jaw }, { 0, 0.045f, -0.085f }, { 0.06f, 0.028f, 0.042f });
			s.Rod({ .On = Head, .Of = MSkin2, .Soft = 0.01f }, { 0, 0.1f, -0.12f }, { 0, 0.092f, -0.168f }, 0.018f, 0.009f);
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.014f), { 0.037f, 0.035f, 0.032f });
			s.Cut();
			CutMouth(c, { 0, 0.06f, -0.127f }, 0.054f, 0.0115f, 0.024f, 0.028f);
			// Zigzag horns.
			s.Tube({ .On = Head, .Of = MGlow, .Soft = 0.004f, .Both = true }, { { { 0.105f, 0.2f, 0.0f }, 0.0205f }, { { 0.162f, 0.236f, 0.0f }, 0.0175f }, { { 0.142f, 0.272f, 0.0f }, 0.0155f }, { { 0.198f, 0.345f, 0.0f }, 0.004f } });
			// Pointed ears.
			s.Tube({ .On = Head, .Of = MSkin2, .Soft = 0.012f, .Both = true }, { { { 0.108f, 0.125f, 0.0f }, 0.026f }, { { 0.155f, 0.135f, 0.015f }, 0.0185f }, { { 0.205f, 0.165f, 0.03f }, 0.004f } });
			s.Begin(0.0075f, 0.8f, 0.002f);
			TeethRow(c, { 0, 0.066f, -0.121f }, 0.044f, 0.013f, 0.024f, 0.024f, 6, false, 0.7f);
			Eyes(c, { .Radius = 0.032f, .Turn = 6.0f, .Lid = MSkin2, .Brow = MDark, .BrowThick = 0.009f, .BrowLong = 1.2f, .BrowUp = 1.4f, .Slant = 20.0f });
			// A lead for a tail, with a plug on the end.
			s.Begin(0.0125f, 0.9f, 0.012f);
			const Chain& lead = s.Bones.Chains[0];
			std::vector<Stop> stops;

			for (std::size_t j = 0; j < lead.Points.size(); ++j)
			{
				stops.push_back({ lead.Points[j], 0.0135f * by, -1.0f, lead.First + static_cast<int>(std::min<std::size_t>(j, 2)) });
			}

			s.Tube({ .On = Pelvis, .Of = MDark, .Soft = 0.004f }, stops);
			const glm::vec3 end = lead.Points.back();
			const glm::vec3 way = glm::normalize(end - lead.Points[2]);
			s.Rod({ .On = Pelvis, .Of = MAccent, .Soft = 0.004f, .Extra = lead.First + 2 }, end, end + way * 0.045f * by, 0.024f * by, 0.0285f * by);

			for (const float x : { 0.0125f, -0.0125f })
			{
				s.Rod({ .On = Pelvis, .Of = MMetal, .Soft = 0.002f, .Extra = lead.First + 2 }, end + way * 0.06f * by + glm::vec3(x * by, 0, 0), end + way * 0.105f * by + glm::vec3(x * by, 0, 0), 0.0068f * by, 0.0068f * by);
			}

			(void)k;
		}

		void Scarab(Character& c, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Eyes = { .Iris = Hex(0x14100C), .White = Hex(0xE8B23A), .IrisSize = 0.75f, .PupilSize = 0.5f };
			s.Begin(0.0135f, 1.4f, 0.01f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.115f, 0.0f }, { 0.13f, 0.1f, 0.12f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.015f }, { 0, 0.155f, 0.02f }, { 0.142f, 0.085f, 0.118f }); // The helmet of the shell.
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.014f }, { 0, 0.075f, -0.085f }, { 0.075f, 0.05f, 0.055f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.012f, .Extra = Jaw }, { 0, 0.036f, -0.085f }, { 0.05f, 0.025f, 0.042f });
			// The horn, and a pair of jaws.
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.014f }, { { { 0, 0.17f, -0.095f }, 0.036f }, { { 0, 0.2f, -0.16f }, 0.0255f }, { { 0, 0.265f, -0.2f }, 0.0175f }, { { 0, 0.325f, -0.195f }, 0.006f } });
			s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.008f, .Both = true, .Extra = Jaw }, { { { 0.054f, 0.045f, -0.1f }, 0.0185f }, { { 0.074f, 0.03f, -0.155f }, 0.0155f }, { { 0.036f, 0.022f, -0.192f }, 0.004f } });
			CutMouth(c, { 0, 0.053f, -0.135f }, 0.036f, 0.007f, 0.01f, 0.02f);
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.008f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.01f), { 0.038f, 0.037f, 0.034f });
			s.Cut();
			Eyes(c, { .Radius = 0.036f, .Turn = 30.0f, .Lid = MSkin, .BrowThick = 0.0f });
			// Feelers, and the wing cases on the back.
			s.Begin(0.0165f, 1.0f, 0.014f);
			const Chain& feeler = s.Bones.Chains[0];
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.006f, .Both = true }, { { feeler.Points[0] / b.HeadSize, 0.0125f, -1.0f, feeler.First }, { feeler.Points[1] / b.HeadSize, 0.0115f, -1.0f, feeler.First }, { feeler.Points[2] / b.HeadSize, 0.0205f, -1.0f, feeler.First + 1 } });
			s.Ball({ .On = Chest, .Of = MSkin, .Soft = 0.004f, .Both = true }, glm::vec3(0.066f, -0.015f, 0.085f) * by, glm::vec3(0.078f, 0.165f, 0.07f) * by, Tilt(-6, 0, 7));
			s.Ball({ .On = Chest, .Of = MSkin, .Soft = 0.006f }, glm::vec3(0.0f, 0.115f, 0.06f) * by, glm::vec3(0.12f, 0.06f, 0.07f) * by);
		}

		void Pawn(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Eyes = { .Iris = Hex(0xFF8A24), .White = Hex(0xFBF1DC), .IrisSize = 0.85f, .PupilSize = 0.45f };
			s.Begin(0.0135f, 1.5f, 0.012f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.125f, 0.0f }, { 0.112f, 0.108f, 0.114f });
			s.Hull({ .On = Head, .Of = MSkin2, .Soft = 0.03f }, { { { 0, -0.05f, 0.0f }, 0.088f, 0.086f, Neck }, { { 0, 0.02f, 0.0f }, 0.08f, 0.082f }, { { 0, 0.09f, 0.0f }, 0.085f, 0.09f } }, 2.0f);
			s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.01f }, { { { 0, 0.108f, -0.09f }, 0.034f }, { { 0, 0.106f, -0.14f }, 0.0225f }, { { 0, 0.088f, -0.18f }, 0.006f } });
			s.Tube({ .On = Head, .Of = MHorn, .Soft = 0.006f, .Extra = Jaw }, { { { 0, 0.078f, -0.085f }, 0.023f }, { { 0, 0.074f, -0.13f }, 0.0145f }, { { 0, 0.07f, -0.155f }, 0.005f } });
			s.Ball({ .On = Head, .Of = MHair, .Soft = 0.005f, .Both = true }, { 0.014f, 0.137f, -0.108f }, { 0.016f, 0.0135f, 0.02f });
			s.Matters[MHair] = Make(Hex(0xEFE9DD), Hex(0xFFFFFF), Grain::Smooth, 0.7f);
			s.Matters[MHorn] = Make(Hex(0xE79A3C), Hex(0xB46A24), Grain::Smooth, 0.4f);
			s.Matters[MMouth].Color = Hex(0xB5563C);
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.006f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0.003f, 0, -0.008f), { 0.037f, 0.037f, 0.035f });
			s.Cut();
			Eyes(c, { .Radius = 0.034f, .Turn = 34.0f, .Lid = MSkin, .BrowThick = 0.0f });
			// A pawn's knob and collar, in tin, and a fan of a tail.
			s.Begin(0.0145f, 1.0f, 0.01f);
			s.Matters[MCloth] = Make(k.Trim * 0.95f, k.Trim * 0.7f, Grain::Brushed, 0.32f, 0.7f);
			s.Matters[MCloth].Wear = 1.0f;
			s.Hull({ .On = Head, .Of = MCloth, .Soft = 0.006f }, { { { 0, 0.165f, 0.008f }, 0.119f }, { { 0, 0.21f, 0.01f }, 0.104f }, { { 0, 0.25f, 0.01f }, 0.05f }, { { 0, 0.272f, 0.01f }, 0.034f } }, 2.0f);
			s.Ring({ .On = Head, .Of = MCloth, .Soft = 0.005f }, { 0, 0.168f, 0.008f }, 0.119f, 0.0145f, Tilt(-4.0f));
			s.Ball({ .On = Head, .Of = MCloth, .Soft = 0.005f }, { 0, 0.305f, 0.01f }, glm::vec3(0.043f));
			s.Ring({ .On = Neck, .Of = MCloth, .Soft = 0.005f, .Hug = 0.3f }, { 0, -0.012f * by, 0 }, 0.092f * by, 0.0175f * by, glm::mat3(1.0f), 1.3f);
			const Chain& fan = s.Bones.Chains[0];

			for (int i = 0; i < 5; ++i)
			{
				const float a = glm::radians(-34.0f + 17.0f * static_cast<float>(i));
				const glm::vec3 way(std::sin(a), -0.24f, std::cos(a));
				s.Tube({ .On = Pelvis, .Of = MSkin, .Soft = 0.006f }, { { fan.Points[0], 0.024f * by, -1.0f, fan.First }, { fan.Points[0] + way * 0.12f * by, 0.027f * by, -1.0f, fan.First }, { fan.Points[0] + way * 0.21f * by, 0.024f * by, -1.0f, fan.First + 1 }, { fan.Points[0] + way * 0.25f * by, 0.009f * by, -1.0f, fan.First + 1 } });
			}
		}

		void Peatling(Character& c, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Eyes = { .Iris = Hex(0xFFE27A), .White = Hex(0xE09A20), .IrisSize = 0.7f, .PupilSize = 0.3f, .Glow = 0.8f };
			s.Matters[MHair] = Make(Hex(0x6E9A2E), Hex(0x3F6B22), Grain::Moss, 0.95f, 0.0f, 1.0f, 1.6f);
			s.Matters[MHair2] = Make(Hex(0x9ACB3C), Hex(0x5C8F2A), Grain::Skin, 0.5f);
			s.Begin(0.0145f, 1.45f, 0.012f);
			s.Ball({ .On = Head, .Of = MSkin, .Rough = Relief::Lumps, .Amount = 0.014f, .Often = 1.2f }, { 0, 0.11f, 0.0f }, { 0.155f, 0.125f, 0.14f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.02f, .Extra = Jaw, .Rough = Relief::Lumps, .Amount = 0.009f, .Often = 1.4f }, { 0, 0.025f, -0.04f }, { 0.12f, 0.045f, 0.095f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.016f }, { 0.004f, 0.095f, -0.14f }, { 0.032f, 0.03f, 0.032f });
			s.Ball({ .On = Head, .Of = MMouth, .Soft = 0.01f, .Both = true }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.016f), { 0.037f, 0.034f, 0.032f });
			s.Cut();
			s.Matters[MMouth] = Make(Hex(0x1C150C), Hex(0x0A0805), Grain::Smooth, 0.6f);
			CutMouth(c, { 0, 0.052f, -0.14f }, 0.07f, 0.0105f, 0.02f, 0.045f);
			s.Ball({ .On = Head, .Of = MHair, .Soft = 0.012f, .Rough = Relief::Lumps, .Amount = 0.014f, .Often = 2.2f }, { 0, 0.19f, 0.02f }, { 0.138f, 0.072f, 0.128f });
			Eyes(c, { .Radius = 0.032f, .Turn = 8.0f, .Lid = MSkin, .Brow = MHair, .BrowThick = 0.0115f, .BrowLong = 1.3f, .BrowUp = 1.35f, .Slant = 4.0f });
			// A sprout with two leaves.
			s.Begin(0.0135f, 1.0f, 0.008f);
			const Chain& sprout = s.Bones.Chains[0];
			const glm::vec3 top = sprout.Points[2] / b.HeadSize;
			s.Tube({ .On = Head, .Of = MHair2, .Soft = 0.006f }, { { sprout.Points[0] / b.HeadSize - glm::vec3(0, 0.02f, 0), 0.0145f, -1.0f, Head }, { sprout.Points[1] / b.HeadSize, 0.0125f, -1.0f, sprout.First }, { top, 0.0115f, -1.0f, sprout.First + 1 } });

			for (const float x : { 1.0f, -1.0f })
			{
				s.Hull({ .On = Head, .Of = MHair2, .Soft = 0.004f, .Extra = sprout.First + 1 }, { { top + glm::vec3(0, -0.006f, 0), 0.012f, 0.0115f }, { top + glm::vec3(x * 0.042f, 0.03f, 0), 0.04f, 0.0125f }, { top + glm::vec3(x * 0.088f, 0.062f, 0.004f), 0.028f, 0.0115f }, { top + glm::vec3(x * 0.125f, 0.082f, 0.006f), 0.005f, 0.006f } }, 2.0f);
			}

			s.Begin(0.0175f, 0.9f, 0.012f);
			s.Ball({ .On = ArmR, .Of = MHair, .Soft = 0.012f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.013f, .Often = 2.0f }, glm::vec3(0.008f, 0.03f, 0.0f) * by, glm::vec3(0.068f, 0.045f, 0.068f) * by);
			s.Ball({ .On = ForearmR, .Of = MSkin, .Soft = 0.012f, .Both = true, .Rough = Relief::Lumps, .Amount = 0.012f, .Often = 1.5f }, glm::vec3(0.004f, -0.1f, 0.0f) * by, glm::vec3(0.06f, 0.072f, 0.06f) * by);
		}

		void Blip(Character& c, const KitColors& k, float by)
		{
			Sculpture& s = c.Body;
			const Build& b = s.Bones.Body;
			s.Glows = true;
			s.Matters[MGlow].Color = k.Accent;
			s.Eyes = { .Iris = Hex(0xFF5FA8), .White = Hex(0xF8F4FF), .IrisSize = 0.62f, .PupilSize = 0.3f };
			s.Begin(0.0135f, 1.5f, 0.012f);
			s.Ball({ .On = Head, .Of = MSkin }, { 0, 0.15f, 0.0f }, { 0.128f, 0.138f, 0.122f });
			s.Ball({ .On = Head, .Of = MSkin, .Soft = 0.04f, .Extra = Jaw }, { 0, 0.04f, -0.03f }, { 0.085f, 0.046f, 0.075f });
			s.Ball({ .On = Head, .Of = MSkin2, .Soft = 0.012f }, b.Eye / b.HeadSize + glm::vec3(0, 0, -0.03f), { 0.078f, 0.074f, 0.052f });
			s.Cut();
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.014f, .Both = true }, { { { 0.115f, 0.14f, 0.0f }, 0.025f }, { { 0.165f, 0.155f, 0.01f }, 0.0175f }, { { 0.19f, 0.175f, 0.012f }, 0.027f } });
			CutMouth(c, { 0, 0.05f, -0.105f }, 0.05f, 0.0095f, 0.014f, 0.03f);
			s.Begin(0.0075f, 0.7f, 0.002f);
			s.Ball({ .On = Head, .Of = MTeeth, .Soft = 0.003f, .Both = true }, { 0.013f, 0.056f, -0.1f }, { 0.0105f, 0.0125f, 0.0075f });
			Eyes(c, { .Radius = 0.069f, .Lid = MSkin, .BrowThick = 0.0f, .Cell = 0.013f });
			s.Begin(0.0125f, 1.0f, 0.01f);
			const Chain& feeler = s.Bones.Chains[0];
			s.Tube({ .On = Head, .Of = MSkin, .Soft = 0.008f }, { { feeler.Points[0] / b.HeadSize - glm::vec3(0, 0.015f, 0), 0.0175f, -1.0f, Head }, { feeler.Points[1] / b.HeadSize, 0.0125f, -1.0f, feeler.First }, { feeler.Points[2] / b.HeadSize, 0.0115f, -1.0f, feeler.First + 1 } });
			s.Ball({ .On = Head, .Of = MGlow, .Soft = 0.003f, .Extra = feeler.First + 1 }, feeler.Points[2] / b.HeadSize, glm::vec3(0.0285f));
			// The neck of a space suit, an air tank.
			s.Matters[MCloth] = Make(Hex(0xE6E8EE), Hex(0xB4B9C4), Grain::Smooth, 0.36f);
			s.Matters[MCloth].Wear = 0.5f;
			s.Ring({ .On = Neck, .Of = MCloth, .Soft = 0.005f, .Hug = 0.3f }, { 0, -0.008f * by, 0.0f }, 0.07f * by, 0.0195f * by, Tilt(-6.0f), 1.2f);
			const float back = b.BodyRadius * 0.8f + 0.028f * by;
			s.Rod({ .On = Chest, .Of = MCloth, .Soft = 0.004f }, glm::vec3(0.0f, 0.075f * by, back), glm::vec3(0.0f, -0.055f * by, back), 0.052f * by, 0.052f * by);
			s.Ring({ .On = Chest, .Of = MGlow, .Soft = 0.002f }, { 0, 0.01f * by, back }, 0.0525f * by, 0.0085f * by);
			s.Rod({ .On = Chest, .Of = MMetal, .Soft = 0.003f }, glm::vec3(0.0f, 0.12f * by, back), glm::vec3(0.0f, 0.145f * by, back), 0.0155f * by, 0.0155f * by);
		}

	} // namespace

	Character MakeCrew(int team, bool keeper, bool away)
	{
		const int club = ClubOf(team);
		const Part part = keeper ? Part::Keeper : Part::Minion;
		// Keepers: 1.75 to 1.9 m, but for the coals, crabs and peat, who grow sideways.
		const float by = keeper ? (club == 1 || club == 4 || club == 10 ? 1.42f : 1.38f) : 1.0f;
		Kind kind = KindOf(club);
		Flesh& f = kind.Body;

		if (keeper)
		{
			Grow(kind, by);
		}

		Character c = Begin(team, part, away, kind.Shape, std::move(kind.Chains));
		c.Triangles = keeper ? 7200 : 5600;
		c.Texels = 1024;
		c.Style = { .Bounce = 1.2f, .ArmSwing = 1.1f, .Stride = 1.0f, .Lean = 1.0f, .Sway = 1.15f, .Knees = 1.15f, .Wide = 1.0f, .Idle = team, .Party = 0 };
		Sculpture& s = c.Body;
		const KitColors k = ColorsOf(team, part, away);

		// Skins.
		switch (club)
		{
		case 0:
			s.Matters[MSkin] = Make(Hex(0xC9CDD0), Hex(0x6F5A48), Grain::Brushed, 0.42f, 0.85f, 1.0f, 1.2f);
			s.Matters[MSkin].Wear = 1.0f;
			s.Matters[MSkin2] = Make(Hex(0xE8641E), Hex(0x7A3110), Grain::Brushed, 0.45f, 0.4f);
			s.Matters[MSkin2].Wear = 1.0f;
			f.Hands = MMetal;
			break;
		case 1:
			s.Matters[MSkin] = Make(Hex(0xD8553A), Hex(0xA03222), Grain::Bone, 0.4f, 0.0f, 1.2f, 0.8f);
			s.Matters[MSkin2] = Make(Hex(0xF2C79A), Hex(0xD89A6A), Grain::Skin, 0.5f);
			break;
		case 2:
			s.Matters[MSkin] = Make(Hex(0xE8742A), Hex(0xFFB060), Grain::Fur, 0.74f, 0.0f, 0.7f, 0.5f);
			s.Matters[MSkin2] = Make(Hex(0xF5EBDD), Hex(0xFFFFFF), Grain::Fur, 0.76f, 0.0f, 0.7f, 0.5f);
			s.Matters[MDark] = Make(Hex(0x2A1A20), Hex(0x4A3038), Grain::Fur, 0.7f, 0.0f, 0.7f, 0.5f);
			f.Hands = MDark;
			break;
		case 3:
			s.Matters[MSkin] = Make(Hex(0xE9E0C6), Hex(0xB6A279), Grain::Bone, 0.55f, 0.0f, 1.0f, 1.2f);
			s.Matters[MSkin].Grime = 1.0f;
			break;
		case 4:
			s.Matters[MSkin] = Make(Hex(0x2C2A2C), Hex(0x5D5658), Grain::Rock, 0.8f, 0.0f, 0.9f, 1.4f);
			break;
		case 5:
			s.Matters[MSkin] = Make(Hex(0x5FB03A), Hex(0x2F6E2A), Grain::Slime, 0.3f, 0.0f, 0.8f, 0.9f);
			s.Matters[MSkin2] = Make(Hex(0xF0E7A6), Hex(0xD6C56E), Grain::Slime, 0.34f, 0.0f, 0.8f, 0.6f);
			break;
		case 6:
			s.Matters[MSkin] = Make(Hex(0xE4EEF6), Hex(0xFFFFFF), Grain::Fur, 0.88f, 0.0f, 1.0f, 0.9f);
			s.Matters[MSkin2] = Make(Hex(0x7FB4DC), Hex(0x5A8CBC), Grain::Skin, 0.5f);
			f.Hands = MSkin2;
			break;
		case 7:
			s.Matters[MSkin] = Make(Hex(0x22252B), Hex(0x3B4048), Grain::Smooth, 0.35f);
			s.Matters[MSkin].Wear = 0.6f;
			s.Matters[MSkin2] = Make(Hex(0x5E7BE0), Hex(0x3C55B4), Grain::Skin, 0.5f);
			f.Arms = MSkin2;
			f.Legs = MSkin2;
			f.Hands = MSkin2;
			break;
		case 8:
			s.Matters[MSkin] = Make(Hex(0x1E7F72), Hex(0x4FB86A), Grain::Bone, 0.22f, 0.55f, 1.2f, 0.5f);
			s.Matters[MSkin].Wear = 0.4f;
			s.Matters[MSkin2] = Make(Hex(0xC99B5A), Hex(0x8E6432), Grain::Skin, 0.5f);
			s.Matters[MHorn] = Make(Hex(0x3A2A1C), Hex(0x6E5030), Grain::Bone, 0.3f);
			break;
		case 9:
			s.Matters[MSkin] = Make(Hex(0x9AA3B5), Hex(0x666F84), Grain::Feather, 0.62f, 0.0f, 0.8f, 1.0f);
			s.Matters[MSkin2] = Make(Hex(0x4E8A80), Hex(0x7A5896), Grain::Feather, 0.35f, 0.3f, 0.7f, 0.8f);
			break;
		case 10:
			s.Matters[MSkin] = Make(Hex(0x5E4630), Hex(0x33261A), Grain::Rock, 0.92f, 0.0f, 1.0f, 1.5f);
			break;
		default:
			s.Matters[MSkin] = Make(Hex(0x4FD0B0), Hex(0x2A9A8C), Grain::Skin, 0.38f, 0.0f, 0.9f, 0.8f);
			s.Matters[MSkin2] = Make(Hex(0x9FF0D8), Hex(0x6AD0B8), Grain::Skin, 0.4f);
			break;
		}

		s.Matters[MSkin].Grime = std::min(s.Matters[MSkin].Grime, 0.6f);
		Dress(c, f);

		switch (club)
		{
		case 0:
			Boltling(c, k, by);
			break;
		case 1:
			Barnacle(c, by);
			break;
		case 2:
			FoxKit(c, k, by);
			break;
		case 3:
			Bonelet(c, by);
			break;
		case 4:
			Coaly(c, by);
			break;
		case 5:
			Frog(c, k, by);
			break;
		case 6:
			Snowcap(c, k, by);
			break;
		case 7:
			Sparky(c, k, by);
			break;
		case 8:
			Scarab(c, by);
			break;
		case 9:
			Pawn(c, k, by);
			break;
		case 10:
			Peatling(c, by);
			break;
		default:
			Blip(c, k, by);
			break;
		}

		PaintKit(c, team, part, away, f,
			[club, k](const Spot& spot, Surface& t, int shirt)
			{
				if (spot.Of == MSkin && club == 4)
				{
					const glm::vec3 q = spot.At + 0.05f * glm::vec3(Noise(spot.At * 9.0f), Noise(spot.At * 9.0f + 31.0f), Noise(spot.At * 9.0f + 67.0f));
					const float hot = SmoothStep(0.022f, 0.004f, std::abs(Cloud(q * 9.0f, 2) - 0.5f)) * SmoothStep(0.4f, 0.6f, Cloud(spot.At * 4.0f + 5.0f, 2) + 0.1f);
					const glm::vec3 fire = glm::mix(Hex(0xE03A08), Hex(0xFFC24A), hot * hot);
					t.Glow = glm::max(t.Glow, fire * hot);
					t.Color = glm::mix(t.Color, fire, hot);
				}
				else if (spot.Of == MSkin && club == 5)
				{
					const float d = Cloud(spot.At * 19.0f, 2);
					t.Color = glm::mix(t.Color, Hex(0x2E6A24), SmoothStep(0.58f, 0.64f, d) * 0.8f);
				}
				else if (spot.Of == MSkin && club == 7 && spot.Joint == Head)
				{
					// The label on the battery: a plus and the club's stripe.
					const float back = SmoothStep(0.1f, 0.3f, spot.Normal.z);
					const float band = std::abs(spot.On.y - 0.05f) - 0.02f;
					const glm::vec2 p(spot.On.x, spot.On.y - 0.135f);
					const float plus = std::min(std::max(std::abs(p.x) - 0.036f, std::abs(p.y) - 0.0105f), std::max(std::abs(p.x) - 0.0105f, std::abs(p.y) - 0.036f));
					t.Color = glm::mix(t.Color, k.Shirt, SmoothStep(0.0015f, -0.0015f, band));
					t.Color = glm::mix(t.Color, k.Shirt, SmoothStep(0.0015f, -0.0015f, plus) * back);
				}
				else if (spot.Of == MSkin2 && club == 9)
				{
					const float n = 0.5f + 0.5f * std::sin(spot.At.y * 70.0f + spot.Normal.x * 4.0f);
					t.Color = glm::mix(Hex(0x2F8F72), Hex(0x8A4FB0), n) * (0.55f + 0.7f * glm::length(t.Color));
				}
				else if (spot.Of == MSkin && club == 11)
				{
					const float d = Cloud(spot.At * 26.0f, 2);
					t.Color = glm::mix(t.Color, Hex(0xBFFFE8), SmoothStep(0.64f, 0.7f, d) * 0.7f);
				}
				else if (shirt > 0 && ((spot.Of == MExtra && club == 1) || (spot.Of == MSkin && club == 8 && spot.Joint == Chest)) && spot.Normal.z > 0.35f)
				{
					// Where a shell hides the shirt, the number is painted on the shell.
					const std::string number = std::to_string(shirt);
					const float tall = 0.13f;
					const float d = Word(number.c_str(), glm::vec2(spot.On.x, spot.On.y - 0.02f) / tall) * tall;
					t.Color = glm::mix(t.Color, glm::vec3(0.08f), SmoothStep(0.0015f, -0.0015f, d - 0.006f));
					t.Color = glm::mix(t.Color, k.Number, SmoothStep(0.0015f, -0.0015f, d));
					t.Metal *= SmoothStep(-0.0015f, 0.0015f, d - 0.006f);
				}
			});
		return c;
	}

} // namespace SuperStrikers::Art
