#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Kit.h"
#include "Tools/Bake/Prefab.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"
#include "Engine/Jobs/HelperTasks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <set>

// The grounds outside the boards, each for three sizes of pitch. The builders give lumps of
// triangles by material; here they are cut along the pitch's edges into parts that a match can move
// out or in for a pitch of another size, and written as models.
namespace SuperStrikers::Bake
{

	using namespace Grounds;

	namespace
	{

		using Plan = Grounds::Ground; // Not the scene's component.

		// The parts of a ground a person would move or replace as one.
		enum class Region
		{
			Stands,
			Works, // Cranes, masts, sheds: what throws a shadow and holds nobody.
			Backdrop, // The town, the water, whatever glows: no shadows.
			Screens,
			Snow, // On everything under the open sky, once it falls.
			Cage, // What hangs on the fences of a pitch with walls.
			Count,
		};

		constexpr std::array<const char*, 6> RegionNames{ "Stands", "Works", "Backdrop", "Screens", "Snow", "Cage" };

		Region RegionOf(const Plan& ground, const std::string& key)
		{
			const std::string material = MaterialOf(key);

			if (key.ends_with(":cage"))
			{
				return Region::Cage;
			}

			if (material.starts_with("Screen") || material.starts_with("Grid"))
			{
				return Region::Screens;
			}

			if (material == "SnowTops")
			{
				return Region::Snow;
			}

			if (std::find(ground.NoShadow.begin(), ground.NoShadow.end(), material) != ground.NoShadow.end())
			{
				return Region::Backdrop;
			}

			static const std::set<std::string> stands{ "Planks", "Terrace", "Aisle", "Cast", "Plate" };
			static const std::set<std::string> lumps{ "Props:near", "Props:tiers", "Props:rails", "Props:gallery" };
			return stands.contains(material) || lumps.contains(key) || key.starts_with("Props:scaffold") ? Region::Stands : Region::Works;
		}

		// A corner on its way through the cuts.
		struct Corner
		{
			glm::vec3 Position;
			glm::vec3 Normal;
			glm::vec2 Uv;
		};

		using Loose = std::vector<Corner>; // Three to a triangle.

		// Side 0 of a plane across an axis: what is below it; side 1: above.
		std::array<Loose, 2> Cut(const Loose& mesh, int axis, float at)
		{
			std::array<Loose, 2> out;

			for (std::size_t i = 0; i + 2 < mesh.size(); i += 3)
			{
				std::array<float, 3> d;

				for (std::size_t k = 0; k < 3; ++k)
				{
					d[k] = mesh[i + k].Position[axis] - at;
				}

				constexpr float Near = 1e-4f;

				for (int side = 0; side < 2; ++side)
				{
					const float way = side == 0 ? -1.0f : 1.0f;

					if (std::all_of(d.begin(), d.end(), [&](float v) { return v * way >= -Near; }))
					{
						// One that lies in the plane belongs to one side only.
						if (side == 0 || std::any_of(d.begin(), d.end(), [&](float v) { return v > Near; }))
						{
							out[static_cast<std::size_t>(side)].insert(out[static_cast<std::size_t>(side)].end(), mesh.begin() + static_cast<std::ptrdiff_t>(i), mesh.begin() + static_cast<std::ptrdiff_t>(i + 3));
						}

						continue;
					}

					std::array<Corner, 4> kept;
					std::size_t count = 0;

					for (std::size_t k = 0; k < 3; ++k)
					{
						const std::size_t n = (k + 1) % 3;

						if (d[k] * way >= 0.0f)
						{
							kept[count++] = mesh[i + k];
						}

						if ((d[k] > 0.0f && d[n] < 0.0f) || (d[k] < 0.0f && d[n] > 0.0f))
						{
							const float t = d[k] / (d[k] - d[n]);
							Corner cut{ glm::mix(mesh[i + k].Position, mesh[i + n].Position, t), glm::normalize(glm::mix(mesh[i + k].Normal, mesh[i + n].Normal, t)), glm::mix(mesh[i + k].Uv, mesh[i + n].Uv, t) };
							cut.Position[axis] = at; // Both sides of the cut meet to the bit.
							kept[count++] = cut;
						}
					}

					for (std::size_t k = 2; k < count; ++k)
					{
						auto& to = out[static_cast<std::size_t>(side)];
						to.insert(to.end(), { kept[0], kept[k - 1], kept[k] });
					}
				}
			}

			return out;
		}

