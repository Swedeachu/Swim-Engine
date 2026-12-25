#include "Tools/Bake/Bake.h"

#include "Engine/Systems/Project/ProjectFiles.h"
#include "Racing/CourseFile.h"
#include "Racing/Making.h"
#include "Racing/Showreel.h"
#include "Tools/Bake/Generators/BywayProps.h"
#include "Tools/Bake/Generators/CourseMaker.h"
#include "Tools/Bake/Generators/Tunnels.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The places the courses run through, each from its scene (Scenes/0_sunset_boulevard.swimscene) into
// files of its own:
//
//   Courses/<place>/<route>.course          what is solid and what moves (Racing/CourseData.h)
//   Models/<place>/Land.glb                 the ground and the water
//   Models/<place>/Dressing.glb             the small things that lie all over it
//   Models/<place>/Moving/<name>.glb        everything on its way, about its own origin
//   Models/<place>/Tracks/<route>.glb       the road, its barriers, tunnels and signs
//   Models/<place>/SetPieces/<name>.glb     the show at a jump, and a folder <name> of what moves in it
//   Models/<place>/Landmarks/, Props/       what the scene shows as entities of its own
//   Materials/<place>/, Textures/<place>/
//   Models/Props/<name>.glb                 what can be smashed, and its pieces, for every place
namespace TakedownRush::Bake
{

	namespace
	{

		using Swim::AssetBaker::Baker;
		using Swim::AssetBaker::ModelBuilder;

		// Everything of a place, worked out when the first of its files is asked for and gone with the last.
		class Place
		{

		  public:

			explicit Place(int number) : number(number), name(GetPlaceName(GetCourse(number)))
			{
				for (int route = 0; route < GetRouteCount(number); ++route)
				{
					tracks.push_back(std::make_unique<Track>());
					tracks.back()->Generate(GetCourse(number + route * TrackCount));
				}

				NameSetPieces();
			}

			const std::string& GetName() const { return name; }

			const TrackTheme& GetTheme() const { return tracks.front()->GetTheme(); }

			const std::vector<std::unique_ptr<Track>>& GetTracks() const { return tracks; }

			// The file of a route's model, "SetPieces/Shark": routes over the same jump share its show.
			const std::string& GetSetPiece(std::size_t route, const std::string& model) const { return setPieces[route].at(model); }

			struct SetPiece
			{
				std::string File;
				std::size_t Route = 0; // The first with it, and its name there.
				std::string Model;
				bool First = true; // Of its kind: what moves is the same in the others.
			};

			const std::vector<SetPiece>& GetSetPieces() const { return ownSetPieces; }

			std::string GetMaterial(std::size_t material) const { return "Materials/" + name + "/" + GetMaterialName(material) + ".swimmat"; }

			static std::string GetMaterialName(std::size_t material)
			{
				constexpr const char* names[] = { "Road", "Side Road", "Ground", "Second Ground", "Steep Ground", "Concrete", "Tunnel", "Facade", "Rock", "Props", "Foliage", "Signs", "River", "Sea",
					"Screen 1", "Arrow 1", "Crowd 1", "Street", "Market", "Stairs", "Dirt", "Workshop", "Boardwalk", "Yard" };
				return names[material];
			}

			// One of the files that need Get: call it for each while listing them.
			void Expect() { ++users; }

			// `use` with the place and its routes, once for every Expect.
			template <typename F> auto With(F&& use)
			{
				std::shared_ptr<const Made> mine;
				{
					const std::lock_guard lock(mutex);
					made = made ? made : Make();
					mine = made;
				}

				auto out = use(*mine);

				if (--users == 0)
				{
					const std::lock_guard lock(mutex);
					made.reset();
				}

				return out;
			}

			struct Made
			{
				CourseMaker Shared;
				std::vector<std::unique_ptr<CourseMaker>> Routes;
			};

		  private:

			std::shared_ptr<const Made> Make() const
			{
				auto out = std::make_shared<Made>();
				std::vector<const Track*> others;

				for (std::size_t route = 1; route < tracks.size(); ++route)
				{
					others.push_back(tracks[route].get());
				}

				out->Shared.SetOthers(others);
				out->Shared.Make(*tracks.front(), CourseMaker::Part::Place);

				for (std::size_t route = 0; route < tracks.size(); ++route)
				{
					out->Routes.push_back(std::make_unique<CourseMaker>());
				}

				ForEachTask(static_cast<int>(tracks.size()),
					[&](int route)
					{
						const auto at = static_cast<std::size_t>(route);
						out->Routes[at]->Make(*tracks[at], CourseMaker::Part::Route, &out->Shared);
					});
				return out;
			}

