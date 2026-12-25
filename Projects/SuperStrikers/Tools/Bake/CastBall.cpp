#include "Tools/Bake/CastBall.h"

#include "Sim/Teams.h"
#include "Engine/Math/Easing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace SuperStrikers::Art
{

	namespace
	{

		constexpr int Side = 384;		// Texels of one face of the cube it is made from.
		constexpr float Border = 8.0f;	// Of them, round the edge: painted past the face, for the smaller mips.
		constexpr int Steps = 22;		// Quads along a face.
		constexpr float CapEdge = 0.50f; // Radians from an axis to the seam round its panel.

		// Which way a point (-1..1 each way) of a face looks. Evened out, so that no texel is much
		// bigger than another.
		glm::vec3 Way(int face, float u, float v)
		{
			constexpr float Quarter = 0.785398f;
			const float a = std::tan(u * Quarter);
			const float b = std::tan(v * Quarter);

			switch (face)
			{
			case 0: return glm::normalize(glm::vec3(1, b, -a));
			case 1: return glm::normalize(glm::vec3(-1, b, a));
			case 2: return glm::normalize(glm::vec3(a, 1, -b));
			case 3: return glm::normalize(glm::vec3(a, -1, b));
			case 4: return glm::normalize(glm::vec3(a, b, 1));
			default: return glm::normalize(glm::vec3(-a, b, -1));
			}
		}

		struct Panel
		{
			bool Cap = false;
			int Which = 0;		 // The axis, or the octant.
			float Edge = 0.0f;	 // Radians to the nearest seam.
			glm::vec2 At{ 0.0f }; // On a cap: radians from its middle.
			float Corner = 0.0f; // On the others: 0 in the middle, 1 in a corner.
		};

		// Six round panels, and eight between them that meet along the planes of the axes.
		Panel PanelAt(const glm::vec3& d)
		{
			const glm::vec3 a = glm::abs(d);
			const int axis = a.x > a.y && a.x > a.z ? 0 : (a.y > a.z ? 1 : 2);
			const float angle = std::acos(std::clamp(a[axis], 0.0f, 1.0f));
			Panel panel;

			if (angle < CapEdge)
			{
				panel.Cap = true;
				panel.Which = axis * 2 + (d[axis] < 0.0f ? 1 : 0);
				panel.Edge = CapEdge - angle;
				glm::vec2 on = axis == 0 ? glm::vec2(-d.z * (d.x < 0 ? -1.0f : 1.0f), d.y) : axis == 1 ? glm::vec2(d.x, -d.z * (d.y < 0 ? -1.0f : 1.0f)) : glm::vec2(d.x * (d.z < 0 ? -1.0f : 1.0f), d.y);
				panel.At = glm::length(on) > 1.0e-5f ? glm::normalize(on) * angle : on;
			}
			else
			{
				panel.Which = (d.x < 0 ? 1 : 0) + (d.y < 0 ? 2 : 0) + (d.z < 0 ? 4 : 0);
				panel.Edge = std::min(angle - CapEdge, std::asin(std::min({ a.x, a.y, a.z })));
				panel.Corner = std::clamp((0.57735f - std::min({ a.x, a.y, a.z })) / 0.57735f, 0.0f, 1.0f);
			}

			return panel;
		}

		// Distance to a five-pointed star, its points `r` from the middle.
		float Star(glm::vec2 p, float r)
		{
			const float turn = 1.2566371f;
			float angle = std::atan2(p.x, p.y);
			angle = std::abs(angle - turn * std::round(angle / turn));
			p = glm::length(p) * glm::vec2(std::sin(angle), std::cos(angle));
			const glm::vec2 tip(0.0f, r);
			const glm::vec2 notch = 0.44f * r * glm::vec2(std::sin(turn * 0.5f), std::cos(turn * 0.5f));
			const glm::vec2 along = glm::normalize(notch - tip);
			const glm::vec2 from = p - tip;
			return from.x * -along.y + from.y * along.x < 0.0f ? -std::abs(from.x * along.y - from.y * along.x) : std::abs(from.x * along.y - from.y * along.x);
		}

		// Out of the round, in radii.
		float HighAt(const glm::vec3& d)
		{
			const Panel panel = PanelAt(d);
			// Panels are padded: they round off into the seam.
			const float seam = 1.0f - Engine::SmoothStep(0.0f, 0.05f, panel.Edge);
			float high = -0.026f * seam * seam;
			// Two rows of stitches along it.
			const float row = std::abs(panel.Edge - 0.034f);

			if (row < 0.008f)
			{
				const float along = panel.Cap ? std::atan2(panel.At.y, panel.At.x) * 8.0f : (d.x + 2.0f * d.y + 3.0f * d.z) * 9.0f;
				high += 0.003f * Engine::SmoothStep(0.15f, 0.6f, std::sin(along * 6.2831853f)) * (1.0f - row / 0.008f);
			}

			// Pebbled, and worn smooth in places.
			const float worn = Engine::SmoothStep(0.45f, 0.7f, Cloud(d * 2.4f + glm::vec3(7.0f), 3));
			high += 0.0036f * (Noise(d * 46.0f) - 0.5f) * (1.0f - 0.7f * worn) * (1.0f - seam);

			if (panel.Cap)
			{
				// The print is a skin of its own.
				high += 0.0016f * Engine::SmoothStep(0.012f, -0.004f, Star(panel.At, 0.27f));
			}

			return high;
		}

		std::uint8_t Byte(float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

	} // namespace

	BallModel MakeBall(int team, const Share& share)
	{
		const TeamInfo& info = GetTeam(team);
		BallModel ball;
		ball.Width = Side * 3;
		ball.Height = Side * 2;
		const std::size_t bytes = static_cast<std::size_t>(ball.Width) * static_cast<std::size_t>(ball.Height) * 4;
		ball.Color.assign(bytes, 255);
		ball.Surface.assign(bytes, 255);
		ball.Normal.assign(bytes, 255);
		ball.Glow.assign(bytes, 255);
		constexpr float Half = static_cast<float>(Side) * 0.5f;
		constexpr float Reach = Half - Border; // Texels to the edge of the face.

		auto& mesh = ball.Mesh.Mesh;

		for (int face = 0; face < 6; ++face)
		{
			const auto first = static_cast<std::uint32_t>(mesh.Vertices.size());

			for (int y = 0; y <= Steps; ++y)
			{
				for (int x = 0; x <= Steps; ++x)
				{
					const float u = static_cast<float>(x) / Steps * 2.0f - 1.0f;
					const float v = static_cast<float>(y) / Steps * 2.0f - 1.0f;
					const glm::vec3 d = Way(face, u, v);
					glm::vec3 t = Way(face, u + 0.01f, v) - Way(face, u - 0.01f, v);
					t = glm::normalize(t - d * glm::dot(t, d));
					Swim::Render::StandardVertex vertex{};
					vertex.Position = { d.x, d.y, d.z };
					vertex.Normal = { d.x, d.y, d.z };
					vertex.Tangent = { t.x, t.y, t.z, 1.0f };
					vertex.TexCoord0 = { (static_cast<float>(face % 3 * Side) + Half + u * Reach) / static_cast<float>(ball.Width), (static_cast<float>(face / 3 * Side) + Half + v * Reach) / static_cast<float>(ball.Height) };
					mesh.Vertices.push_back(vertex);
				}
			}

			for (std::uint32_t y = 0; y < Steps; ++y)
			{
				for (std::uint32_t x = 0; x < Steps; ++x)
				{
					const std::uint32_t a = first + y * (Steps + 1) + x;
					const std::uint32_t b = a + Steps + 1;
					mesh.Indices.insert(mesh.Indices.end(), { a, a + 1, b + 1, a, b + 1, b });
				}
			}
		}

		Swim::Render::SkinInfluence whole{};
		whole.Joints = { 0, 0, 0, 0 };
		whole.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
		ball.Mesh.Influences.assign(mesh.Vertices.size(), whole);
		ball.Mesh.JointCount = 1;
		ball.Mesh.Height = 2.0f;

		const auto luma = [](const glm::vec3& c) { return glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f)); };
		const glm::vec3 white(0.9f, 0.885f, 0.83f);
		const glm::vec3 dark(0.085f, 0.085f, 0.1f);
		const glm::vec3 main = info.Primary;
		// The star stands out from its panel, and the stripes from the white.
		const glm::vec3 print = luma(main) > 0.55f ? dark : white;
		const glm::vec3 trim = luma(info.Secondary) > 0.7f ? glm::mix(info.Accent, dark, 0.15f) : info.Secondary;
		const auto row = [&](int y)
		{
			for (int x = 0; x < ball.Width; ++x)
			{
				const int face = y / Side * 3 + x / Side;
				const float u = (static_cast<float>(x % Side) + 0.5f - Half) / Reach;
				const float v = (static_cast<float>(y % Side) + 0.5f - Half) / Reach;
				const glm::vec3 d = Way(face, u, v);
				const Panel panel = PanelAt(d);
				const float seam = 1.0f - Engine::SmoothStep(0.004f, 0.016f, panel.Edge);
				glm::vec3 color = white;
				float rough = 0.56f;

				if (panel.Cap)
				{
					const float r = glm::length(panel.At);
					color = main;
					color = glm::mix(color, dark, Engine::SmoothStep(0.395f, 0.4f, r) * Engine::SmoothStep(0.462f, 0.457f, r));
					const float star = Engine::SmoothStep(0.004f, -0.004f, Star(panel.At, 0.27f));
					color = glm::mix(color, print, star);
					rough = 0.5f - 0.12f * star;
				}
				else
				{
					// Bent stripes that run round the corners: they show how it spins.
					const float t = panel.Corner;
					color = glm::mix(color, trim, Engine::SmoothStep(0.45f, 0.46f, t) * Engine::SmoothStep(0.68f, 0.67f, t));
					color = glm::mix(color, dark, Engine::SmoothStep(0.76f, 0.77f, t));
				}

				// Played with on tarmac: scuffs one way, grime in the seams and wherever it lies.
				const float blotch = Cloud(d * 3.1f + glm::vec3(3.0f), 4);
				const float scuff = Engine::SmoothStep(0.66f, 0.8f, Noise(glm::vec3(d.x * 9.0f + d.y * 4.0f, d.y * 60.0f, d.z * 11.0f))) * Engine::SmoothStep(0.42f, 0.62f, blotch);
				color = glm::mix(color, glm::mix(color, glm::vec3(0.42f, 0.4f, 0.37f), 0.65f), scuff);
				const float padded = Engine::SmoothStep(0.0f, 0.07f, panel.Edge);
				const float dirt = std::clamp((1.0f - padded) * 0.6f + Engine::SmoothStep(0.5f, 0.85f, blotch) * 0.3f, 0.0f, 1.0f);
				color = glm::mix(color, color * glm::vec3(0.42f, 0.37f, 0.31f), dirt);
				color = glm::mix(color, glm::vec3(0.03f), seam);
				rough = std::clamp(rough + 0.22f * scuff + 0.2f * dirt + 0.15f * seam, 0.0f, 1.0f);

				glm::vec3 t = Way(face, u + 0.01f, v) - Way(face, u - 0.01f, v);
				t = glm::normalize(t - d * glm::dot(t, d));
				const glm::vec3 b = glm::cross(d, t);
				constexpr float E = 0.0035f;
				const float du = (HighAt(glm::normalize(d + t * E)) - HighAt(glm::normalize(d - t * E))) / (2.0f * E);
				const float dv = (HighAt(glm::normalize(d + b * E)) - HighAt(glm::normalize(d - b * E))) / (2.0f * E);
				const glm::vec3 n = glm::normalize(glm::vec3(-du, -dv, 1.0f)) * 0.5f + glm::vec3(0.5f);

				// Hot, it shines out of the seams first, then through the leather like coals.
				const float coals = Engine::SmoothStep(0.35f, 0.75f, Cloud(d * 5.0f + glm::vec3(11.0f), 4));
				const float shine = std::max(1.0f - Engine::SmoothStep(0.006f, 0.03f, panel.Edge), 0.09f + 0.34f * coals * coals + 0.25f * (1.0f - Engine::SmoothStep(0.02f, 0.13f, panel.Edge)));
				const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(ball.Width) + static_cast<std::size_t>(x)) * 4;

				for (int c = 0; c < 3; ++c)
				{
					ball.Color[i + static_cast<std::size_t>(c)] = Byte(color[c]);
					ball.Normal[i + static_cast<std::size_t>(c)] = Byte(n[c]);
					ball.Glow[i + static_cast<std::size_t>(c)] = Byte(shine);
				}

				ball.Surface[i] = Byte(0.45f + 0.55f * padded);
				ball.Surface[i + 1] = Byte(rough);
				ball.Surface[i + 2] = 0;
			}
		};

		if (share)
		{
			constexpr int Rows = 32;
			share(ball.Height / Rows,
				[&](int k)
				{
					for (int y = k * Rows; y < (k + 1) * Rows; ++y)
					{
						row(y);
					}
				});
		}
		else
		{
			for (int y = 0; y < ball.Height; ++y)
			{
				row(y);
			}
		}

		return ball;
	}

} // namespace SuperStrikers::Art