		Loose LooseOf(const MeshData& mesh)
		{
			Loose out;
			out.reserve(mesh.Indices.size());

			for (const std::uint32_t index : mesh.Indices)
			{
				const auto& v = mesh.Vertices[index];
				out.push_back({ { v.Position[0], v.Position[1], v.Position[2] }, { v.Normal[0], v.Normal[1], v.Normal[2] }, { v.TexCoord0[0], v.TexCoord0[1] } });
			}

			return out;
		}

		MeshData ToMesh(const Loose& loose)
		{
			MeshData mesh;

			for (std::size_t i = 0; i + 2 < loose.size(); i += 3)
			{
				std::array<std::uint32_t, 3> at;

				for (std::size_t k = 0; k < 3; ++k)
				{
					const Corner& c = loose[i + k];
					at[k] = mesh.AddVertex({ c.Position.x, c.Position.y, c.Position.z }, { c.Normal.x, c.Normal.y, c.Normal.z }, { c.Uv.x, c.Uv.y });
				}

				mesh.AddTriangle(at[0], at[1], at[2]);
			}

			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return Weld(std::move(mesh));
		}

		// The colours of the two clubs are a material each, which a match paints; everything else of a
		// palette stays one mesh.
		std::map<std::string, FlatMesh> ByMaterial(const std::string& material, const FlatMesh& mesh)
		{
			static const std::map<int, std::string> props{ { HomeMain, "HomeMain" }, { HomeSecond, "HomeSecond" }, { HomeAccent, "HomeAccent" }, { AwayMain, "AwayMain" }, { AwaySecond, "AwaySecond" }, { AwayAccent, "AwayAccent" } };
			static const std::map<int, std::string> glows{ { GlowHome, "GlowHome" }, { GlowAway, "GlowAway" } };
			std::map<std::string, FlatMesh> out;
			const auto& v = mesh.Vertices();

			for (std::size_t i = 0; i + 2 < v.size(); i += 3)
			{
				const auto& clubs = material == "Glows" ? glows : props;
				const auto club = material == "Glows" || material == "Props" ? clubs.find(v[i].Swatch) : clubs.end();
				auto& to = out[club == clubs.end() ? material : "Club " + club->second].Vertices();
				to.insert(to.end(), v.begin() + static_cast<std::ptrdiff_t>(i), v.begin() + static_cast<std::ptrdiff_t>(i + 3));
			}

			return out;
		}

		std::string MaterialPath(int stadium, const std::string& key) { return key.starts_with("Club ") ? "Materials/Grounds/Clubs/" + key.substr(5) + ".swimmat" : GetGroundMaterial(stadium, key); }

		// By material: everything of one region.
		std::map<std::string, Loose> Gather(const Plan& ground, Region region)
		{
			std::map<std::string, Loose> out;
			const auto add = [&](const std::string& material, const MeshData& mesh)
			{
				const Loose loose = LooseOf(mesh);
				auto& to = out[material];
				to.insert(to.end(), loose.begin(), loose.end());
			};

			for (const auto& [key, mesh] : ground.Flats)
			{
				if (RegionOf(ground, key) == region)
				{
					for (const auto& [material, part] : ByMaterial(MaterialOf(key), mesh))
					{
						add(material, part.ToMeshData());
					}
				}
			}

			for (const auto& [key, mesh] : ground.Uvs)
			{
				if (RegionOf(ground, key) == region)
				{
					add(MaterialOf(key), mesh.ToMeshData());
				}
			}

			return out;
		}

		constexpr std::array<std::array<const char*, 3>, 3> CellNames{ { { "Far Left", "Far", "Far Right" }, { "Left", "Middle", "Right" }, { "Near Left", "Near", "Near Right" } } };

