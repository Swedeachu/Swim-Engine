#include "Tools/Bake/Bake.h"

#include "Racing/CourseFile.h"
#include "Racing/Making.h"
#include "Racing/Showreel.h"
#include "Tools/Bake/Generators/CourseMaker.h"

#include <array>
#include <string>

// The loading screen's endless street (Racing/Showreel.h): a tile of road with what stands along it,
// and for each kind of country six pieces of roadside. Its files are its own, since it shows one
// place while another is loaded and a third forgotten.
namespace TakedownRush::Bake
{

	namespace
	{

		using Swim::AssetBaker::Baker;
		using Swim::AssetBaker::ModelBuilder;
		using namespace ReelStreet;

		constexpr std::uint32_t Seed = 9001u;

		std::string Material(const std::string& name) { return "Materials/Reel/" + name + ".swimmat"; }

		// A house for the right-hand side of the street: the front (facing -X, the road) at x = 0, one
		// tile long, made of whole facade cells so the atlas never repeats across a quadrant's edge.
		UvMesh MakeHouse(int style, int storeys)
		{
			const glm::vec2 o = FacadeOrigin(style);
			const glm::vec2 q = FacadeSpan();
			UvMesh m;
			const float depth = 18.0f;
			const float h = FacadeTileHeight * 0.5f; // Half a module: four floors.
			const float w = FacadeTileWidth;
			const float z0 = -TileLength * 0.5f;

			for (int f = 0; f < storeys; ++f)
			{
				const float y0 = static_cast<float>(f) * h;
				const float y1 = y0 + h;
				const glm::vec2 lo = o + glm::vec2(0.0f, f % 2 == 0 ? q.y * 0.5f : 0.0f);
				const glm::vec2 size(q.x, q.y * 0.5f);
				m.Quad({ 0, y0, -z0 }, { 0, y0, z0 }, { 0, y1, z0 }, { 0, y1, -z0 }, lo + glm::vec2(0, size.y), lo + size, lo + glm::vec2(size.x, 0), lo, glm::vec3(-1, 0, 0));

				// The ends (seen past a shorter neighbour).
				for (const float z : { z0, -z0 })
				{
					const glm::vec3 out(0, 0, z < 0.0f ? -1.0f : 1.0f);
					const float part = depth / w;
					m.Quad({ 0, y0, z }, { depth, y0, z }, { depth, y1, z }, { 0, y1, z }, lo + glm::vec2(0, size.y), lo + glm::vec2(size.x * part, size.y), lo + glm::vec2(size.x * part, 0), lo, out);
				}
			}

			const float top = static_cast<float>(storeys) * h;
			const glm::vec2 roof = o + glm::vec2(0.0005f, 0.0005f); // A dark sliver of the quadrant.
			m.Quad({ 0, top, z0 }, { 0, top, -z0 }, { depth, top, -z0 }, { depth, top, z0 }, roof, roof + glm::vec2(0.0005f, 0), roof + glm::vec2(0.0005f, 0.0005f), roof + glm::vec2(0, 0.0005f),
				glm::vec3(0, 1, 0));
			return m;
		}

		void MakeStreet(ModelBuilder& model)
		{
			model.SetCompressed(true);
			const glm::mat3 I(1.0f);
			const glm::vec3 up(0, 1, 0);
			const std::uint32_t steel = model.AddMaterial(Material("Steel"));
			const auto add = [&](const std::string& name, const UvMesh& mesh, std::uint32_t material)
			{
				const std::uint32_t made = model.AddMesh(name, Weld(mesh.ToMeshData()), material);
				model.AddNode(name, made);
				return made;
			};
			const float half = TileLength * 0.5f;
			UvMesh road;
			road.Quad({ -RoadHalf, 0.0f, half }, { RoadHalf, 0.0f, half }, { RoadHalf, 0.0f, -half }, { -RoadHalf, 0.0f, -half }, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 }, up);
			add("Road", road, model.AddMaterial(Material("Road")));
			UvMesh ground;
			ground.Quad({ -260.0f, -0.04f, half }, { 260.0f, -0.04f, half }, { 260.0f, -0.04f, -half }, { -260.0f, -0.04f, -half }, { 0, 1 }, { 40, 1 }, { 40, 0 }, { 0, 0 }, up);
			add("Ground", ground, model.AddMaterial(Material("Ground")));
			UvMesh kerb;
			kerb.Box({ 0.0f, 0.08f, 0.0f }, { KerbWidth * 0.5f, 0.08f, half }, I, 4.0f);
			add("Kerb", kerb, model.AddMaterial(Material("Kerb")));

