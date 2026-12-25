#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Kit.h"

#include "Art/Crowd.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Sim/Teams.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace SuperStrikers::Grounds
{

	namespace
	{

		enum FanSwatch : int
		{
			Shirt,
			ShirtSecond,
			ShirtAccent,
			Jacket,
			JacketDark,
			Hoodie,
			Knit,
			Pale,
			Denim,
			DenimDark,
			Khaki,
			TrackDark,
			Trainer,
			Boot,
			HairDark,
			HairBrown,
			HairFair,
			HairGrey,
			HairRed,
			SkinA,
			SkinB,
			SkinC,
			SkinD,
			SkinE,
			FanSwatchCount,
		};

		struct Joints
		{
			glm::vec3 Elbow{ 0.0f }; // Of the right arm, from the shoulder; x outwards.
			glm::vec3 Hand{ 0.0f };	 // From the shoulder.
			glm::vec3 ElbowLeft{ 0.0f };
			glm::vec3 HandLeft{ 0.0f };
			float Lean = 0.0f;	// Forward.
			float Shift = 0.0f; // Of the hips, to the side.
			float Nod = 0.0f;
		};

		Joints JointsOf(FanPose pose)
		{
			Joints j;
			const auto both = [&](const glm::vec3& elbow, const glm::vec3& hand)
			{
				j.Elbow = j.ElbowLeft = elbow;
				j.Hand = j.HandLeft = hand;
			};

			switch (pose)
			{
			case FanPose::Idle:
				both({ 0.07f, -0.27f, -0.02f }, { 0.06f, -0.5f, 0.09f });
				j.Shift = 0.02f;
				break;
			case FanPose::Shifted:
				both({ 0.09f, -0.26f, -0.05f }, { -0.06f, -0.34f, 0.17f }); // Hands together in front.
				j.Shift = -0.035f;
				j.Nod = 0.1f;
				break;
			case FanPose::ClapOpen:
				both({ 0.11f, -0.2f, 0.12f }, { 0.06f, -0.03f, 0.32f });
				j.Lean = 0.05f;
				break;
			case FanPose::ClapShut:
				both({ 0.05f, -0.2f, 0.15f }, { -0.17f, 0.0f, 0.33f });
				j.Lean = 0.05f;
				break;
			case FanPose::ArmsUp:
				both({ 0.13f, 0.21f, 0.04f }, { 0.18f, 0.49f, 0.08f });
				j.Lean = -0.05f;
				j.Nod = -0.22f;
				break;
			case FanPose::Fist:
				both({ 0.12f, -0.22f, 0.04f }, { 0.09f, -0.12f, 0.27f });
				j.Elbow = { 0.11f, 0.2f, 0.07f };
				j.Hand = { 0.1f, 0.48f, 0.13f };
				j.Nod = -0.12f;
				j.Shift = 0.03f;
				break;
			case FanPose::Scarf:
				both({ 0.17f, 0.17f, 0.03f }, { 0.2f, 0.43f, 0.06f });
				j.Nod = -0.08f;
				break;
			case FanPose::Despair:
				both({ 0.2f, 0.12f, 0.08f }, { -0.09f, 0.29f, 0.05f });
				j.Lean = 0.12f;
				j.Nod = 0.28f;
				break;
			case FanPose::Count: break;
			}

			return j;
		}

		// A tapering limb with its own round normals.
		void Limb(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float ra, float rb, int segments, int swatch)
		{
			const glm::vec3 along = b - a;

			if (glm::length(along) < 1e-4f)
			{
				return;
			}

			const glm::mat3 basis = Engine::Procedural::Basis(along, std::abs(glm::normalize(along).z) < 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0));

			for (int i = 0; i < segments; ++i)
			{
				const float t0 = 2.0f * Pi * static_cast<float>(i) / static_cast<float>(segments);
				const float t1 = 2.0f * Pi * static_cast<float>(i + 1) / static_cast<float>(segments);
				const glm::vec3 d0 = basis[1] * std::cos(t0) + basis[2] * std::sin(t0);
				const glm::vec3 d1 = basis[1] * std::cos(t1) + basis[2] * std::sin(t1);
				mesh.QuadSmooth({ a + d0 * ra, a + d1 * ra, b + d1 * rb, b + d0 * rb }, { d0, d1, d1, d0 }, swatch);
			}
		}

		// An egg: `squash` its half sizes; the swatch by height and front.
		template <typename Pick> void Egg(FlatMesh& mesh, const glm::vec3& centre, const glm::vec3& half, const glm::mat3& turn, int around, int up, Pick pick)
		{
			const auto normal = [&](int i, int k)
			{
				const float a = 2.0f * Pi * static_cast<float>(i) / static_cast<float>(around);
				const float e = Pi * (static_cast<float>(k) / static_cast<float>(up) - 0.5f);
				return glm::vec3(std::cos(e) * std::sin(a), std::sin(e), std::cos(e) * std::cos(a));
			};

			for (int k = 0; k < up; ++k)
			{
				for (int i = 0; i < around; ++i)
				{
					const glm::vec3 n[4] = { normal(i, k), normal(i + 1, k), normal(i + 1, k + 1), normal(i, k + 1) };
					const glm::vec3 middle = (n[0] + n[1] + n[2] + n[3]) * 0.25f;
					std::array<glm::vec3, 4> p;
					std::array<glm::vec3, 4> out;

					for (std::size_t v = 0; v < 4; ++v)
					{
						p[v] = centre + turn * (n[v] * half);
						out[v] = turn * glm::normalize(n[v] / half);
					}

					mesh.QuadSmooth(p, out, pick(middle));
				}
			}
		}

		struct Outfit
		{
			int Top = Shirt;
			int Sleeve = Shirt;
			bool Short = false; // Bare forearms.
			int Legs = Denim;
			int Feet = Trainer;
			int Hair = HairDark;
			int Skin = SkinA;
			int Hat = 0; // 0 none, 1 bobble hat, 2 cap, 3 hood.
			int HatColor = Shirt;
			bool Scarf = false;
			bool Long = false; // Hair.
			float Tall = 1.0f;
			float Wide = 1.0f;
		};

		Outfit Dress(int cast, int half, int k)
		{
			const auto roll = [&](int what) { return Hash(cast * 16 + half * 8 + k, what, 40013u); };
			const auto pick = [&](int what, std::initializer_list<int> from) { return *(from.begin() + std::min(static_cast<std::size_t>(roll(what) * static_cast<float>(from.size())), from.size() - 1)); };
			Outfit o;
			// Two in three wear something of the side's.
			o.Top = pick(1, { Shirt, Shirt, Shirt, ShirtSecond, ShirtSecond, Shirt, ShirtAccent, Jacket, JacketDark, Hoodie, Knit, Pale });
			o.Sleeve = o.Top == Shirt && roll(2) < 0.4f ? static_cast<int>(ShirtSecond) : o.Top;
			o.Short = (o.Top == Shirt || o.Top == ShirtSecond || o.Top == ShirtAccent || o.Top == Pale) && roll(3) < 0.6f;
			o.Legs = pick(4, { Denim, Denim, DenimDark, DenimDark, Khaki, TrackDark, TrackDark });
			o.Feet = pick(5, { Trainer, Boot, Boot });
			o.Hair = pick(6, { HairDark, HairDark, HairDark, HairBrown, HairBrown, HairFair, HairGrey, HairRed });
			o.Skin = pick(7, { SkinA, SkinB, SkinC, SkinD, SkinE });
			o.Hat = roll(8) < 0.2f ? 1 : roll(8) < 0.36f ? 2 : (o.Top == Hoodie && roll(8) < 0.7f) ? 3 : 0;
			o.HatColor = o.Hat == 3 ? static_cast<int>(Hoodie) : pick(9, { Shirt, ShirtSecond, ShirtAccent, JacketDark });
			o.Scarf = roll(10) < 0.36f;
			o.Long = roll(11) < 0.4f;
			o.Tall = 0.92f + 0.17f * roll(12);
			o.Wide = 0.9f + 0.28f * roll(13);
			return o;
		}

		void Person(FlatMesh& mesh, const Outfit& o, const Joints& j, int detail)
		{
			const bool fine = detail > 1;
			const bool plain = detail == 0;
			const int round = fine ? 8 : plain ? 3 : 5;
			const float w = o.Wide;
			const glm::vec3 hips(j.Shift, 0.88f, 0.0f);
			const glm::vec3 chest = hips + glm::vec3(-j.Shift * 0.8f, 0.42f, 0.42f * j.Lean);
			const glm::vec3 neck = chest + glm::vec3(0, 0.13f, 0.12f * j.Lean + 0.01f);

			for (const float side : { -1.0f, 1.0f })
			{
				const glm::vec3 foot(side * 0.12f * w, 0.05f, side * 0.03f);
				const glm::vec3 hip = hips + glm::vec3(side * 0.085f * w, -0.04f, 0);
				const glm::vec3 knee = glm::mix(foot, hip, 0.52f) + glm::vec3(side * 0.012f, 0, 0.035f);
				// The two halves run into each other: no gap at a bent knee.
				Limb(mesh, foot + glm::vec3(0, 0.02f, 0), knee + glm::normalize(knee - foot) * 0.03f, 0.062f * w, 0.066f * w, round, o.Legs);
				Limb(mesh, knee - glm::normalize(hip - knee) * 0.03f, hip, 0.067f * w, 0.094f * w, round, o.Legs);
				// A shoe.
				if (!plain)
				{
					Egg(mesh, foot + glm::vec3(0, 0.0f, 0.045f), { 0.052f, 0.05f, 0.125f }, glm::mat3(1.0f), fine ? 8 : plain ? 4 : 5, fine ? 4 : 2, [&](const glm::vec3&) { return o.Feet; });
				}
			}

			// The trunk: ellipses from the hips to the collar.
			struct Ring
			{
				glm::vec3 At;
				float X;
				float Z;
			};
			const Ring rings[] = { { hips + glm::vec3(0, -0.11f, 0), 0.146f * w, 0.108f * w }, { hips + glm::vec3(0, 0.03f, 0), 0.153f * w, 0.118f * w }, { glm::mix(hips, chest, 0.55f), 0.149f * w, 0.114f * w },
				{ chest, 0.176f * w, 0.121f * w }, { chest + glm::vec3(0, 0.085f, 0), 0.158f * w, 0.092f }, { neck, 0.056f, 0.055f } };
			const int around = fine ? 14 : plain ? 5 : 8;
			constexpr int RingCount = 6;

			for (int r = 0; r + 1 < RingCount; ++r)
			{
				for (int i = 0; i < around; ++i)
				{
					std::array<glm::vec3, 4> p;
					std::array<glm::vec3, 4> n;
					const std::array<std::pair<int, int>, 4> corners{ { { r, i }, { r, i + 1 }, { r + 1, i + 1 }, { r + 1, i } } };

					for (std::size_t v = 0; v < 4; ++v)
					{
						const Ring& ring = rings[corners[v].first];
						const float a = 2.0f * Pi * static_cast<float>(corners[v].second) / static_cast<float>(around);
						p[v] = ring.At + glm::vec3(std::sin(a) * ring.X, 0, std::cos(a) * ring.Z);
						const float rise = corners[v].first == 5 ? 1.0f : corners[v].first == 4 ? 0.75f : corners[v].first == 0 ? -0.25f : corners[v].first == 3 ? 0.16f : 0.02f;
						n[v] = glm::normalize(glm::vec3(std::sin(a) / ring.X * 0.12f, rise, std::cos(a) / ring.Z * 0.12f));
					}

					mesh.QuadSmooth(p, n, o.Top);
				}
			}

			// Arms.
			for (const float side : { -1.0f, 1.0f })
			{
				const glm::vec3 shoulder = chest + glm::vec3(side * 0.168f * w, 0.055f, 0);
				const glm::vec3 e = side > 0.0f ? j.Elbow : j.ElbowLeft;
				const glm::vec3 h = side > 0.0f ? j.Hand : j.HandLeft;
				const glm::vec3 elbow = shoulder + glm::vec3(side * e.x, e.y, e.z);
				const glm::vec3 hand = shoulder + glm::vec3(side * h.x, h.y, h.z);
				if (!plain)
				{
					Egg(mesh, shoulder - glm::vec3(side * 0.012f, 0.004f, 0), glm::vec3(0.0605f * w), glm::mat3(1.0f), fine ? 8 : plain ? 4 : 5, fine ? 4 : 2, [&](const glm::vec3&) { return o.Sleeve; });
				}

				Limb(mesh, shoulder, elbow + glm::normalize(elbow - shoulder) * 0.018f, 0.057f * w, 0.046f, round, o.Sleeve);
				Limb(mesh, elbow - glm::normalize(hand - elbow) * 0.018f, hand, o.Short ? 0.038f : 0.046f, 0.03f, round, o.Short ? o.Skin : o.Sleeve);
				Egg(mesh, hand + glm::normalize(hand - elbow) * 0.035f, { 0.04f, 0.05f, 0.036f }, glm::mat3(1.0f), fine ? 7 : plain ? 3 : 4, fine ? 4 : 2, [&](const glm::vec3&) { return o.Skin; });
			}

			// Head, hair, hat.
			const glm::mat3 turn = glm::mat3(glm::rotate(glm::mat4(1.0f), j.Nod + j.Lean, glm::vec3(1, 0, 0)));
			const glm::vec3 head = neck + turn * glm::vec3(0, 0.145f, 0.015f);
			Limb(mesh, neck - glm::vec3(0, 0.03f, 0), head, 0.048f, 0.05f, fine ? 7 : 4, o.Skin);
			Egg(mesh, head, { 0.079f, 0.114f, 0.094f }, turn, fine ? 12 : plain ? 5 : 6, fine ? 8 : plain ? 3 : 4, [&](const glm::vec3&) { return o.Skin; });

			if (fine)
			{
				// Enough of a face to read as one: nose, brow in shade.
				Egg(mesh, head + turn * glm::vec3(0, -0.012f, 0.094f), { 0.013f, 0.022f, 0.016f }, turn, 5, 3, [&](const glm::vec3&) { return o.Skin; });

				for (const float side : { -1.0f, 1.0f })
				{
					Egg(mesh, head + turn * glm::vec3(side * 0.031f, 0.018f, 0.083f), { 0.012f, 0.007f, 0.007f }, turn, 5, 3, [&](const glm::vec3&) { return static_cast<int>(HairDark); });
					Egg(mesh, head + turn * glm::vec3(side * 0.079f, 0.0f, 0.0f), { 0.012f, 0.026f, 0.018f }, turn, 5, 3, [&](const glm::vec3&) { return o.Skin; });
				}
			}

			const auto cap = [&](float from, float scale, const glm::vec3& shift, int swatch)
			{
				// The upper part of a slightly larger egg.
				FlatMesh shell;
				Egg(shell, head + turn * shift, glm::vec3(0.079f, 0.114f, 0.094f) * scale, turn, fine ? 12 : 6, fine ? 8 : 4, [&](const glm::vec3& n) { return n.y * 0.8f - n.z * 0.62f > from ? swatch : -1; });

				for (std::size_t t = 0; t + 2 < shell.Vertices().size(); t += 3)
				{
					const auto& v = shell.Vertices();

					if (v[t].Swatch >= 0)
					{
						mesh.QuadSmooth({ v[t].Position, v[t + 1].Position, v[t + 2].Position, v[t + 2].Position }, { v[t].Normal, v[t + 1].Normal, v[t + 2].Normal, v[t + 2].Normal }, swatch);
					}
				}
			};

			if (o.Hat != 1 && o.Hat != 3)
			{
				cap(0.12f, 1.09f, { 0, 0.006f, -0.006f }, o.Hair);

				if (o.Long)
				{
					Egg(mesh, head + turn * glm::vec3(0, -0.075f, -0.055f), { 0.08f, 0.12f, 0.045f }, turn, fine ? 8 : 5, fine ? 5 : 3, [&](const glm::vec3&) { return o.Hair; });
				}
			}

			if (o.Hat == 1)
			{
				cap(0.1f, 1.17f, { 0, 0.012f, -0.004f }, o.HatColor);
				Egg(mesh, head + turn * glm::vec3(0, 0.155f, -0.01f), glm::vec3(0.034f), turn, fine ? 7 : 4, fine ? 5 : 3, [&](const glm::vec3&) { return static_cast<int>(ShirtSecond); });
			}
			else if (o.Hat == 2)
			{
				cap(0.3f, 1.14f, { 0, 0.018f, 0 }, o.HatColor);
				Egg(mesh, head + turn * glm::vec3(0, 0.062f, 0.105f), { 0.066f, 0.009f, 0.066f }, turn, fine ? 8 : 5, fine ? 3 : 2, [&](const glm::vec3&) { return o.HatColor; });
			}
			else if (o.Hat == 3)
			{
				cap(-0.02f, 1.24f, { 0, 0.0f, -0.012f }, o.HatColor);
			}

			// A scarf: held up tight, or round the neck with an end hanging.
			if (j.Hand.y > 0.4f && j.Elbow.y < 0.18f && j.Elbow.y > 0.15f)
			{
				const glm::vec3 left = chest + glm::vec3(-(0.168f * w + j.HandLeft.x), 0.055f + j.HandLeft.y + 0.03f, j.HandLeft.z);
				const glm::vec3 right = chest + glm::vec3(0.168f * w + j.Hand.x, 0.055f + j.Hand.y + 0.03f, j.Hand.z);
				constexpr int Bars = 9;

				for (int b = 0; b < Bars; ++b)
				{
					const float t = (static_cast<float>(b) + 0.5f) / Bars;
					const glm::vec3 at = glm::mix(left + glm::vec3(-0.12f, 0, 0), right + glm::vec3(0.12f, 0, 0), t) - glm::vec3(0, 0.03f * std::sin(t * Pi), 0);
					mesh.Box(at, { (right.x - left.x + 0.24f) * 0.5f / Bars, 0.085f, 0.008f }, glm::mat3(1.0f), b % 2 ? Shirt : ShirtSecond);
				}
			}
			else if (o.Scarf)
			{
				Egg(mesh, neck + glm::vec3(0, 0.0f, 0.008f), { 0.088f, 0.042f, 0.083f }, glm::mat3(1.0f), fine ? 10 : 6, fine ? 4 : 2, [&](const glm::vec3& n) { return n.x > 0.0f ? static_cast<int>(Shirt) : static_cast<int>(ShirtSecond); });
				mesh.Box(neck + glm::vec3(0.045f, -0.17f, 0.115f * w + 0.03f * j.Lean + 0.012f), { 0.035f, 0.15f, 0.01f }, glm::mat3(1.0f), ShirtSecond);
			}
		}

	} // namespace

	FlatMesh BuildFans(int cast, int half, FanPose pose, int detail)
	{
		FlatMesh mesh;

		for (int k = 0; k < 4; ++k)
		{
			const auto roll = [&](int what) { return Hash(cast * 16 + half * 8 + k, what, 977u); };
			const Outfit outfit = Dress(cast, half, k);
			FanPose own = pose;

			// Not everybody at once: one in each four does something of their own.
			if (k == (cast + half) % 4)
			{
				own = pose == FanPose::Scarf ? FanPose::ArmsUp : pose == FanPose::ClapShut ? FanPose::ClapOpen : pose == FanPose::ClapOpen ? FanPose::ClapShut : pose == FanPose::ArmsUp ? FanPose::Fist : pose == FanPose::Despair ? FanPose::Idle : pose;
			}

			FlatMesh person;
			Joints joints = JointsOf(own);
			// Nobody holds an arm quite as the next one does.
			const float loose = 0.05f;
			joints.Hand += loose * (glm::vec3(roll(1), roll(2), roll(3)) - 0.5f);
			joints.HandLeft += loose * (glm::vec3(roll(4), roll(5), roll(6)) - 0.5f);
			joints.Lean += 0.06f * (roll(7) - 0.5f);
			Person(person, outfit, joints, detail);
			// Every other place of eight.
			const float x = (static_cast<float>(k * 2 + half) - 3.5f) * (FanLot / 8.0f) + 0.12f * (roll(8) - 0.5f);
			const glm::mat4 where = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), { x, 0, 0.14f * (roll(9) - 0.5f) }), 0.5f * (roll(10) - 0.5f), glm::vec3(0, 1, 0)), glm::vec3(outfit.Tall));
			mesh.Append(person, where);
		}

		return mesh;
	}

	Engine::Procedural::PaletteImages PaintFans(const Colours& colors)
	{
		using Engine::Procedural::Grain;
		std::vector<Engine::Procedural::SwatchPaint> s(FanSwatchCount);
		const auto set = [&](int what, const glm::vec3& color, float rough) { s[static_cast<std::size_t>(what)] = { color, rough, 0.0f, glm::vec3(0.0f), Grain::Plain, 0.0f }; };
		// Washed a hundred times: never quite the colour on the poster.
		const auto worn = [](const glm::vec3& c) { return glm::mix(c, glm::vec3(glm::dot(c, glm::vec3(0.3f, 0.55f, 0.15f))), 0.2f) * 0.84f; };
		set(Shirt, worn(colors.Main), 0.88f);
		set(ShirtSecond, worn(colors.Second), 0.88f);
		set(ShirtAccent, worn(glm::mix(colors.Accent, colors.Main, 0.25f)), 0.88f);
		set(Jacket, { 0.36f, 0.31f, 0.24f }, 0.8f);
		set(JacketDark, { 0.1f, 0.105f, 0.12f }, 0.7f);
		set(Hoodie, { 0.36f, 0.37f, 0.39f }, 0.95f);
		set(Knit, { 0.42f, 0.2f, 0.17f }, 0.95f);
		set(Pale, { 0.78f, 0.76f, 0.71f }, 0.9f);
		set(Denim, { 0.2f, 0.29f, 0.42f }, 0.92f);
		set(DenimDark, { 0.1f, 0.125f, 0.18f }, 0.92f);
		set(Khaki, { 0.42f, 0.36f, 0.26f }, 0.92f);
		set(TrackDark, { 0.075f, 0.08f, 0.09f }, 0.8f);
		set(Trainer, { 0.72f, 0.71f, 0.69f }, 0.6f);
		set(Boot, { 0.11f, 0.08f, 0.06f }, 0.6f);
		set(HairDark, { 0.055f, 0.045f, 0.042f }, 0.7f);
		set(HairBrown, { 0.2f, 0.125f, 0.075f }, 0.7f);
		set(HairFair, { 0.62f, 0.47f, 0.27f }, 0.7f);
		set(HairGrey, { 0.52f, 0.51f, 0.5f }, 0.7f);
		set(HairRed, { 0.45f, 0.17f, 0.07f }, 0.7f);
		set(SkinA, { 0.83f, 0.63f, 0.52f }, 0.55f);
		set(SkinB, { 0.72f, 0.51f, 0.39f }, 0.55f);
		set(SkinC, { 0.55f, 0.37f, 0.26f }, 0.55f);
		set(SkinD, { 0.38f, 0.24f, 0.17f }, 0.55f);
		set(SkinE, { 0.25f, 0.155f, 0.115f }, 0.5f);
		return Engine::Procedural::MakePaletteImages(512, s, 0.12f, 9u);
	}

	namespace
	{

		constexpr int FlagFrames = 12;

		// Cloth on a pole at a moment of its wave. The pole is the y axis from 0.
		UvMesh FlagCloth(int frame)
		{
			UvMesh mesh;
			constexpr int Along = 14;
			constexpr int Down = 5;
			constexpr float Long = 2.1f;
			constexpr float High = 1.35f;
			const float t = static_cast<float>(frame) / FlagFrames * 2.0f * Pi;
			const auto point = [&](float u, float v)
			{
				const float x = Long * u;
				const float wave = 0.34f * std::pow(std::max(u, 0.0f), 0.8f) * std::sin(u * 6.6f - t + 0.7f * v) + 0.09f * u * std::sin(u * 13.0f - 2.0f * t + 2.0f * v);
				return glm::vec3(x * (0.94f - 0.05f * std::sin(t)), 3.35f - High * v - 0.16f * u * u + 0.05f * u * std::sin(t + u * 4.0f), wave);
			};
			const auto vertex = [&](int i, int k)
			{
				const float u = static_cast<float>(i) / Along;
				const float v = static_cast<float>(k) / Down;
				const glm::vec3 du = point(u + 0.01f, v) - point(u - 0.01f, v);
				const glm::vec3 dv = point(u, v - 0.01f) - point(u, v + 0.01f);
				return UvMesh::Vertex{ point(u, v), glm::normalize(glm::cross(du, dv)), { u, v } };
			};

			for (int i = 0; i < Along; ++i)
			{
				for (int k = 0; k < Down; ++k)
				{
					const std::array<UvMesh::Vertex, 4> face{ vertex(i, k + 1), vertex(i + 1, k + 1), vertex(i + 1, k), vertex(i, k) };
					mesh.QuadSmooth(face[0], face[1], face[2], face[3]);
					// The back is a cloth of its own: the name reads from there too.
					std::array<UvMesh::Vertex, 4> back = face;

					for (auto& v : back)
					{
						v.Position -= v.Normal * 0.004f;
						v.Normal = -v.Normal;
						v.Uv.x = 1.0f - v.Uv.x;
					}

					mesh.QuadSmooth(back[3], back[2], back[1], back[0]);
				}
			}

			return mesh;
		}

	} // namespace

} // namespace SuperStrikers::Grounds