			void NameSetPieces()
			{
				std::map<std::string, int> count;
				std::vector<std::pair<const TrackStunt*, std::string>> known;

				for (std::size_t route = 0; route < tracks.size(); ++route)
				{
					const std::vector<std::string> models = GetSetPieceModels(*tracks[route]);
					auto& files = setPieces.emplace_back();

					for (std::size_t k = 0; k < models.size(); ++k)
					{
						const TrackStunt& stunt = tracks[route]->GetStunts()[k];
						const auto index = static_cast<std::size_t>(std::find_if(known.begin(), known.end(),
							[&](const auto& other)
							{
								return other.first->Piece == stunt.Piece && glm::distance(other.first->Centre, stunt.Centre) < 0.05f && glm::dot(other.first->Forward, stunt.Forward) > 0.9999f;
							}) - known.begin());

						if (index == known.size())
						{
							const std::string piece = "SetPieces/" + GetSetPieceName(stunt.Piece);
							const int another = ++count[piece];
							known.push_back({ &stunt, piece + (another > 1 ? " " + std::to_string(another) : "") });
							ownSetPieces.push_back({ known.back().second, route, models[k], another == 1 });
						}

						files[models[k]] = known[index].second;
					}
				}
			}

			int number;
			std::string name;
			std::vector<std::unique_ptr<Track>> tracks;
			std::vector<std::map<std::string, std::string>> setPieces; // By route.
			std::vector<SetPiece> ownSetPieces;
			std::mutex mutex;
			std::shared_ptr<const Made> made;
			std::atomic<int> users = 0;
		};

		// --- Models -----------------------------------------------------------------------

		Engine::ProceduralMeshes::MeshData ToMesh(const CourseMaker::Shape& shape)
		{
			if (!shape.Uv.Empty())
			{
				return Weld(shape.Uv.ToMeshData());
			}

			FlatMesh flat = shape.Flat;
			flat.SmoothNormals(38.0f); // Trunks, tanks, poles and pipes are round.
			return Weld(flat.ToMeshData(2.4f));
		}

		class ModelFile
		{

		  public:

			ModelFile(const Place& place, ModelBuilder& model) : place(place), model(model) {}

			void Add(const CourseMaker::Shape& shape, const std::string& name)
			{
				model.AddNode(name, model.AddMesh(name, ToMesh(shape), GetMaterial(shape.Material)));
			}

			void Add(const CourseMaker::Shape& shape) { Add(shape, shape.Name); }

			// One of the props that stand along the road, in all its places.
			void Add(const PropModel& prop, const std::vector<CourseMaker::Stood>& stood)
			{
				std::vector<const CourseMaker::Stood*> places;

				for (const CourseMaker::Stood& each : stood)
				{
					if (each.Model == "Props/" + prop.Name)
					{
						places.push_back(&each);
					}
				}

				if (places.empty())
				{
					return;
				}

				for (const CourseMaker::Shape& shape : MakeProp(prop))
				{
					const std::uint32_t mesh = model.AddMesh(prop.Name, ToMesh(shape), GetMaterial(shape.Material));

					for (std::size_t k = 0; k < places.size(); ++k)
					{
						model.AddNode(prop.Name + " " + std::to_string(k + 1), mesh, places[k]->At, glm::angleAxis(places[k]->Yaw, glm::vec3(0, 1, 0)), glm::vec3(places[k]->Scale));
					}
				}
			}

		  private:

			std::uint32_t GetMaterial(std::size_t which)
			{
				const auto [material, added] = materials.try_emplace(which);

				if (added)
				{
					material->second = model.AddMaterial(place.GetMaterial(which));
				}

				return material->second;
			}

			const Place& place;
			ModelBuilder& model;
			std::map<std::size_t, std::uint32_t> materials;

		};

		Engine::MaterialAsset SmashTarget(bool night)
		{
			Engine::MaterialAsset target;
			target.BaseColor = glm::vec4(1.0f);
			target.BaseColorTexture.Path = "Textures/Props/Smash Target.jpg";
			target.Roughness = 0.55f;
			target.Rain = Engine::MaterialRain::World;

			if (night)
			{
				target.EmissiveTexture = target.BaseColorTexture;
				target.Emissive = glm::vec3(1.0f);
				target.EmissiveStrength = 1.3f;
			}

			return target;
		}

