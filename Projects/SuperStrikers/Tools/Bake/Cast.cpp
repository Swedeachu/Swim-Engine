#include "Tools/Bake/Bake.h"
#include "Tools/Bake/CastBall.h"
#include "Tools/Bake/CastModels.h"

#include "Engine/Jobs/HelperTasks.h"
#include "Sim/Match.h"
#include "Sim/Teams.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

// The cast as files (Art/CastBody.h says which). A body is baked once, and only its colours again
// for each coat. The minions of a club differ by the number on their back alone: the few triangles
// that show it are a mesh of their own, with a small picture for each number.
namespace SuperStrikers::Bake
{

	using namespace Art;
	using Swim::AssetBaker::Baker;
	using Swim::AssetBaker::ModelBuilder;
	using Swim::Tooling::Image;

	namespace
	{

		constexpr int BackTexels = 256; // The picture of a back.
		constexpr float GlowLevel = 3.2f;

		void InParallel(int count, const std::function<void(int)>& task) { Swim::Jobs::ForEachTask(count, task); }

		// Everybody but the captain and the keeper.
		const std::vector<int>& CrewNumbers()
		{
			static const std::vector<int> numbers = []
			{
				std::vector<int> out;

				for (int slot = 2; slot < MaxPerTeam; ++slot)
				{
					out.push_back(ShirtNumber(slot));
				}

				return out;
			}();
			return numbers;
		}

		Image ToImage(const Art::Picture& picture)
		{
			Image out;
			out.Width = out.Height = static_cast<std::uint32_t>(picture.Size);
			out.Rgba = picture.Rgba;
			return out;
		}