		// One of the nine cells of a region, as a file.
		struct Cell
		{
			std::string Name;
			Region What = Region::Works;
			int X = 0;
			int Z = 0;
			std::map<std::string, MeshData> Meshes; // By material.
		};

		// What moves, once for all that are alike.
		struct Machine
		{
			std::string File;
			std::string Material;
			FlatMesh Flat;
			UvMesh Uv;
			float Tile = 1.2f;
		};

		struct Baked
		{
			Plan Ground;
			std::vector<Cell> Cells;
			std::vector<Machine> Machines;
			std::vector<std::size_t> MachineOf; // By mover.
		};

		int SideOf(float at, float edge) { return at < -edge ? -1 : at > edge ? 1 : 0; }

		void CutUp(Baked& baked)
		{
			const Plan& ground = baked.Ground;

			for (int r = 0; r < static_cast<int>(Region::Count); ++r)
			{
				std::array<std::array<Cell, 3>, 3> cells; // By z and x.

				for (const auto& [material, mesh] : Gather(ground, static_cast<Region>(r)))
				{
					auto [far, rest] = Cut(mesh, 2, -ground.Z());
					auto [middle, near] = Cut(rest, 2, ground.Z());
					std::size_t z = 0;

					for (const Loose* row : { &far, &middle, &near })
					{
						auto [left, more] = Cut(*row, 0, -ground.X());
						auto [between, right] = Cut(more, 0, ground.X());
						std::size_t x = 0;

						for (const Loose* part : { &left, &between, &right })
						{
							if (!part->empty())
							{
								cells[z][x].Meshes[material] = ToMesh(*part);
							}

							++x;
						}

						++z;
					}
				}

				for (std::size_t z = 0; z < 3; ++z)
				{
					for (std::size_t x = 0; x < 3; ++x)
					{
						Cell& cell = cells[z][x];

						if (!cell.Meshes.empty())
						{
							cell.What = static_cast<Region>(r);
							cell.Name = std::string(RegionNames[static_cast<std::size_t>(r)]) + " " + CellNames[z][x];
							cell.X = static_cast<int>(x) - 1;
							cell.Z = static_cast<int>(z) - 1;
							baked.Cells.push_back(std::move(cell));
						}
					}
				}
			}
		}

		bool Alike(const FlatMesh& a, const FlatMesh& b)
		{
			return std::equal(a.Vertices().begin(), a.Vertices().end(), b.Vertices().begin(), b.Vertices().end(), [](const auto& p, const auto& q) { return p.Position == q.Position && p.Normal == q.Normal && p.Swatch == q.Swatch; });
		}

		bool Alike(const UvMesh& a, const UvMesh& b)
		{
			return std::equal(a.Vertices().begin(), a.Vertices().end(), b.Vertices().begin(), b.Vertices().end(), [](const auto& p, const auto& q) { return p.Position == q.Position && p.Normal == q.Normal && p.Uv == q.Uv; });
		}

		void SortMachines(Baked& baked)
		{
			for (const Mover& mover : baked.Ground.Movers)
			{
				Machine machine{ mover.Name, mover.Material, mover.Flat, mover.Uv };

				if (!mover.Mesh.empty())
				{
					const SharedMesh& shared = baked.Ground.Shared.at(mover.Mesh);
					machine.Flat = shared.Flat;
					machine.Uv = shared.Uv;
					machine.Tile = shared.Tile;
				}

				const auto same = std::find_if(baked.Machines.begin(), baked.Machines.end(), [&](const Machine& known) { return known.Material == machine.Material && Alike(known.Flat, machine.Flat) && Alike(known.Uv, machine.Uv); });
				baked.MachineOf.push_back(static_cast<std::size_t>(same - baked.Machines.begin()));

				if (same == baked.Machines.end())
				{
					const auto named = std::count_if(baked.Machines.begin(), baked.Machines.end(), [&](const Machine& known) { return known.File == machine.File || known.File.starts_with(machine.File + " "); });
					machine.File += named ? " " + std::to_string(named + 1) : "";
					baked.Machines.push_back(std::move(machine));
				}
			}
		}