			// For the right-hand kerb: the arm reaches out over the road (-X).
			UvMesh lamp;
			lamp.Box({ 0.0f, 4.5f, 0.0f }, { 0.12f, 4.5f, 0.12f }, I, 1.0f);
			lamp.Box({ -1.4f, 8.9f, 0.0f }, { 1.45f, 0.08f, 0.08f }, I, 1.0f);
			add("Lamp", lamp, steel);
			UvMesh head;
			head.Box({ -2.55f, 8.78f, 0.0f }, { 0.5f, 0.09f, 0.22f }, I, 1.0f);
			add("Lamp Head", head, model.AddMaterial(Material("Lamp")));

			UvMesh frame;
			UvMesh sign;

			for (const float side : { -1.0f, 1.0f })
			{
				frame.Box({ side * (RoadHalf + 1.6f), 3.7f, 0.0f }, { 0.25f, 3.7f, 0.25f }, I, 1.0f);
				sign.Box({ side * 3.4f, 6.1f, 0.35f }, { 2.7f, 1.05f, 0.1f }, I, 1.0f);
			}

			frame.Box({ 0.0f, 7.3f, 0.0f }, { RoadHalf + 1.9f, 0.32f, 0.32f }, I, 1.0f);
			model.AddPart(add("Gantry", frame, steel), Weld(sign.ToMeshData()), model.AddMaterial(Material("Sign")));

			const std::uint32_t facade = model.AddMaterial(Material("Facade"));

			for (int style = 0; style < HouseStyles; ++style)
			{
				for (int storeys = 1; storeys <= MostStoreys; ++storeys)
				{
					add(HouseName(style, storeys), MakeHouse(style, storeys), facade);
				}
			}
		}

		void MakeRoadsides(ModelBuilder& model, const TrackTheme& theme, const std::string& place)
		{
			model.SetCompressed(true);
			const std::array materials{ model.AddMaterial(Material(theme.Night ? "Facade Night" : "Facade")), model.AddMaterial(Material(place + " Rock")), model.AddMaterial(Material(place + " Foliage")),
				model.AddMaterial(Material(place + " Props")) };

			for (int k = 0; k < RoadsideVariants; ++k)
			{
				std::array<UvMesh, 3> textured; // Facade, rock, leaves.
				FlatMesh flat;
				UvMesh unused;
				PropSink sink;
				sink.Flat = [&](const glm::vec3&) -> FlatMesh& { return flat; };
				sink.Facade = [&](const glm::vec3&) -> UvMesh& { return textured[0]; };
				sink.Rock = [&](const glm::vec3&) -> UvMesh& { return textured[1]; };
				sink.Leaf = [&](const glm::vec3&) -> UvMesh& { return textured[2]; };
				sink.Sign = sink.Crowd = sink.Screen = [&](const glm::vec3&) -> UvMesh& { return unused; };
				sink.Move = [](SceneryMover&&) {};
				sink.Burst = [](const SceneryBurst&) {};
				sink.Light = [](const glm::vec3&, const glm::vec3&, float, float) { return false; };
				sink.Ground = [](float, float) { return 0.0f; };
				sink.Clear = [](const glm::vec3&, float) { return true; };
				BuildRoadside(theme.Kind, k, sink);
				flat.SmoothNormals(38.0f);
				const std::string name = "Roadside " + std::to_string(k + 1);
				std::uint32_t mesh = Swim::AssetBaker::None;
				const auto add = [&](const Engine::ProceduralMeshes::MeshData& part, std::uint32_t material)
				{
					if (mesh == Swim::AssetBaker::None)
					{
						mesh = model.AddMesh(name, Weld(part), material);
					}
					else
					{
						model.AddPart(mesh, Weld(part), material);
					}
				};

				for (std::size_t m = 0; m < textured.size(); ++m)
				{
					if (!textured[m].Empty())
					{
						add(textured[m].ToMeshData(), materials[m]);
					}
				}

				if (flat.TriangleCount() > 0)
				{
					add(flat.ToMeshData(2.4f), materials.back());
				}

				if (mesh != Swim::AssetBaker::None)
				{
					model.AddNode(name, mesh);
				}
			}
		}