namespace SuperStrikers::Bake
{

	namespace
	{

		// Everybody is small in the picture: round a limb the faces share their corners, whatever the
		// grain of the cloth does there. That is a third of the size.
		MeshData Round(MeshData mesh)
		{
			std::map<std::array<float, 8>, glm::vec2> known;

			for (auto& v : mesh.Vertices)
			{
				auto& uv = v.TexCoord0;
				const float grid = static_cast<float>(Engine::Procedural::PaletteGrid);
				const auto [found, fresh] = known.try_emplace({ v.Position[0], v.Position[1], v.Position[2], v.Normal[0], v.Normal[1], v.Normal[2], std::floor(uv[0] * grid), std::floor(uv[1] * grid) }, uv[0], uv[1]);
				uv = { found->second.x, found->second.y };
				v.Tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
			}

			mesh = Weld(std::move(mesh));
			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return mesh;
		}

	} // namespace

	using namespace Grounds;

	void AddCrowd(Swim::AssetBaker::Baker& baker)
	{
		AddPainted(baker, "Crowd/Fans", { .Normal = false },
			[]
			{
				const Engine::Procedural::PaletteImages images = PaintFans(ColoursOf(0));
				MaterialSpec spec;
				spec.Name = "Fans";
				spec.Color = &images.Color;
				spec.Surface = &images.Surface;
				spec.Cells = Engine::Procedural::PaletteGrid;
				spec.Metallic = 1.0f;
				spec.Roughness = 1.0f;
				spec.Body = true;
				return Engine::Procedural::PrepareMaterial(spec);
			});
		Engine::MaterialAsset cloth;
		cloth.BaseColor = glm::vec4(1.0f);
		cloth.Roughness = 0.9f;
		cloth.Rain = Engine::MaterialRain::Body;
		AddMaterial(baker, "Materials/Crowd/Flag.swimmat", cloth);
		Engine::MaterialAsset pole;
		pole.BaseColor = glm::vec4(Linear({ 0.8f, 0.79f, 0.76f }), 1.0f);
		pole.Roughness = 0.5f;
		AddMaterial(baker, "Materials/Crowd/Pole.swimmat", pole);

		baker.AddModel("Models/Crowd/Fans.glb",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				const std::uint32_t look = model.AddMaterial("Materials/Crowd/Fans.swimmat");
				model.SetCompressed(true);

				for (int cast = 0; cast < FanCasts; ++cast)
				{
					for (int half = 0; half < 2; ++half)
					{
						for (int detail = 0; detail < FanDetails; ++detail)
						{
							for (int p = 0; p < static_cast<int>(FanPose::Count); ++p)
							{
								const auto pose = static_cast<FanPose>(p);
								const std::string name = FanMeshName(cast, half, pose, detail);
								// In rows, for whoever opens the file; the game places them itself.
								const glm::vec3 stand(static_cast<float>(p) * 4.0f, 0.0f, static_cast<float>(cast * 2 + half + detail * (FanCasts * 2 + 1)) * 2.0f);
								model.AddNode(name, model.AddMesh(name, Round(BuildFans(cast, half, pose, detail).ToMeshData()), look), stand);
							}
						}
					}
				}
			});
		baker.AddModel("Models/Crowd/Flag.glb",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				const std::uint32_t look = model.AddMaterial("Materials/Crowd/Flag.swimmat");

				for (int frame = 0; frame < FlagFrames; ++frame)
				{
					const std::string name = "Cloth " + std::to_string(frame);
					model.AddNode(name, model.AddMesh(name, Weld(FlagCloth(frame).ToMeshData()), look), glm::vec3(static_cast<float>(frame + 1) * 1.5f, 0.0f, 0.0f)); // Side by side: a strip of film.
				}

				FlatMesh pole;
				Tube(pole, { 0, 0.9f, 0 }, { 0, 3.42f, 0 }, 0.018f, 8, White);
				model.AddNode("Pole", model.AddMesh("Pole", Weld(pole.ToMeshData()), model.AddMaterial("Materials/Crowd/Pole.swimmat")));
			});
	}

} // namespace SuperStrikers::Bake