		std::string FolderOf(int stadium, GroundSize size) { return "Models/Grounds/" + std::string(GetGroundFolder(stadium)) + "/" + std::string(GetSizeName(size)) + "/"; }

		// Cars, bales and containers are the same in every size of the ground.
		std::string StackedFile(int stadium, const Instance& instance) { return "Models/Grounds/" + std::string(GetGroundFolder(stadium)) + "/Stacked/" + instance.Mesh + (instance.Material == "Props" ? "" : " " + instance.Material) + ".glb"; }

		void AddStacked(Swim::AssetBaker::Baker& baker, const Plan& ground, std::set<std::string>& known)
		{
			for (const Instance& instance : ground.Instances)
			{
				const std::string file = StackedFile(ground.Stadium, instance);

				if (known.insert(file).second)
				{
					baker.AddModel(file,
						[stadium = ground.Stadium, instance, shared = ground.Shared.at(instance.Mesh)](Swim::AssetBaker::ModelBuilder& model)
						{
							model.SetCompressed(true);
							model.AddNode(instance.Mesh, AddFlat(model, instance.Mesh, stadium, instance.Material, shared.Flat, shared.Tile));
						});
				}
			}
		}

		void AddModels(Swim::AssetBaker::Baker& baker, const std::shared_ptr<const Baked>& baked, int stadium, GroundSize size)
		{
			for (std::size_t k = 0; k < baked->Cells.size(); ++k)
			{
				baker.AddModel(FolderOf(stadium, size) + baked->Cells[k].Name + ".glb",
					[=](Swim::AssetBaker::ModelBuilder& model)
					{
						model.SetCompressed(true);

						for (const auto& [material, mesh] : baked->Cells[k].Meshes)
						{
							model.AddNode(material, model.AddMesh(material, mesh, model.AddMaterial(MaterialPath(stadium, material))));
						}
					});
			}

			for (std::size_t k = 0; k < baked->Machines.size(); ++k)
			{
				baker.AddModel(FolderOf(stadium, size) + baked->Machines[k].File + ".glb",
					[=](Swim::AssetBaker::ModelBuilder& model)
					{
						const Machine& machine = baked->Machines[k];
						model.SetCompressed(true);
						model.AddNode(machine.File, machine.Uv.Empty() ? AddFlat(model, machine.File, stadium, machine.Material, machine.Flat, machine.Tile) : model.AddMesh(machine.File, Weld(machine.Uv.ToMeshData()), model.AddMaterial(MaterialPath(stadium, machine.Material))));
					});
			}
		}

		// --- The prefab -------------------------------------------------------------------------

		glm::quat Aim(const glm::vec3& direction)
		{
			const glm::vec3 d = glm::normalize(direction);
			return glm::quatLookAt(d, std::abs(d.y) > 0.98f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0));
		}

		void AddLamp(PrefabWriter& prefab, std::uint64_t parent, const Lamp& lamp)
		{
			const bool spot = glm::length(lamp.Direction) > 0.1f;
			const std::uint64_t id = prefab.Add(parent, "Lamp", Engine::Transform(lamp.Position, glm::vec3(1.0f), spot ? Aim(lamp.Direction) : glm::quat(1, 0, 0, 0)));
			Engine::Light light;
			light.Kind = spot ? Engine::LightKind::Spot : Engine::LightKind::Point;
			light.Color = lamp.Color;
			light.Intensity = lamp.Intensity;
			light.Range = lamp.Range;
			light.OuterCone = lamp.Cone;
			light.InnerCone = lamp.Cone * 0.55f;
			light.CastShadows = lamp.Shadows;
			prefab.Put(id, "Light", light);

			if (lamp.NightOnly || lamp.Screen || lamp.Flicker > 0.0f || lamp.Club >= 0 || lamp.Caged)
			{
				prefab.Put(id, "Ground Lamp", GroundLamp{ lamp.Flicker, lamp.Screen, lamp.NightOnly, lamp.Club, lamp.Caged });
			}
		}