		void AddCountry(Baker& baker, const TrackTheme& theme)
		{
			const std::string place = GetCountry(theme.Kind);
			const std::string textures = "Textures/Reel/" + place + " ";
			const ThemeGround ground = GroundFor(theme);
			const auto land = [](float tile)
			{
				Engine::MaterialAsset material;
				material.Kind = tile > 0.0f ? Engine::MaterialKind::Land : Engine::MaterialKind::Standard;
				material.LandTile = tile > 0.0f ? tile : material.LandTile;
				return material;
			};
			AddSurface(
				baker, "Reel/" + place + " Land", HasNormal | HasSurface,
				[=]
				{
					SurfaceImages out;
					out.Color = MakeGroundTexture(theme.Kind == Scenery::Alpine ? GroundKind::Snow : ground.Primary, ground.Tint, theme.Seed + 11u);
					out.Surface = MakeSurfaceFromColor(out.Color, 0.88f, 0.25f, false, theme.Seed + 12u);
					out.Normal = MakeNormalFromColor(out.Color, 2.0f);
					return out;
				},
				land(ground.Tile));
			AddSurface(baker, "Reel/" + place + " Rock", HasNormal | HasSurface, [theme] { return PaintRock(theme.Kind == Scenery::Canyon, theme.Seed); });
			AddPalette(baker, textures + "Props ", [theme] { return MakeEnvPalette(theme); });
			Engine::MaterialAsset props = PaletteMaterial(textures + "Props ", theme.Night ? 6.0f : 3.0f);
			props.Rain = Engine::MaterialRain::World;
			AddMaterial(baker, Material(place + " Props"), props);
			baker.AddPicture(textures + "Foliage.png", [theme] { return ToImage(MakeFoliageAtlas(theme, theme.Seed + 90u)); });
			Engine::MaterialAsset leaves;
			leaves.BaseColor = glm::vec4(1.0f);
			leaves.BaseColorTexture.Path = textures + "Foliage.png";
			leaves.Surface = Engine::MaterialSurface::CutOut;
			leaves.AlphaCutoff = 0.32f;
			leaves.Roughness = 0.72f;
			leaves.DoubleSided = true;
			AddMaterial(baker, Material(place + " Foliage"), leaves);
			baker.AddModelFolder(GetCountryFile(theme.Kind), [theme, place](ModelBuilder& model) { MakeRoadsides(model, theme, place); });
		}

	} // namespace

	void AddReel(Baker& baker)
	{
		AddSurface(baker, "Reel/Road", HasSurface,
			[]
			{
				const glm::vec3 white(0.88f, 0.87f, 0.82f);
				const glm::vec3 yellow(0.95f, 0.72f, 0.12f);
				const float width = 2.0f * RoadHalf;
				std::vector<RoadLine> lines;
				lines.push_back({ 0.5f, 0.32f / width, yellow, false, true });

				for (const float side : { -1.0f, 1.0f })
				{
					lines.push_back({ 0.5f + side * LaneWidth / width, 0.14f / width, white, true, false });
					lines.push_back({ 0.5f + side * (RoadHalf - 0.3f) / width, 0.15f / width, white, false, false });
				}

				SurfaceImages out;
				out.Color = MakeRoadTexture(lines, glm::vec3(0.25f, 0.25f, 0.255f), 0.7f, Seed, width, TileLength);
				out.Surface = MakeRoadSurface(out.Color, 0.0f, Seed + 3u);
				return out;
			});
		AddSurface(baker, "Reel/Kerb", HasSurface,
			[]
			{
				SurfaceImages out;
				out.Color = MakeGroundTexture(GroundKind::Pavement, glm::vec3(0.85f, 0.83f, 0.8f), Seed + 20u);
				out.Surface = MakeSurfaceFromColor(out.Color, 0.75f, 0.35f, false, Seed + 21u);
				return out;
			});
		Engine::MaterialAsset walls;
		walls.Metallic = 1.0f;
		walls.Emissive = glm::vec3(1.0f);
		walls.EmissiveStrength = 3.0f;
		AddSurface(
			baker, "Reel/Facade Night", HasNormal | HasSurface | HasGlow,
			[]
			{
				FacadeImages facade = MakeFacades(glm::vec3(0.88f, 0.8f, 0.66f), 0.42f, Seed + 30u);
				return SurfaceImages{ std::move(facade.Color), std::move(facade.Normal), std::move(facade.Surface), std::move(facade.Emissive) };
			},
			walls);
		// By day the same walls, unlit.
		walls.Emissive = glm::vec3(0.0f);
		walls.EmissiveStrength = 1.0f;
		AddMaterial(baker, Material("Facade"), WithPictures(walls, "Reel/Facade Night", HasNormal | HasSurface));
		AddMaterial(baker, Material("Steel"), Plain({ 0.32f, 0.33f, 0.34f }, 0.8f, 0.45f));
		AddMaterial(baker, Material("Lamp"), Plain(glm::vec3(0.2f), 0.0f, 0.5f, { 9.0f, 7.0f, 4.2f }));
		AddMaterial(baker, Material("Sign"), Plain({ 0.05f, 0.32f, 0.16f }, 0.0f, 0.55f));
		AddMaterial(baker, Material("Ground"), Plain({ 0.18f, 0.17f, 0.15f }, 0.0f, 0.95f)); // The place's own Land takes over (Showreel.cpp).
		baker.AddModelFolder(StreetFile, MakeStreet);

		for (int k = 0; k < TrackCount; ++k)
		{
			if (const TrackTheme& theme = GetTrackTheme(k); IsStreet(theme.Kind))
			{
				AddMaterial(baker, Material(std::string(GetCountry(theme.Kind)) + " Land"), Plain(theme.Ground * 0.6f, 0.0f, 0.95f));
			}
			else
			{
				AddCountry(baker, theme);
			}
		}
	}

} // namespace TakedownRush::Bake