		// A model of the place or of one of its routes. `route`: below 0 the place's own.
		// `moving`: what moves of it, a file each in a folder of that name.
		void AddCourseModel(Baker& baker, const std::shared_ptr<Place>& place, const std::string& file, int route, const std::string& model, bool moving = false)
		{
			place->Expect();
			const std::string path = "Models/" + place->GetName() + "/" + file;
			const auto make = [place, route, model, moving](ModelBuilder& builder)
				{
					builder.SetCompressed(true);
					place->With(
						[&](const Place::Made& made)
						{
							ModelFile out(*place, builder);

							const CourseMaker& maker = route < 0 ? made.Shared : *made.Routes[static_cast<std::size_t>(route)];

							for (const CourseMaker::Shape& shape : maker.GetShapes())
							{
								if (shape.Model == model && shape.Moves == moving)
								{
									out.Add(shape);
								}
							}

							if (model == "Road")
							{
								for (const PropModel& prop : GetPropModels(place->GetTheme()))
								{
									if (prop.Road)
									{
										out.Add(prop, maker.GetStood());
									}
								}
							}

							return true;
						});
				};

			if (moving)
			{
				baker.AddModelFolder(path, make);
			}
			else
			{
				baker.AddModel(path + ".glb", make);
			}
		}

		std::vector<std::byte> WriteRoute(const Place& place, const Place::Made& made, std::size_t route)
		{
			const CourseData& shared = made.Shared.GetData();
			const std::string folder = "Models/" + place.GetName() + "/";
			CourseData data = made.Routes[route]->GetData();
			const std::string road = "Tracks/" + std::to_string(route);
			data.Models = { { folder + "Land.glb" }, { folder + "Dressing.glb" }, { folder + road + ".glb" } };

			for (const CourseMaker::Stood& stood : made.Routes[route]->GetStood())
			{
				if (!stood.Model.starts_with("Props/")) // Those are in the road's model.
				{
					data.Models.push_back({ folder + place.GetSetPiece(route, stood.Model) + ".glb", stood.At, stood.Yaw });
				}
			}

			for (CourseData::Mover& mover : data.Movers)
			{
				mover.File = folder + place.GetSetPiece(route, mover.File);
				mover.File.erase(mover.File.find_last_not_of("0123456789 ") + 1); // One folder for each kind.
			}

			for (CourseData::Mover mover : shared.Movers)
			{
				mover.File = folder + mover.File;
				data.Movers.push_back(std::move(mover));
			}

			const auto join = [](auto& to, const auto& from) { to.insert(to.end(), from.begin(), from.end()); };
			join(data.Bursts, shared.Bursts);
			join(data.ParkedCars, shared.ParkedCars);
			join(data.Colliders, shared.Colliders);
			join(data.Fires, shared.Fires);
			join(data.Places, shared.Places);
			return WriteCourseData(data);
		}