		std::vector<std::byte> WritePrefab(const Baked& baked, int stadium, GroundSize size)
		{
			const Plan& ground = baked.Ground;
			const std::string folder = FolderOf(stadium, size);
			PrefabWriter prefab;
			const std::uint64_t root = prefab.Add(0, "Ground");
			prefab.Put(root, "Ground Frame", GroundFrame{ ground.P.HalfLength, ground.P.HalfWidth });
			const std::uint64_t parts = prefab.Add(root, "Parts");

			for (const Cell& cell : baked.Cells)
			{
				Foot foot;

				for (const auto& [material, mesh] : cell.Meshes)
				{
					foot.Add(mesh.Vertices);
				}

				const std::uint64_t id = prefab.Add(parts, cell.Name, Engine::Transform(foot.Get(), glm::vec3(1.0f)));
				prefab.Put(id, "Model", Engine::ModelShape{ .File = { folder + cell.Name + ".glb" }, .CastShadows = cell.What == Region::Stands || cell.What == Region::Works, .Fixed = true });
				prefab.Put(id, "Ground Piece", GroundPiece{ cell.X, cell.Z, cell.What == Region::Cage });
			}

			const std::uint64_t stacked = prefab.Add(root, "Stacked");

			for (const Instance& instance : ground.Instances)
			{
				const glm::mat4& where = instance.Where;
				const glm::vec3 scale(glm::length(glm::vec3(where[0])), glm::length(glm::vec3(where[1])), glm::length(glm::vec3(where[2])));
				const glm::mat3 turn(glm::vec3(where[0]) / scale.x, glm::vec3(where[1]) / scale.y, glm::vec3(where[2]) / scale.z);
				Foot foot;
				foot.Add(ground.Shared.at(instance.Mesh).Flat.Vertices());
				const std::uint64_t id = prefab.Add(stacked, instance.Mesh, Engine::Transform(glm::vec3(where * glm::vec4(foot.Get(), 1.0f)), scale, glm::quat_cast(turn)));
				prefab.Put(id, "Model", Engine::ModelShape{ .File = { StackedFile(stadium, instance) }, .CastShadows = instance.Shadows, .Fixed = true });
			}

			const std::uint64_t machines = prefab.Add(root, "Machines");

			for (std::size_t k = 0; k < ground.Movers.size(); ++k)
			{
				const Mover& mover = ground.Movers[k];
				const std::uint64_t id = prefab.Add(machines, mover.Name, Engine::Transform(mover.Rest.At, mover.Rest.Scale, mover.Rest.Turn));
				prefab.Put(id, "Ground Mover", mover.Moves);
				// It turns about its own middle, not the model's.
				const Machine& machine = baked.Machines[baked.MachineOf[k]];
				Foot foot;
				foot.Add(machine.Flat.Vertices());
				foot.Add(machine.Uv.Vertices());
				prefab.Put(prefab.Add(id, "Body", Engine::Transform(foot.Get(), glm::vec3(1.0f))), "Model", Engine::ModelShape{ .File = { folder + machine.File + ".glb" }, .CastShadows = mover.Shadows });

				for (const Lamp& lamp : mover.Lamps)
				{
					AddLamp(prefab, id, lamp);
				}
			}

			const std::uint64_t lights = prefab.Add(root, "Lights");

			for (const Lamp& lamp : ground.Lamps)
			{
				AddLamp(prefab, lights, lamp);
			}

			const std::uint64_t people = prefab.Add(root, "People");

			for (const FanRow& row : ground.Fans)
			{
				const std::uint64_t id = prefab.Add(people, "Row", Engine::Transform((row.From + row.To) * 0.5f, glm::vec3(1.0f), glm::angleAxis(std::atan2(row.Facing.x, row.Facing.y), glm::vec3(0, 1, 0))));
				prefab.Put(id, "Fan Row", GroundRow{ glm::length(row.To - row.From), row.Fill, row.Side });
			}

			for (const glm::vec4& flag : ground.Flags)
			{
				prefab.Put(prefab.Add(people, "Flag", Engine::Transform(glm::vec3(flag), glm::vec3(1.0f))), "Fan Flag", GroundFlag{ glm::fract(flag.x * 0.41f + flag.z * 0.13f) });
			}

			const std::uint64_t smoke = prefab.Add(root, "Smoke and Fire");

			for (const Fuming& fume : ground.Fumes)
			{
				prefab.Put(prefab.Add(smoke, "Fume", Engine::Transform(fume.At, glm::vec3(1.0f))), "Ground Fume", GroundFume{ static_cast<GroundFumeKind>(fume.Kind), fume.Direction, fume.Scale, fume.Color, fume.Every, fume.Side });
			}

			const std::uint64_t screens = prefab.Add(root, "Screens");

			for (const ScreenSpot& screen : ground.Screens)
			{
				prefab.Put(prefab.Add(screens, "Screen", Engine::Transform(screen.Centre, glm::vec3(1.0f))), "Ground Screen", GroundScreen{ screen.View, glm::length(glm::vec2(screen.HalfWidth, screen.HalfHeight)) });
			}

			return prefab.Write("Ground");
		}

