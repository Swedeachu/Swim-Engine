#include "Tools/Bake/Kit.h"

#include "Sim/Teams.h"

#include <cmath>

namespace SuperStrikers::Grounds
{

	// Every screen's glass by its view, and the grid over it.
	void BuildScreens(Ground& plan)
	{
		for (const ScreenSpot& s : plan.Screens)
		{
			UvMesh& glass = plan.Uvs["Screen" + std::to_string(s.View)];
			UvMesh& grid = plan.Uvs[s.Tube ? "GridTube" : "GridLed"];
			const glm::vec3 out = glm::normalize(glm::cross(s.Right, s.Up));
			const int cuts = s.Tube ? 6 : 1;
			const float bulge = s.Tube ? 0.045f * s.HalfWidth + 0.01f : 0.0f;
			// A picture is 16:9; a tube 4:3 or so shows the middle of it.
			const float aspect = s.HalfWidth / s.HalfHeight;
			const float shown = std::min(aspect * 9.0f / 16.0f, 1.0f);
			// Lamps 6.4 cm apart on the walls; a tube has 120 lines.
			const glm::vec2 lines = s.Tube ? glm::vec2(26.0f * aspect, 30.0f) : glm::vec2(s.HalfWidth, s.HalfHeight) * 2.0f / std::max(s.HalfWidth * 2.0f / 384.0f, 0.04f) / 4.0f;
			const auto vertex = [&](int i, int k, float lift, const glm::vec2& scale, const glm::vec2& shift)
			{
				const glm::vec2 t(static_cast<float>(i) / static_cast<float>(cuts) * 2.0f - 1.0f, static_cast<float>(k) / static_cast<float>(cuts) * 2.0f - 1.0f);
				const glm::vec3 p = s.Centre + s.Right * (t.x * s.HalfWidth) + s.Up * (t.y * s.HalfHeight) + out * (bulge * (1.0f - 0.5f * glm::dot(t, t)) + lift);
				const glm::vec3 n = glm::normalize(out + (s.Right * t.x * bulge / s.HalfWidth + s.Up * t.y * bulge / s.HalfHeight));
				return UvMesh::Vertex{ p, n, glm::vec2(0.5f + 0.5f * t.x, 0.5f - 0.5f * t.y) * scale + shift };
			};

			for (int i = 0; i < cuts; ++i)
			{
				for (int k = 0; k < cuts; ++k)
				{
					const glm::vec2 crop(shown, 1.0f);
					const glm::vec2 from((1.0f - shown) * 0.5f, 0.0f);
					glass.QuadSmooth(vertex(i, k, 0.0f, crop, from), vertex(i + 1, k, 0.0f, crop, from), vertex(i + 1, k + 1, 0.0f, crop, from), vertex(i, k + 1, 0.0f, crop, from));
					const float lift = s.Tube ? 0.004f : 0.02f;
					grid.QuadSmooth(vertex(i, k, lift, lines, {}), vertex(i + 1, k, lift, lines, {}), vertex(i + 1, k + 1, lift, lines, {}), vertex(i, k + 1, lift, lines, {}));
				}
			}
		}
	}

	// What lies over a screen's picture: the black between its lamps.
	PreparedMaterial PaintGrid(const std::string& name, bool tube)
	{
		constexpr int S = 128;
		TextureImage color(S, S);

		for (int y = 0; y < S; ++y)
		{
			for (int x = 0; x < S; ++x)
			{
				float cover = 0.0f;

				if (tube)
				{
					// Scan lines, and the stripes of the mask across them.
					const float line = 0.5f + 0.5f * std::cos((static_cast<float>(y) + 0.5f) / 32.0f * 2.0f * Pi);
					const float stripe = 0.5f + 0.5f * std::cos((static_cast<float>(x) + 0.5f) / (S / 6.0f) * 2.0f * Pi);
					cover = 0.5f * line * line + 0.2f * stripe;
				}
				else
				{
					const glm::vec2 p(glm::fract((static_cast<float>(x) + 0.5f) / 32.0f) - 0.5f, glm::fract((static_cast<float>(y) + 0.5f) / 32.0f) - 0.5f);
					cover = 0.8f * glm::smoothstep(0.3f, 0.46f, glm::length(p));
				}

				color.Set(x, y, glm::vec3(0.015f), cover);
			}
		}

		MaterialSpec spec;
		spec.Name = name;
		spec.Color = &color;
		spec.Roughness = 0.35f;
		PreparedMaterial made = Engine::Procedural::PrepareMaterial(spec);
		made.Desc.Blend = Engine::MaterialBlend::Transparent;
		made.Desc.Unlit = true; // Or the floodlights would glint on the black.
		made.Desc.Rain = Engine::SurfaceRain::None;
		return made;
	}

	// Shown until there is a picture: bars, and a card with the ground's name.
	PreparedMaterial PaintTestCard(const std::string& name, int stadium)
	{
		Picture card(640, 360, glm::vec3(0.1f));
		constexpr glm::vec3 bars[] = { { 0.75f, 0.75f, 0.75f }, { 0.75f, 0.75f, 0.1f }, { 0.1f, 0.75f, 0.75f }, { 0.1f, 0.75f, 0.1f }, { 0.75f, 0.1f, 0.75f }, { 0.75f, 0.1f, 0.1f }, { 0.1f, 0.1f, 0.75f } };

		for (int k = 0; k < 7; ++k)
		{
			card.Rect(static_cast<float>(k) * 640.0f / 7.0f, 0, 640.0f / 7.0f + 1.0f, 270, bars[k]);
		}

		card.Rect(100, 120, 440, 90, glm::vec3(0.02f));
		card.Text(GetStadium(stadium).Name, { 320, 165 }, 48, 410, Type::Poster, glm::vec3(0.95f));
		const TextureImage image = card.ToImage();
		MaterialSpec spec;
		spec.Name = name;
		spec.Color = &image;
		spec.Emissive = &image;
		spec.EmissiveFactor = glm::vec3(1.0f);
		PreparedMaterial made = Engine::Procedural::PrepareMaterial(spec);
		made.Desc.Unlit = true;
		return made;
	}

} // namespace SuperStrikers::Grounds