		// Half the size: enough for how rough and how deep in a corner something is.
		Art::Picture Halved(const Art::Picture& from)
		{
			Art::Picture to;
			to.Size = from.Size / 2;
			to.Rgba.resize(static_cast<std::size_t>(to.Size) * static_cast<std::size_t>(to.Size) * 4);

			for (int y = 0; y < to.Size; ++y)
			{
				for (int x = 0; x < to.Size; ++x)
				{
					for (int c = 0; c < 4; ++c)
					{
						const auto at = [&](int dx, int dy) { return static_cast<int>(from.Rgba[static_cast<std::size_t>(((y * 2 + dy) * from.Size + x * 2 + dx) * 4 + c)]); };
						to.Rgba[static_cast<std::size_t>((y * to.Size + x) * 4 + c)] = static_cast<std::uint8_t>((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4);
					}
				}
			}

			return to;
		}

		// The triangles for which `take` says `wanted`, with only the corners they need.
		Skinned Pick(const Skinned& from, const std::vector<bool>& take, bool wanted)
		{
			Skinned out;
			out.Size = from.Size;
			out.Data.JointCount = from.Data.JointCount;
			out.Data.Height = from.Data.Height;
			std::vector<std::int64_t> moved(from.Data.Mesh.Vertices.size(), -1);

			for (std::size_t i = 0; i < from.Data.Mesh.Indices.size(); ++i)
			{
				if (take[i / 3] != wanted)
				{
					continue;
				}

				const std::uint32_t corner = from.Data.Mesh.Indices[i];

				if (moved[corner] < 0)
				{
					moved[corner] = static_cast<std::int64_t>(out.Data.Mesh.Vertices.size());
					out.Data.Mesh.Vertices.push_back(from.Data.Mesh.Vertices[corner]);
					out.Data.Influences.push_back(from.Data.Influences[corner]);
					out.Group.push_back(from.Group[corner]);
				}

				out.Data.Mesh.Indices.push_back(static_cast<std::uint32_t>(moved[corner]));
			}

			out.Triangles = static_cast<int>(out.Data.Mesh.Indices.size() / 3);
			return out;
		}

		// Laid flat as it is seen from behind.
		void LayFlat(Skinned& back)
		{
			constexpr float Edge = 6.0f / BackTexels;
			glm::vec2 low(1.0e9f);
			glm::vec2 high(-1.0e9f);
			auto& corners = back.Data.Mesh.Vertices;
			const auto at = [](const Swim::Render::StandardVertex& v) { return glm::vec2(v.Position[0], -v.Position[1]); };

			for (const auto& corner : corners)
			{
				low = glm::min(low, at(corner));
				high = glm::max(high, at(corner));
			}

			const float scale = (1.0f - 2.0f * Edge) / std::max(high.x - low.x, high.y - low.y);

			for (auto& corner : corners)
			{
				const glm::vec2 uv = (at(corner) - (low + high) * 0.5f) * scale + 0.5f;
				corner.TexCoord0 = { uv.x, uv.y };
			}

			back.Size = BackTexels;
			Engine::ProceduralMeshes::GenerateTangents(back.Data.Mesh);
		}

		// One of the cast in one coat. Its files are made on several threads: whichever needs a
		// part of the work first does it for all.
		class Person
		{

		  public:

			Person(int club, Part part) : club(club), part(part) {}

			struct Shape
			{
				Skinned Body;
				std::optional<Skinned> Back;
			};

			const Shape& GetShape()
			{
				std::call_once(shaped,
					[this]
					{
						const Character who = Make(Coat::Home);
						Skinned whole = MakeSkin(who.Body, who.Texels, who.Triangles);

						if (part != Part::Minion)
						{
							shape.Body = std::move(whole);
							return;
						}

						const std::vector<bool> numbered = FindNumbers(who.Body, whole, CrewNumbers());
						shape.Body = Pick(whole, numbered, false);
						Engine::ProceduralMeshes::GenerateTangents(shape.Body.Data.Mesh);
						shape.Back = Pick(whole, numbered, true);
						LayFlat(*shape.Back);
					});
				return shape;
			}

			Character Make(Coat coat) const { return MakeCharacter(coat == Coat::Evil ? EvilOf(club) : club, part, coat == Coat::Away); }

			// Colour and what shines; at home all the rest too.
			const Baked& GetBaked(Coat coat)
			{
				const auto i = static_cast<std::size_t>(coat);
				std::call_once(cooked[i],
					[&]
					{
						const Character who = Make(coat);
						const std::vector<int> number{ part == Part::Minion ? 0 : ShirtNumber(part == Part::Keeper ? 0 : 1) };

						if (coat == Coat::Away)
						{
							baked[i].Color = BakeColors(who.Body, GetShape().Body, number, InParallel);
						}
						else
						{
							baked[i] = Art::Bake(who.Body, GetShape().Body, number, InParallel);
						}
					});
				return baked[i];
			}

			// The same of the backs, with a colour for each number.
			const Baked& GetBacks(Coat coat)
			{
				const auto i = static_cast<std::size_t>(coat);
				std::call_once(numbered[i],
					[&]
					{
						const Character who = Make(coat);

						if (coat == Coat::Home)
						{
							backs[i] = Art::Bake(who.Body, *GetShape().Back, CrewNumbers(), InParallel);
						}
						else
						{
							backs[i].Color = BakeColors(who.Body, *GetShape().Back, CrewNumbers(), InParallel);
						}
					});
				return backs[i];
			}

		  private:

			int club;
			Part part;
			Shape shape;
			std::once_flag shaped;
			std::array<Baked, CoatCount> baked;
			std::array<Baked, CoatCount> backs;
			std::array<std::once_flag, CoatCount> cooked;
			std::array<std::once_flag, CoatCount> numbered;

		};

		constexpr std::array<const char*, CoreJoints> JointNames{ "Pelvis", "Spine", "Chest", "Neck", "Head", "Jaw", "Lids", "Eye L", "Eye R", "Brow L", "Brow R", "Shoulder L", "Arm L", "Forearm L", "Hand L", "Fingers L",
			"Thumb L", "Shoulder R", "Arm R", "Forearm R", "Hand R", "Fingers R", "Thumb R", "Thigh L", "Shin L", "Foot L", "Toe L", "Thigh R", "Shin R", "Foot R", "Toe R" };

		// The joints as the body was modelled, in the order in which the mesh and the poses count them.
		std::uint32_t AddSkeleton(ModelBuilder& model, const Skeleton& bones)
		{
			std::vector<std::uint32_t> joints;

			for (std::size_t j = 0; j < static_cast<std::size_t>(bones.Count); ++j)
			{
				const int parent = bones.Parent[j];
				const glm::mat4 local = parent < 0 ? bones.Sculpted[j] : bones.Unsculpt[static_cast<std::size_t>(parent)] * bones.Sculpted[j];
				const std::string name = j < JointNames.size() ? JointNames[j] : "Loose " + std::to_string(j - JointNames.size());
				joints.push_back(model.AddNode(name, Swim::AssetBaker::None, glm::vec3(local[3]), glm::normalize(glm::quat_cast(glm::mat3(local))), glm::vec3(1.0f), parent < 0 ? Swim::AssetBaker::None : joints[static_cast<std::size_t>(parent)]));
			}

			return model.AddSkin("Skeleton", std::move(joints));
		}

		void BuildPerson(ModelBuilder& model, Person& person, int club, Part part)
		{
			const Person::Shape& shape = person.GetShape();
			const std::uint32_t skin = AddSkeleton(model, person.Make(Coat::Home).Body.Bones);
			const std::uint32_t worn = model.AddMaterial(GetCastMaterial(club, part, Coat::Home));
			model.SetSkin(model.AddNode("Body", model.AddMesh("Body", shape.Body.Data, worn)), skin);

			if (shape.Back)
			{
				model.SetSkin(model.AddNode("Back", model.AddMesh("Back", shape.Back->Data, model.AddMaterial(GetCastMaterial(club, part, Coat::Home, CrewNumbers().front())))), skin);
			}
		}

		Engine::MaterialAsset Worn(const std::string& color, const std::string& rest)
		{
			Engine::MaterialAsset out;
			out.BaseColor = glm::vec4(1.0f);
			out.Metallic = 1.0f;
			out.Roughness = 1.0f;
			out.Rain = Engine::MaterialRain::Body;
			out.BaseColorTexture.Path = color + " Color.jpg";
			out.SurfaceTexture.Path = rest + " Surface.jpg";
			out.NormalTexture.Path = rest + " Normal.jpg";
			return out;
		}

		// "Textures/Cast/3/Minion Away" for "Materials/Cast/3/Minion Away.swimmat".
		std::string PictureOf(const std::string& material)
		{
			constexpr std::string_view From = "Materials/";
			constexpr std::string_view Ending = ".swimmat";
			return "Textures/" + material.substr(From.size(), material.size() - From.size() - Ending.size());
		}

		void AddPerson(Baker& baker, int club, Part part)
		{
			const auto person = std::make_shared<Person>(club, part);
			const std::string model = GetCastModel(club, part);
			baker.AddModel(model + ".glb", [=](ModelBuilder& into) { BuildPerson(into, *person, club, part); });
			baker.AddText(model + ".swimdata",
				[=]
				{
					const Character who = person->Make(Coat::Home);
					return Dump(MakeBodyAsset(who.Body.Bones, who.Style));
				});

			const std::string home = PictureOf(GetCastMaterial(club, part, Coat::Home));
			baker.AddPhoto(home + " Surface.jpg", [=] { return ToImage(Halved(person->GetBaked(Coat::Home).Surface)); }, PhotoQuality);
			// A captain fills the picture in the menus.
			baker.AddPhoto(home + " Normal.jpg", [=] { return ToImage(part == Part::Captain ? person->GetBaked(Coat::Home).Normal : Halved(person->GetBaked(Coat::Home).Normal)); }, 95);

			if (part == Part::Minion)
			{
				baker.AddPhoto(home + " Back Surface.jpg", [=] { return ToImage(person->GetBacks(Coat::Home).Surface); }, PhotoQuality);
				baker.AddPhoto(home + " Back Normal.jpg", [=] { return ToImage(person->GetBacks(Coat::Home).Normal); }, 95);
			}

			for (const Coat coat : { Coat::Home, Coat::Away, Coat::Evil })
			{
				const std::string path = GetCastMaterial(club, part, coat);
				const std::string color = PictureOf(path);
				Engine::MaterialAsset look = Worn(color, home);

				if (person->Make(coat).Body.Glows)
				{
					// The shirt changes for an away match, and nothing that shines with it.
					const Coat shines = coat == Coat::Away ? Coat::Home : coat;
					const std::string glow = PictureOf(GetCastMaterial(club, part, shines)) + " Glow.jpg";
					look.Emissive = glm::vec3(GlowLevel);
					look.EmissiveTexture.Path = glow;

					if (coat != Coat::Away)
					{
						baker.AddPhoto(glow, [=] { return ToImage(Halved(person->GetBaked(coat).Glow)); }, PhotoQuality);
					}
				}

				AddMaterial(baker, path, look);
				baker.AddPhoto(color + " Color.jpg", [=] { return ToImage(person->GetBaked(coat).Color.front()); }, PhotoQuality);

				for (std::size_t k = 0; part == Part::Minion && k < CrewNumbers().size(); ++k)
				{
					const std::string back = GetCastMaterial(club, part, coat, CrewNumbers()[k]);
					AddMaterial(baker, back, Worn(PictureOf(back), home + " Back"));
					baker.AddPhoto(PictureOf(back) + " Color.jpg", [=] { return ToImage(person->GetBacks(coat).Color[k]); }, PhotoQuality);
				}
			}
		}

		// --- The ball and the ice ---------------------------------------------------------------------

		// For any club: only the colour differs.
		class BallPaint
		{

		  public:

			const BallModel& Get()
			{
				std::call_once(once, [this] { ball = MakeBall(0, InParallel); });
				return ball;
			}

		  private:

			BallModel ball;
			std::once_flag once;

		};

		void AddBall(Baker& baker)
		{
			const auto plain = std::make_shared<BallPaint>();
			const auto picture = [](const BallModel& ball, const std::vector<std::uint8_t>& texels)
			{
				Image out;
				out.Width = static_cast<std::uint32_t>(ball.Width);
				out.Height = static_cast<std::uint32_t>(ball.Height);
				out.Rgba = texels;
				return out;
			};
			const std::string base = "Textures/Cast/Ball";
			baker.AddModel(BallFile,
				[=](ModelBuilder& model)
				{
					const std::uint32_t skin = model.AddSkin("Skeleton", { model.AddNode("Middle") });
					model.SetSkin(model.AddNode("Ball", model.AddMesh("Ball", plain->Get().Mesh, model.AddMaterial(GetBallMaterial(0)))), skin);
				});
			baker.AddPhoto(base + " Surface.jpg", [=] { return picture(plain->Get(), plain->Get().Surface); }, PhotoQuality);
			baker.AddPhoto(base + " Normal.jpg", [=] { return picture(plain->Get(), plain->Get().Normal); }, 95);
			baker.AddPhoto(base + " Glow.jpg",
				[=]
				{
					// How bright, kept the way colours are.
					std::vector<std::uint8_t> glow = plain->Get().Glow;

					for (std::uint8_t& value : glow)
					{
						value = static_cast<std::uint8_t>(std::lround(std::pow(static_cast<float>(value) / 255.0f, 1.0f / 2.2f) * 255.0f));
					}

					return picture(plain->Get(), glow);
				});

			for (int club = 0; club < TeamCount; ++club)
			{
				const std::string path = GetBallMaterial(club);
				Engine::MaterialAsset look = Worn(PictureOf(path), base);
				look.EmissiveTexture.Path = base + " Glow.jpg"; // Black until it is hot.
				AddMaterial(baker, path, look);
				baker.AddPhoto(PictureOf(path) + " Color.jpg",
					[=]
					{
						const auto ball = MakeBall(club, InParallel);
						return picture(ball, ball.Color);
					});
			}
		}

		void AddIce(Baker& baker)
		{
			baker.AddModel(IceFile,
				[](ModelBuilder& model)
				{
					const Skinned block = MakeSkin(MakeIceBlock(), 512, 2600);
					model.AddNode("Ice", model.AddMesh("Ice", block.Data.Mesh, model.AddMaterial(IceMaterial)));
				});
		}

	} // namespace

	void AddCast(Baker& baker)
	{
		for (int club = 0; club < TeamCount; ++club)
		{
			for (const Part part : { Part::Captain, Part::Minion, Part::Keeper })
			{
				AddPerson(baker, club, part);
			}
		}

		AddBall(baker);
		AddIce(baker);
	}

} // namespace SuperStrikers::Bake