		// --- Materials --------------------------------------------------------------------------

		// Which pictures a painted one has, where that is not a colour, a surface and a relief.
		Pictures PicturesOf(const std::string& key)
		{
			static const std::map<std::string, Pictures> others{
				{ "Props", { .Normal = false } },
				{ "Facade", { .Glow = true } },
				{ "Molten", { .Surface = false, .Normal = false, .Glow = true } },
				{ "SignA", { .Surface = false, .Normal = false, .Glow = true } },
				{ "SignB", { .Surface = false, .Normal = false, .Glow = true } },
				{ "SignC", { .Surface = false, .Normal = false, .Glow = true } },
				{ "ShipName", { .Surface = false, .Normal = false, .Alpha = true } },
				{ "Sea", { .Color = false, .Surface = false, .Normal = false } },
				{ "Street", { .Color = false, .Surface = false, .Normal = false } },
			};
			const auto found = others.find(key.starts_with("Wreck") ? "Props" : key);
			return found == others.end() ? Pictures{} : found->second;
		}

		// White paint on the palette's grid, for the clubs' colours to be laid over.
		PreparedMaterial PaintClubPaint(const std::string& name)
		{
			const std::vector<Engine::Procedural::SwatchPaint> white(PropCount, { glm::vec3(1.0f), 0.55f, 0.05f, glm::vec3(0.0f), Engine::Procedural::Grain::Paint, 0.0f });
			const Engine::Procedural::PaletteImages images = Engine::Procedural::MakePaletteImages(1024, white, 0.6f, 77u);
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &images.Color;
			spec.Surface = &images.Surface;
			spec.Cells = Engine::Procedural::PaletteGrid;
			spec.Metallic = 1.0f;
			spec.Roughness = 1.0f;
			return Engine::Procedural::PrepareMaterial(spec);
		}

		void AddMaterials(Swim::AssetBaker::Baker& baker, const Plan& ground)
		{
			const std::string folder = "Grounds/" + std::string(GetGroundFolder(ground.Stadium)) + "/";

			for (const auto& [key, make] : ground.Materials)
			{
				if (GetGroundMaterial(ground.Stadium, key).starts_with("Materials/" + folder))
				{
					AddPainted(baker, folder + key, PicturesOf(key), [make = make, key = key] { return make(key); });
				}
			}

			// What the screens show until they are filmed for.
			AddPainted(baker, folder + "Screen0", { .Surface = false, .Normal = false, .Glow = true }, [stadium = ground.Stadium] { return PaintTestCard("Screen", stadium); }, { folder + "Screen1", folder + "Screen2" });
		}