		// The boards, stalls and crates on the byways and the pieces they break into: the same in every
		// place, which paints them with its own palette (TrackScenery.cpp).
		void AddLoose(Baker& baker)
		{
			const TrackTheme theme = GetTrackTheme(0);
			AddPalette(baker, "Textures/Props/Props ", [theme] { return MakeEnvPalette(theme); });
			AddMaterial(baker, "Materials/Props/Props.swimmat", PaletteMaterial("Textures/Props/Props ", 3.0f));
			baker.AddPhoto("Textures/Props/Smash Target.jpg",
				[theme]
				{
					const TextureImage atlas = MakeSignAtlas(theme, theme.Seed + 91u);
					const SignRect rect = SignCell(SignTarget);
					const auto x0 = static_cast<int>(std::lround(rect.Min.x * static_cast<float>(atlas.Width)));
					const auto y0 = static_cast<int>(std::lround(rect.Min.y * static_cast<float>(atlas.Height)));
					TextureImage out(1024, 512);

					for (int y = 0; y < out.Height; ++y)
					{
						for (int x = 0; x < out.Width; ++x)
						{
							const int fromX = x0 + static_cast<int>((rect.Max.x - rect.Min.x) * static_cast<float>(atlas.Width * x) / static_cast<float>(out.Width));
							const int fromY = y0 + static_cast<int>((rect.Max.y - rect.Min.y) * static_cast<float>(atlas.Height * y) / static_cast<float>(out.Height));
							std::copy_n(&atlas.Pixels[static_cast<std::size_t>(fromY * atlas.Width + fromX) * 4], 4, &out.Pixels[static_cast<std::size_t>(y * out.Width + x) * 4]);
						}
					}

					return ToImage(out);
				});
			AddMaterial(baker, "Materials/Props/Smash Target.swimmat", SmashTarget(false));
			baker.AddModelFolder("Models/Props",
				[](ModelBuilder& model)
				{
					model.SetCompressed(true);
					const std::uint32_t props = model.AddMaterial("Materials/Props/Props.swimmat");
					const auto add = [&](const std::string& name, const FlatMesh& mesh)
					{
						CourseMaker::Shape shape;
						shape.Flat = mesh;
						return model.AddNode(name, model.AddMesh(name, ToMesh(shape), props));
					};

					for (int kind = 0; kind < static_cast<int>(LooseKind::Count); ++kind)
					{
						const std::string name = LooseName(static_cast<LooseKind>(kind));
						const std::uint32_t node = add(name, BuildLoose(static_cast<LooseKind>(kind)));

						if (static_cast<LooseKind>(kind) == LooseKind::Board)
						{
							UvMesh print;

							for (const float side : { 1.0f, -1.0f })
							{
								const glm::vec3 c(0.0f, BoardFace.x, side * 0.07f);
								const glm::vec3 right(side * BoardFace.y, 0.0f, 0.0f);
								const glm::vec3 up(0.0f, BoardFace.z, 0.0f);
								print.Quad(c - right - up, c + right - up, c + right + up, c - right + up, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 });
							}

							const std::uint32_t mesh = model.AddMesh(name + " Print", Weld(print.ToMeshData()), model.AddMaterial("Materials/Props/Smash Target.swimmat"));
							model.AddNode(name + " Print", mesh, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), node);
						}
					}

					for (int k = 0; k < LoosePieceCount; ++k)
					{
						add("Piece " + std::to_string(k + 1), BuildLoosePiece(k));
					}
				});
		}

		void AddModels(Baker& baker, const std::shared_ptr<Place>& place)
		{
			const std::string folder = "Models/" + place->GetName() + "/";
			AddCourseModel(baker, place, "Land", -1, "Land");
			AddCourseModel(baker, place, "Dressing", -1, "Dressing");
			AddCourseModel(baker, place, "Moving", -1, "Moving", true);
			const std::vector<std::string> landmarks = GetLandmarkModels(place->GetTracks().front()->GetDesign());

			for (const std::string& landmark : landmarks)
			{
				if (!landmark.empty())
				{
					AddCourseModel(baker, place, landmark, -1, landmark);
				}
			}

			for (const Place::SetPiece& piece : place->GetSetPieces())
			{
				AddCourseModel(baker, place, piece.File, static_cast<int>(piece.Route), piece.Model);

				if (piece.First)
				{
					AddCourseModel(baker, place, piece.File, static_cast<int>(piece.Route), piece.Model, true);
				}
			}

			for (std::size_t route = 0; route < place->GetTracks().size(); ++route)
			{
				AddCourseModel(baker, place, "Tracks/" + std::to_string(route), static_cast<int>(route), "Road");
				place->Expect();
				baker.AddFile(GetCourseDataPath(place->GetTracks()[route]->GetDesign(), static_cast<int>(route)),
					[place, route] { return place->With([&](const Place::Made& made) { return WriteRoute(*place, made, route); }); });
			}

			for (const PropModel& prop : GetPropModels(place->GetTheme()))
			{
				if (prop.Road)
				{
					continue;
				}

				baker.AddModel(folder + "Props/" + prop.Name + ".glb",
					[place, prop](ModelBuilder& model)
					{
						model.SetCompressed(true);
						ModelFile out(*place, model);

						for (const CourseMaker::Shape& shape : MakeProp(prop))
						{
							out.Add(shape);
						}
					});
			}
		}

		// --- Materials --------------------------------------------------------------------

		std::vector<RoadLine> RoadLines(float halfWidth, int lanes, float laneWidth, bool centreDouble)
		{
			std::vector<RoadLine> lines;
			const float width = 2.0f * halfWidth;
			const float edge = std::min(static_cast<float>(lanes) * laneWidth + 0.3f, halfWidth - 0.4f);
			const glm::vec3 white(0.92f, 0.92f, 0.88f);
			const glm::vec3 yellow(0.95f, 0.72f, 0.1f);
			lines.push_back({ 0.5f - edge / width, 0.18f / width, white, false, false });
			lines.push_back({ 0.5f + edge / width, 0.18f / width, white, false, false });

			for (int k = 1; k < lanes; ++k)
			{
				const float off = static_cast<float>(k) * laneWidth / width;
				lines.push_back({ 0.5f - off, 0.14f / width, white, true, false });
				lines.push_back({ 0.5f + off, 0.14f / width, white, true, false });
			}

			lines.push_back({ 0.5f, centreDouble ? 0.32f / width : 0.15f / width, centreDouble ? yellow : white, !centreDouble, centreDouble });
			return lines;
		}

		glm::vec3 Mean(const TextureImage& image)
		{
			glm::vec3 sum(0.0f);

			for (int y = 0; y < image.Height; y += 8)
			{
				for (int x = 0; x < image.Width; x += 8)
				{
					sum += image.Get(x, y);
				}
			}

			return sum / static_cast<float>((image.Height / 8) * (image.Width / 8));
		}

		// Where the pictures of rock, plants and props are: the loading screen shows the same open
		// country (Reel.cpp), and has them read already.
		std::string GetPicturesOf(const Place& place)
		{
			const Scenery kind = place.GetTheme().Kind;
			return ReelStreet::IsStreet(kind) ? place.GetName() + "/" : std::string("Reel/") + ReelStreet::GetCountry(kind) + " ";
		}

		Engine::MaterialAsset Land(float tile)
		{
			Engine::MaterialAsset material;

			if (tile > 0.0f)
			{
				material.Kind = Engine::MaterialKind::Land;
				material.LandTile = tile;
			}

			return material;
		}

		Engine::MaterialAsset Glowing(float strength)
		{
			Engine::MaterialAsset material;
			material.Emissive = glm::vec3(1.0f);
			material.EmissiveStrength = strength;
			return material;
		}

		Engine::MaterialAsset CutOut(const std::string& picture, float cutoff, float roughness)
		{
			Engine::MaterialAsset material;
			material.BaseColor = glm::vec4(1.0f);
			material.BaseColorTexture.Path = picture;
			material.Surface = Engine::MaterialSurface::CutOut;
			material.AlphaCutoff = cutoff;
			material.Roughness = roughness;
			material.DoubleSided = true;
			return material;
		}

		// The road and the shortcuts' streets.
		void AddRoads(Baker& baker, const Place& place)
		{
			const Track& track = *place.GetTracks().front();
			const TrackTheme theme = track.GetTheme();
			const float wet = std::clamp(theme.Rain, 0.0f, 1.0f);
			const float usual = track.GetUsualHalfWidth();
			const float branch = track.GetPathCount() > 1 ? track.GetPath(1).Samples.front().HalfWidth : usual;
			const int lanes = track.GetLanesPerSide();
			const float laneWidth = track.GetLaneWidth();
			// Dust lies on a desert's.
			const glm::vec3 asphalt = theme.Night ? glm::vec3(0.17f, 0.17f, 0.18f) : theme.Kind == Scenery::Canyon ? glm::vec3(0.5f, 0.42f, 0.34f)
				: theme.Kind == Scenery::Refinery																	   ? glm::vec3(0.42f, 0.375f, 0.32f)
																													   : glm::vec3(0.405f, 0.395f, 0.37f);
			AddSurface(baker, place.GetName() + "/Road", HasNormal | HasSurface,
				[=]
				{
					SurfaceImages out;
					out.Color = MakeRoadTexture(RoadLines(usual, lanes, laneWidth, true), asphalt * (1.0f - 0.25f * wet), 0.6f, theme.Seed, 2.0f * usual, RoadRepeat);
					out.Surface = MakeRoadSurface(out.Color, wet, theme.Seed + 3u);
					out.Normal = MakeNormalFromColor(out.Color, 0.7f);
					return out;
				});
			AddSurface(baker, place.GetName() + "/Side Road", HasNormal | HasSurface,
				[=]
				{
					SurfaceImages out;
					out.Color = MakeRoadTexture(RoadLines(branch, 1, laneWidth, false), asphalt * 1.08f * (1.0f - 0.25f * wet), 0.9f, theme.Seed + 1u, 2.0f * branch, RoadRepeat);
					out.Surface = MakeRoadSurface(out.Color, wet, theme.Seed + 4u);
					out.Normal = MakeNormalFromColor(out.Color, 0.7f);
					return out;
				});
		}

		void AddGrounds(Baker& baker, const Place& place)
		{
			const TrackTheme theme = place.GetTheme();
			const Scenery kind = theme.Kind;
			const std::uint32_t seed = theme.Seed;
			const float wet = std::clamp(theme.Rain, 0.0f, 1.0f);
			const ThemeGround ground = GroundFor(theme);
			const std::array kinds{ ground.Primary, ground.Secondary, ground.Steep };

			for (std::size_t i = 0; i < kinds.size(); ++i)
			{
				// Paving keeps its slabs square to the mesh; everything that grew or fell there does not repeat.
				const float tile = kinds[i] == GroundKind::Pavement ? 0.0f : i == 2 ? 14.0f : ground.Tile;
				AddSurface(
					baker, place.GetName() + "/" + Place::GetMaterialName(MatGround + i), HasNormal | HasSurface,
					[=]
					{
						SurfaceImages out;
						out.Color = MakeGroundTexture(kinds[i], ground.Tint, seed + 10u + static_cast<std::uint32_t>(i));

						if (i == 1 && kind != Scenery::Alpine && kind != Scenery::Tropical)
						{
							// Patches of the second ground sit in the first one, they are not another country:
							// most of the way to its colour.
							const glm::vec3 shift = (Mean(MakeGroundTexture(kinds[0], ground.Tint, seed + 10u)) - Mean(out.Color)) * 0.65f;

							for (int y = 0; y < out.Color.Height; ++y)
							{
								for (int x = 0; x < out.Color.Width; ++x)
								{
									out.Color.Set(x, y, glm::clamp(out.Color.Get(x, y) + shift, glm::vec3(0.0f), glm::vec3(1.0f)));
								}
							}
						}

						const float roughness = kinds[i] == GroundKind::Pavement && wet > 0.3f ? 0.35f : kinds[i] == GroundKind::Snow ? 0.55f : 0.88f;
						out.Surface = MakeSurfaceFromColor(out.Color, roughness, 0.25f, false, seed + 60u + static_cast<std::uint32_t>(i));
						out.Normal = MakeNormalFromColor(out.Color, 1.5f);
						return out;
					},
					Land(tile));
			}

			if (ReelStreet::IsStreet(kind))
			{
				AddSurface(
					baker, place.GetName() + "/Rock", HasNormal | HasSurface, [seed] { return PaintRock(false, seed); }, Land(9.0f));
			}
			else
			{
				AddMaterial(baker, place.GetMaterial(MatRock), WithPictures(Land(9.0f), GetPicturesOf(place) + "Rock", HasNormal | HasSurface));
			}

			// The ground of the shortcuts that are no streets.
			std::map<WayStyle, std::uint32_t> styles;

			for (const auto& track : place.GetTracks())
			{
				for (int path = 1; path < track->GetPathCount(); ++path)
				{
					styles.try_emplace(track->GetPath(path).Style, static_cast<std::uint32_t>(path - 1));
				}
			}

			styles.erase(WayStyle::Street);

			for (const auto& [style, first] : styles)
			{
				const std::uint32_t own = seed + 700u + first;
				const bool dirt = style == WayStyle::Dirt;
				AddSurface(
					baker, place.GetName() + "/" + Place::GetMaterialName(MatWays + static_cast<std::size_t>(style)), HasNormal | HasSurface,
					[=, style = style]
					{
						SurfaceImages out;

						if (style == WayStyle::Boardwalk)
						{
							out.Color = MakePlankTexture(glm::vec3(kind == Scenery::Tropical ? 1.15f : 0.85f), own);
						}
						else if (dirt)
						{
							out.Color = MakeGroundTexture(kind == Scenery::Alpine ? GroundKind::Snow : kind == Scenery::Canyon ? GroundKind::Sand : GroundKind::Dirt,
								kind == Scenery::Canyon ? glm::vec3(1.0f, 0.72f, 0.52f) : ground.Tint, own);
						}
						else if (style == WayStyle::Market || style == WayStyle::Stairs)
						{
							out.Color = MakeGroundTexture(GroundKind::Pavement, kind == Scenery::Italian ? glm::vec3(1.1f, 0.95f, 0.78f) : glm::vec3(0.95f, 0.9f, 0.86f), own);
						}
						else
						{
							out.Color = MakeGroundTexture(GroundKind::Gravel, glm::vec3(0.8f, 0.76f, 0.7f), own);
						}

						out.Surface = MakeSurfaceFromColor(out.Color, wet > 0.3f && !dirt ? 0.4f : 0.86f, 0.25f, false, own + 5u);
						out.Normal = MakeNormalFromColor(out.Color, 1.4f);
						return out;
					},
					Land(dirt ? ground.Tile : 0.0f));
			}

			for (const bool sea : { false, true })
			{
				Engine::MaterialAsset water;
				water.BaseColor = glm::vec4(kind == Scenery::Tropical ? glm::vec3(0.02f, 0.25f, 0.32f) : kind == Scenery::Alpine ? glm::vec3(0.05f, 0.2f, 0.24f)
						: kind == Scenery::Canyon																					 ? glm::vec3(0.09f, 0.13f, 0.1f)
																																	 : glm::vec3(0.03f, 0.1f, 0.12f),
					1.0f);
				water.Roughness = 0.09f;
				water.Kind = Engine::MaterialKind::Water;
				water.NormalStrength = sea ? 1.25f : 1.0f;
				water.WaterFlow = sea ? 0.35f : kind == Scenery::Alpine || kind == Scenery::Canyon ? 5.0f : 2.2f;
				water.Rain = Engine::MaterialRain::World;
				AddMaterial(baker, place.GetMaterial(sea ? MatSea : MatRiver), water);
			}
		}

		// Walls, houses, props and plants.
		void AddBuilt(Baker& baker, const Place& place)
		{
			const TrackTheme theme = place.GetTheme();
			const Scenery kind = theme.Kind;
			const std::uint32_t seed = theme.Seed;
			const float wet = std::clamp(theme.Rain, 0.0f, 1.0f);
			AddSurface(baker, place.GetName() + "/Concrete", HasNormal | HasSurface,
				[=]
				{
					const bool tags = kind == Scenery::City || kind == Scenery::Harbor || kind == Scenery::Freeway || kind == Scenery::Refinery || kind == Scenery::Eastern;
					SurfaceImages out;
					out.Color = MakeConcreteTexture(glm::vec3(1.0f), theme.Accent, seed + 20u, tags);
					out.Surface = MakeSurfaceFromColor(out.Color, wet > 0.3f ? 0.4f : 0.72f, 0.35f, false, seed + 64u);
					out.Normal = MakeNormalFromColor(out.Color, 2.0f, false);
					return out;
				});
			AddSurface(
				baker, place.GetName() + "/Tunnel", HasNormal | HasSurface | HasGlow,
				[=]
				{
					TunnelImages images = MakeTunnelTextures(TunnelStyleFor(kind), theme.Accent, kind == Scenery::Canyon ? glm::vec3(0.74f, 0.38f, 0.21f) : glm::vec3(0.5f, 0.46f, 0.4f), seed + 21u);
					SurfaceImages out;
					out.Surface = MakeSurfaceFromColor(images.Color, images.Roughness, 0.25f, false, seed + 65u);
					out.Normal = MakeNormalFromColor(images.Color, 2.5f, false);
					out.Color = std::move(images.Color);
					out.Glow = std::move(images.Glow);
					return out;
				},
				Glowing(theme.Night ? 0.55f : 1.1f));
			Engine::MaterialAsset walls = Glowing(1.5f);
			walls.Metallic = 1.0f;

			if (!theme.Night)
			{
				walls.Emissive = glm::vec3(0.0f);
			}

			AddSurface(
				baker, place.GetName() + "/Facade", HasNormal | HasSurface | (theme.Night ? HasGlow : 0u),
				[=]
				{
					const glm::vec3 stucco = kind == Scenery::Tropical ? glm::vec3(0.98f, 0.7f, 0.62f) : kind == Scenery::Italian ? glm::vec3(0.92f, 0.72f, 0.45f)
						: kind == Scenery::City || kind == Scenery::Freeway														  ? glm::vec3(0.75f, 0.74f, 0.72f)
																																  : glm::vec3(0.92f, 0.85f, 0.7f);
					FacadeImages facade = MakeFacades(stucco, theme.Night ? 0.42f : 0.0f, seed + 30u);

					if (wet > 0.3f)
					{
						// Rain on the walls: everything shines a little.
						for (std::size_t i = 1; i < facade.Surface.Pixels.size(); i += 4)
						{
							facade.Surface.Pixels[i] = static_cast<std::uint8_t>(static_cast<float>(facade.Surface.Pixels[i]) * (1.0f - 0.4f * wet));
						}
					}

					return SurfaceImages{ std::move(facade.Color), std::move(facade.Normal), std::move(facade.Surface), std::move(facade.Emissive) };
				},
				walls);

			const std::string textures = "Textures/" + GetPicturesOf(place);

			if (ReelStreet::IsStreet(kind))
			{
				AddPalette(baker, textures + "Props ", [theme] { return MakeEnvPalette(theme); });
				baker.AddPicture(textures + "Foliage.png", [=] { return ToImage(MakeFoliageAtlas(theme, seed + 90u)); });
			}

			Engine::MaterialAsset props = PaletteMaterial(textures + "Props ", theme.Night ? 6.0f : 3.0f);
			props.Rain = Engine::MaterialRain::World;
			AddMaterial(baker, place.GetMaterial(MatProps), props);

			// Under a half: the leaves keep their cover in the distance.
			AddMaterial(baker, place.GetMaterial(MatFoliage), CutOut(textures + "Foliage.png", 0.32f, wet > 0.3f ? 0.45f : 0.72f));
		}

		// What is printed or glows.
		void AddPictures(Baker& baker, const Place& place)
		{
			const TrackTheme theme = place.GetTheme();
			const std::string textures = "Textures/" + place.GetName() + "/";
			const auto film = [&](const char* name, int frame) { return "Materials/" + place.GetName() + "/" + name + " " + std::to_string(frame + 1) + ".swimmat"; };
			baker.AddPhoto(textures + "Signs.jpg", [theme] { return ToImage(MakeSignAtlas(theme, theme.Seed + 91u)); });
			Engine::MaterialAsset signs;
			signs.BaseColor = glm::vec4(1.0f);
			signs.BaseColorTexture.Path = textures + "Signs.jpg";
			signs.Roughness = 0.55f;
			signs.Rain = Engine::MaterialRain::World;

			if (theme.Night)
			{
				signs.EmissiveTexture = signs.BaseColorTexture;
				signs.Emissive = glm::vec3(1.0f);
				signs.EmissiveStrength = 1.3f;
			}

			AddMaterial(baker, place.GetMaterial(MatSigns), signs);
			AddMaterial(baker, "Materials/" + place.GetName() + "/Smash Target.swimmat", SmashTarget(theme.Night));

			for (int frame = 0; frame < ScreenFrames; ++frame)
			{
				const std::string picture = textures + "Screen " + std::to_string(frame + 1) + ".jpg";
				baker.AddPhoto(picture, [theme, frame] { return ToImage(MakeScreenFrame(theme, frame)); });
				Engine::MaterialAsset screen = Glowing(theme.Night ? 3.0f : 3.6f);
				screen.BaseColor = glm::vec4(0.03f, 0.03f, 0.03f, 1.0f);
				screen.Roughness = 0.4f;
				screen.EmissiveTexture.Path = picture;
				screen.Rain = Engine::MaterialRain::World;
				AddMaterial(baker, film("Screen", frame), screen);
			}

			for (int frame = 0; frame < ArrowFrames; ++frame)
			{
				const std::string picture = textures + "Arrow " + std::to_string(frame + 1) + ".png";
				baker.AddPicture(picture, [frame] { return ToImage(MakeArrowFrame(frame)); });
				Engine::MaterialAsset arrow = CutOut(picture, 0.2f, 0.5f);
				arrow.BaseColor = glm::vec4(0.25f, 0.25f, 0.25f, 1.0f);
				arrow.EmissiveTexture.Path = picture;
				arrow.Emissive = glm::vec3(1.0f);
				arrow.EmissiveStrength = theme.Night ? 5.0f : 7.0f;
				AddMaterial(baker, film("Arrow", frame), arrow);
			}

			for (int frame = 0; frame < CrowdFrames; ++frame)
			{
				const std::string picture = textures + "Crowd " + std::to_string(frame + 1) + ".png";
				baker.AddPicture(picture, [theme, frame] { return ToImage(MakeCrowdFrame(theme, theme.Seed + 90u, frame)); });
				AddMaterial(baker, film("Crowd", frame), CutOut(picture, 0.35f, 0.8f));
			}
		}

	} // namespace

	SurfaceImages PaintRock(bool red, std::uint32_t seed)
	{
		SurfaceImages out;
		out.Color = MakeGroundTexture(red ? GroundKind::RedRock : GroundKind::Rock, glm::vec3(1.0f), seed + 40u);
		out.Surface = MakeSurfaceFromColor(out.Color, 0.85f, 0.3f, false, seed + 67u);
		out.Normal = MakeNormalFromColor(out.Color, 4.0f);
		return out;
	}

	void AddPlaces(Baker& baker)
	{
		// The gritty tiles that everything painted is laid over.
		LoadTextureDetail(Engine::ProjectFiles::FromFolder(baker.GetAssets().parent_path() / "Tools" / "Bake"), "Surfaces");
		std::vector<std::shared_ptr<Place>> places(TrackCount);
		ForEachTask(TrackCount, [&](int k) { places[static_cast<std::size_t>(k)] = std::make_shared<Place>(k); });

		AddLoose(baker);

		for (const auto& place : places)
		{
			AddModels(baker, place);
			AddRoads(baker, *place);
			AddGrounds(baker, *place);
			AddBuilt(baker, *place);
			AddPictures(baker, *place);
		}
	}

} // namespace TakedownRush::Bake
