#include "Game/Portals/PortalParts.h"

#include "Engine/Math/Noise.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/SurfaceMaps.h"
#include "Game/SandboxContent.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Game
{

	namespace
	{

		// A world-sized box around its own centre, textured by where it stands so neighbours
		// line up (one tile is 2 m).
		Engine::ProceduralMeshes::MeshData MakePartMesh(const Part& part)
		{
			const glm::vec3 half = (part.Max - part.Min) * 0.5f;
			const glm::vec3 centre = (part.Max + part.Min) * 0.5f;
			auto mesh = Engine::ProceduralMeshes::MakeBox({ half.x, half.y, half.z });

			for (auto& vertex : mesh.Vertices)
			{
				const glm::vec3 p = centre + glm::vec3(vertex.Position[0], vertex.Position[1], vertex.Position[2]);
				const glm::vec3 n = glm::abs(glm::vec3(vertex.Normal[0], vertex.Normal[1], vertex.Normal[2]));
				const glm::vec2 uv = n.y > 0.5f ? glm::vec2(p.x, p.z) : n.x > 0.5f ? glm::vec2(p.z, -p.y) : glm::vec2(p.x, -p.y);
				vertex.TexCoord0 = { uv.x * 0.5f, uv.y * 0.5f };
			}

			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return mesh;
		}

		// The same place, moved by whole tiles. A turned part has its tiles from its own middle.
		Part MoveToOrigin(const Part& part)
		{
			if (part.IsTurned())
			{
				const glm::vec3 half = (part.Max - part.Min) * 0.5f;
				return { part.Kind, -half, half };
			}

			const glm::vec3 shift = glm::floor((part.Min + part.Max) * 0.25f) * 2.0f;
			return { part.Kind, part.Min - shift, part.Max - shift };
		}

		using Texel = Engine::SurfaceTexel;
		using Engine::HashUnit;
		using Engine::TileNoise;

		// How far inside a pane this is, in tiles: its corners are round.
		float PaneEdge(float x, float y, float width, float height, float corner)
		{
			const glm::vec2 half(width * 0.5f, height * 0.5f);
			const glm::vec2 q = glm::abs(glm::vec2(x, y) - half) - half + corner;
			return corner - glm::length(glm::max(q, glm::vec2(0.0f))) - std::min(std::max(q.x, q.y), 0.0f);
		}

		// Smooth white 2 m panes with bevelled edges and a thin gap around them.
		Texel Ceramic(float u, float v)
		{
			const float edge = PaneEdge(u, v, 1.0f, 1.0f, 0.035f);
			const float pane = glm::smoothstep(0.003f, 0.007f, edge);
			const float bevel = glm::smoothstep(0.004f, 0.02f, edge);
			const float grain = TileNoise(u, v, 64) * 0.5f + TileNoise(u, v, 8) * 0.5f;
			return { pane * 0.25f + bevel * 0.9f, glm::mix(0.28f, 0.95f + 0.05f * grain, pane),
				glm::mix(0.8f, 0.2f + 0.08f * grain, pane) };
		}

		// Matte 1 m composite panes: a fine weave, a shallow frame and a fastener in each corner.
		Texel Stone(float u, float v)
		{
			const float x = glm::fract(u * 2.0f);
			const float y = glm::fract(v * 2.0f);
			const float edge = PaneEdge(x, y, 1.0f, 1.0f, 0.05f);
			const float pane = glm::smoothstep(0.006f, 0.014f, edge);
			const float bevel = glm::smoothstep(0.008f, 0.03f, edge);
			const float frame = glm::smoothstep(0.1f, 0.115f, edge);
			const glm::vec2 corner(std::min(x, 1.0f - x) - 0.06f, std::min(y, 1.0f - y) - 0.06f);
			const float fastener = 1.0f - glm::smoothstep(0.014f, 0.02f, glm::length(corner));
			const float weave = TileNoise(u, v, 128) * 0.6f + TileNoise(u, v, 12) * 0.4f;
			const float tint = 0.94f + 0.06f * HashUnit(int(u * 2.0f) + 5, int(v * 2.0f) + 9);
			const float shade = glm::mix(0.38f, (0.84f + 0.12f * weave) * tint, pane) * glm::mix(1.0f, 0.94f, frame);
			return { pane * 0.3f + bevel * 0.7f - frame * 0.3f - fastener * 0.5f + weave * 0.03f, shade * (1.0f - 0.45f * fastener),
				glm::mix(0.85f, 0.52f + 0.14f * weave, pane) };
		}

		// Aluminium sheets, two to a tile.
		Texel Brushed(float u, float v)
		{
			const float edge = PaneEdge(glm::fract(u * 2.0f), v, 1.0f, 1.0f, 0.02f);
			const float seam = glm::smoothstep(0.003f, 0.01f, edge);
			const float lines = HashUnit(7, int(v * 256.0f)) * 0.7f + TileNoise(u, v, 12) * 0.3f;
			return { seam * 0.6f + lines * 0.012f, glm::mix(0.5f, 0.88f + 0.12f * lines, seam), 0.3f + 0.14f * lines };
		}

		// How much of a patch is left there: 0 and less is nothing. It hangs down in tongues, and
		// goes on in the patch beside it.
		float CoverAt(float u, float v, int tongues)
		{
			const float cloud = TileNoise(u, v, 5) * 0.5f + TileNoise(u, v, 13) * 0.32f + TileNoise(u, v, 37) * 0.18f;
			const float tongue = TileNoise(u, 0.37f, tongues) * 0.65f + TileNoise(u, 0.61f, tongues * 3) * 0.35f;
			const float side = glm::smoothstep(-0.12f, 0.04f, std::min(u, 1.0f - u));
			return 0.62f * side + 0.75f * (cloud - 0.5f) + 0.75f * tongue - 1.15f * v - 0.3f;
		}

		// Needles of ice around a point in each cell: six arms with branches, as frost grows on
		// glass. 0 outside of them, 1 in their middle.
		float Needles(float u, float v, int cells)
		{
			const int ix = int(std::floor(u * float(cells)));
			const int iy = int(std::floor(v * float(cells)));
			float best = 0.0f;

			for (int y = iy - 1; y <= iy + 1; ++y)
			{
				for (int x = ix - 1; x <= ix + 1; ++x)
				{
					const int wrapped = (x + cells) % cells; // It goes on in the patch beside it.
					const auto roll = [&](int which)
					{
						return HashUnit(wrapped + cells * 17 + which * 131, y + which * 57);
					};
					const glm::vec2 offset(u * float(cells) - (float(x) + roll(1)), v * float(cells) - (float(y) + roll(2)));
					const float sector = glm::pi<float>() / 3.0f;
					const float around = std::atan2(offset.y, offset.x) + roll(3) * sector;
					const float angle = around - sector * std::round(around / sector);
					const float distance = glm::length(offset);
					const float along = distance * std::cos(angle);
					const float aside = std::abs(distance * std::sin(angle));
					const float length = 0.65f + 0.35f * roll(4);

					if (along >= length)
					{
						continue;
					}

					// Branches leave each arm at 60 degrees, and are shorter toward its tip.
					const float tip = 1.0f - along / length;
					const float arm = 1.0f - aside / (0.03f + 0.05f * tip);
					const float step = along - aside * 0.577f;
					const float branch = std::abs(step - 0.14f * std::round(step / 0.14f)) * 0.866f;
					const float reach = 0.34f * std::max(1.0f - step / length, 0.0f);
					const float twig = aside < reach ? 1.0f - branch / (0.014f + 0.026f * (1.0f - aside / std::max(reach, 1.0e-3f))) : 0.0f;
					best = std::max({ best, arm, 0.85f * twig });
				}
			}

			return std::clamp(best, 0.0f, 1.0f);
		}

		// Ice that crept down a wall: solid where it is thick, then a thin white film with sharp
		// needles in it, and at the end only those, fading out.
		Texel Frost(float u, float v)
		{
			const float cover = CoverAt(u, v, 11);
			const auto ridges = [&](int cells)
			{
				return 1.0f - std::abs(2.0f * TileNoise(u + 0.03f * TileNoise(u, v, 9), v, cells) - 1.0f);
			};
			const float crystals = ridges(28) * 0.55f + ridges(61) * 0.3f + ridges(127) * 0.15f;
			const float thick = glm::smoothstep(0.0f, 0.45f, cover);
			const float needles = std::max(Needles(u, v, 6), 0.8f * Needles(u + 0.37f, v + 0.21f, 11));
			const float solid = glm::smoothstep(0.0f, 0.5f, cover + 0.25f * (crystals - 0.6f));
			// Gone before the patch ends. Its first texels are empty: the last ones blend with them.
			const float grown = glm::smoothstep(-0.55f, 0.1f, cover) * (1.0f - glm::smoothstep(0.65f, 0.95f, v));
			const float starts = glm::smoothstep(0.004f, 0.015f, v);
			const float film = 0.42f * grown * grown * (0.75f + 0.25f * crystals);
			const float ice = glm::smoothstep(0.0f, 0.45f, needles) * glm::smoothstep(0.0f, 0.5f, grown);
			const float shown = std::max({ 0.97f * solid, film, film + (0.9f - film) * ice });
			return { 5.0f * thick + 3.2f * crystals * 0.6f * solid + 1.6f * needles * (1.0f - solid),
				glm::mix(0.92f + 0.08f * needles, 0.72f + 0.28f * crystals, solid),
				glm::mix(0.22f, 0.16f + 0.12f * (1.0f - crystals), solid), shown * starts };
		}

		// Layers of pointed leaves, each with a rib, fewer toward the edge.
		Texel Ivy(float u, float v)
		{
			constexpr int Cells = 30;
			Texel best{ 0.0f, 0.7f, 0.6f, 0.0f }; // Like a leaf, so there is no dark rim around them.
			float highest = -1.0f;

			for (int layer = 0; layer < 2; ++layer)
			{
				const float shift = 0.5f * float(layer);
				const int ix = int(std::floor(u * Cells + shift));
				const int iy = int(std::floor(v * Cells + shift));

				for (int y = iy - 1; y <= iy + 1; ++y)
				{
					for (int x = ix - 1; x <= ix + 1; ++x)
					{
						const int salt = 977 * layer;
						const auto roll = [&](int which)
						{
							// The last ones go on at the other side, in the patch beside it.
							return HashUnit((x + Cells) % Cells + salt + which * 131, y + which * 57);
						};
						const glm::vec2 middle((float(x) - shift + 0.2f + 0.6f * roll(1)) / Cells, (float(y) - shift + 0.2f + 0.6f * roll(2)) / Cells);

						// Whole leaves only, and fewer and smaller ones toward where it ends.
						const float left = CoverAt(glm::fract(middle.x), middle.y, 9) - 0.9f * roll(3) * roll(3) + 0.02f;

						if (middle.y < 0.0f || left < 0.0f)
						{
							continue;
						}

						// They rather hang down.
						const float angle = 1.5708f + 2.2f * (roll(4) - 0.5f);
						const float size = (0.75f + 0.45f * roll(5)) * glm::mix(0.55f, 1.0f, glm::smoothstep(0.0f, 0.35f, left)) / Cells;
						const glm::vec2 offset = (glm::vec2(u, v) - middle) / size;
						const float along = offset.x * std::cos(angle) + offset.y * std::sin(angle);
						const float aside = std::abs(offset.y * std::cos(angle) - offset.x * std::sin(angle));

						if (std::abs(along) >= 1.0f)
						{
							continue;
						}

						const float wide = 0.62f * (1.0f - along * along) * (1.0f - 0.35f * along);
						const float inside = 1.0f - aside / std::max(wide, 1.0e-3f);
						const float height = float(layer) + 0.8f * roll(6) + 0.25f * inside;

						if (inside <= 0.0f || height <= highest)
						{
							continue;
						}

						const float rib = 1.0f - glm::smoothstep(0.0f, 0.07f, aside);
						highest = height;
						best.Height = 7.0f * (height - 0.12f * rib);
						best.Shade = (0.55f + 0.4f * roll(7)) * (0.85f + 0.15f * inside) + 0.1f * rib;
						best.Roughness = 0.5f + 0.2f * roll(8);
						best.Alpha = glm::smoothstep(0.0f, 0.14f, inside);
					}
				}
			}

			return best;
		}

		// Maps that are made in code, by the name they are registered as.
		struct Painting
		{
			const char* Name;
			Texel (*Sample)(float, float);
			std::uint32_t Size;
			bool Cutout;
		};

		constexpr const char* WhitePane = "Facility white pane";
		constexpr const char* BlackPane = "Facility black pane";
		constexpr const char* Aluminium = "Facility aluminium";
		constexpr const char* FrostCover = "Cover frost";
		constexpr const char* IvyCover = "Cover ivy";

		constexpr Painting Paintings[] = {
			{ WhitePane, Ceramic, 512, false },
			{ BlackPane, Stone, 512, false },
			{ Aluminium, Brushed, 512, false },
			{ FrostCover, Frost, 1024, true },
			{ IvyCover, Ivy, 1024, true },
		};

		// Painted here if that was not done while loading.
		std::uint32_t TexturedMaterial(Engine::RenderServices& render, const char* name, const glm::vec3& color, float metallic,
			const std::string& suffix = {}, Engine::MaterialBlend blend = Engine::MaterialBlend::Opaque)
		{
			for (const Painting& painting : Paintings)
			{
				if (std::string_view(painting.Name) == name && !Engine::HasSurfaceMaps(*render.Meshes, name))
				{
					Engine::RegisterSurfaceMaps(
						*render.Meshes, name, Engine::PaintSurfaceMaps(painting.Size, painting.Sample, painting.Cutout));
				}
			}

			Engine::MaterialDesc desc;
			desc.Blend = blend;
			desc.AlphaCutoff = 0.4f;
			desc.Name = name + suffix;
			desc.BaseColor = { color.r, color.g, color.b, 1.0f };
			desc.Metallic = metallic;
			desc.Roughness = 1.0f; // Times the map.
			Engine::UseSurfaceMaps(*render.Meshes, name, desc);
			return render.Materials->GetOrCreate(desc);
		}

	} // namespace

	void LoadPartMaps(Engine::SceneLoader& loader, Engine::RenderServices& render)
	{
		std::vector<std::pair<const char*, std::shared_ptr<Engine::SurfaceMaps>>> painted;

		for (const Painting& painting : Paintings)
		{
			if (Engine::HasSurfaceMaps(*render.Meshes, painting.Name))
			{
				continue;
			}

			const auto maps = std::make_shared<Engine::SurfaceMaps>();
			painted.emplace_back(painting.Name, maps);
			loader.AddTask("Making the materials",
				[painting, maps](const std::atomic<bool>& cancelled)
				{
					*maps = Engine::PaintSurfaceMaps(painting.Size, painting.Sample, painting.Cutout, &cancelled);
				});
		}

		for (const auto& [name, maps] : painted)
		{
			loader.AddCall(
				{},
				[&render, name, maps]
				{
					Engine::RegisterSurfaceMaps(*render.Meshes, name, *maps);
				},
				0.1f);
		}
	}

	std::array<std::uint32_t, PartKindCount> MakePartMaterials(Engine::RenderServices& render)
	{
		auto& library = *render.Materials;
		std::array<std::uint32_t, PartKindCount> materials{};
		materials[std::size_t(PartKind::Ceramic)] = TexturedMaterial(render, WhitePane, glm::vec3(0.85f, 0.865f, 0.875f), 0.0f);
		materials[std::size_t(PartKind::Stone)] = TexturedMaterial(render, BlackPane, glm::vec3(0.022f, 0.024f, 0.028f), 0.0f);
		materials[std::size_t(PartKind::Metal)] = TexturedMaterial(render, Aluminium, glm::vec3(0.66f, 0.69f, 0.73f), 1.0f);
		materials[std::size_t(PartKind::Hazard)] =
			Material(library, "Facility coolant", glm::vec3(0.02f), 0.0f, 0.12f, glm::vec3(0.3f, 0.16f, 1.5f));
		materials[std::size_t(PartKind::Glow)] =
			Material(library, "Facility lamp", glm::vec3(0.02f), 0.0f, 0.5f, glm::vec3(4.6f, 5.0f, 5.4f));
		return materials;
	}

	std::uint32_t MakePaneMaterial(Engine::RenderServices& render, PartKind kind, const glm::vec3& color)
	{
		const std::string suffix = std::format(" {:.3f} {:.3f} {:.3f}", color.r, color.g, color.b);
		return TexturedMaterial(render, kind == PartKind::Ceramic ? WhitePane : BlackPane, color, 0.0f, suffix);
	}

	std::uint32_t MakeCoverMaterial(Engine::RenderServices& render, CoverKind kind)
	{
		return kind == CoverKind::Frost
			? TexturedMaterial(render, FrostCover, glm::vec3(0.6f, 0.78f, 0.9f), 0.0f, {}, Engine::MaterialBlend::Transparent)
			: TexturedMaterial(render, IvyCover, glm::vec3(0.13f, 0.34f, 0.08f), 0.0f, {}, Engine::MaterialBlend::Masked);
	}

	std::string GetPartMeshName(const Part& part)
	{
		const Part moved = MoveToOrigin(part);
		const glm::vec3 centre = (moved.Min + moved.Max) * 0.5f;
		const glm::vec3 half = (moved.Max - moved.Min) * 0.5f;
		return std::format(
			"PortalPart/{:.3f},{:.3f},{:.3f}/{:.3f},{:.3f},{:.3f}", half.x, half.y, half.z, centre.x, centre.y, centre.z);
	}

	Engine::MeshLibrary::MeshHandle GetPartMesh(Engine::RenderServices& render, const Part& part)
	{
		const std::string name = GetPartMeshName(part);
		const auto mesh = render.Meshes->Find(name);
		return mesh.IsValid() ? mesh : render.Meshes->Register(name, MakePartMesh(MoveToOrigin(part)));
	}

} // namespace Game