		void AddSharedMaterials(Swim::AssetBaker::Baker& baker)
		{
			const std::string folder = "Grounds/Shared/";
			AddPainted(baker, folder + "Glows", { .Normal = false, .Glow = true }, [] { return MakeGlows("Glows"); });
			AddPainted(baker, folder + "GridLed", { .Surface = false, .Normal = false, .Alpha = true }, [] { return PaintGrid("GridLed", false); });
			AddPainted(baker, folder + "GridTube", { .Surface = false, .Normal = false, .Alpha = true }, [] { return PaintGrid("GridTube", true); });
			AddPainted(baker, folder + "SnowTops", { .Surface = false, .Alpha = true }, [] { return PaintSnow("SnowTops"); });
			Engine::MaterialAsset lamps;
			lamps.BaseColor = glm::vec4(Linear({ 0.55f, 0.57f, 0.6f }), 1.0f);
			lamps.Roughness = 0.15f;
			lamps.Rain = Engine::MaterialRain::World;
			AddMaterial(baker, "Materials/" + folder + "Flood.swimmat", lamps);
			AddPainted(baker, "Grounds/Clubs/HomeMain", { .Normal = false }, [] { return PaintClubPaint("Paint"); },
				{ "Grounds/Clubs/HomeSecond", "Grounds/Clubs/HomeAccent", "Grounds/Clubs/AwayMain", "Grounds/Clubs/AwaySecond", "Grounds/Clubs/AwayAccent" });

			for (const char* side : { "Home", "Away" })
			{
				Engine::MaterialAsset glow;
				glow.BaseColor = glm::vec4(glm::vec3(0.12f), 1.0f);
				glow.Roughness = 0.3f;
				glow.Emissive = glm::vec3(7.0f);
				AddMaterial(baker, "Materials/Grounds/Clubs/Glow" + std::string(side) + ".swimmat", glow);
			}
		}

	} // namespace

	std::uint32_t AddFlat(Swim::AssetBaker::ModelBuilder& model, const std::string& name, int stadium, const std::string& material, const FlatMesh& mesh, float tile)
	{
		std::uint32_t made = Swim::AssetBaker::None;

		for (const auto& [key, part] : ByMaterial(material, mesh))
		{
			const std::uint32_t look = model.AddMaterial(MaterialPath(stadium, key));

			if (made == Swim::AssetBaker::None)
			{
				made = model.AddMesh(name, Weld(part.ToMeshData(tile)), look);
			}
			else
			{
				model.AddPart(made, Weld(part.ToMeshData(tile)), look);
			}
		}

		return made;
	}

	void AddGrounds(Swim::AssetBaker::Baker& baker)
	{
		constexpr int Sizes = static_cast<int>(GroundSize::Count);
		std::vector<std::shared_ptr<Baked>> all(static_cast<std::size_t>(StadiumCount * Sizes));

		// Which files there are is only known once the grounds are built.
		Swim::Jobs::ForEachTask(static_cast<int>(all.size()),
			[&](int k)
			{
				auto baked = std::make_shared<Baked>();
				baked->Ground = BuildGround(k / Sizes, GetBakedPitch(k / Sizes, static_cast<GroundSize>(k % Sizes)));
				BuildScreens(baked->Ground);

				if (UvMesh snow = SnowTops(baked->Ground); !snow.Empty())
				{
					baked->Ground.Uvs["SnowTops"] = std::move(snow);
				}

				CutUp(*baked);
				SortMachines(*baked);
				all[static_cast<std::size_t>(k)] = std::move(baked);
			});

		std::set<std::string> stacked;

		for (int k = 0; k < static_cast<int>(all.size()); ++k)
		{
			const int stadium = k / Sizes;
			const auto size = static_cast<GroundSize>(k % Sizes);
			const std::shared_ptr<const Baked> baked = all[static_cast<std::size_t>(k)];
			AddModels(baker, baked, stadium, size);
			AddStacked(baker, baked->Ground, stacked);
			baker.AddFile(GetGroundPrefab(stadium, size).substr(std::string("Assets/").size()), [=] { return WritePrefab(*baked, stadium, size); });

			if (size == GroundSize::Small)
			{
				AddMaterials(baker, baked->Ground);
			}
		}

		AddSharedMaterials(baker);
	}

} // namespace SuperStrikers::Bake
