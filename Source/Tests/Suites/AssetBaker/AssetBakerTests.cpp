#include "Tests/Framework/Test.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Tools/AssetBaker/AssetBaker.h"
#include "Tools/AssetBaker/AssetRecipe.h"
#include "Tools/AssetCompiler/StaticModelCompiler.h"
#include "Tools/AssetCompiler/GltfImporter.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>

namespace
{

	using namespace Swim::AssetBaker;

	struct ScratchFolder
	{
		explicit ScratchFolder(const char* name) : Path(std::filesystem::temp_directory_path() / name) { std::filesystem::remove_all(Path); }

		~ScratchFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
		}

		Baker MakeBaker() const { return { Path / "Assets", Path / "Baked.json" }; }

		std::string Read(const char* file) const
		{
			std::ifstream in(Path / "Assets" / file, std::ios::binary);
			return { std::istreambuf_iterator<char>(in), {} };
		}

		void Write(const char* file, const char* text) const
		{
			std::ofstream(Path / "Assets" / file, std::ios::binary | std::ios::trunc) << text;
		}

		std::filesystem::path Path;
	};

	SWIM_TEST("AssetBaker", "A folder of models has a file for each")
	{
		const ScratchFolder folder("swim_baker_folder");
		bool raft = true;
		int made = 0;
		const auto bake = [&](BakeOptions options = {})
		{
			Baker baker = folder.MakeBaker();
			baker.AddModelFolder("Models/Boats",
				[&](ModelBuilder& model)
				{
					++made;
					const auto wood = model.AddMaterial("Materials/Wood.swimmat");
					const auto steel = model.AddMaterial("Materials/Steel.swimmat");
					const auto box = Engine::ProceduralMeshes::MakeBox();
					const auto tug = model.AddNode("Tug", model.AddMesh("Hull", box, steel), glm::vec3(0.0f, 2.0f, 0.0f));
					model.AddNode("Mast", model.AddMesh("Mast", box, wood), glm::vec3(0.0f, 1.0f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), tug);

					if (raft)
					{
						model.AddNode("Raft", model.AddMesh("Raft", box, wood));
					}
				});
			baker.AddText("Notes/A.txt", [] { return std::string("a"); });
			return baker.Run(options);
		};
		auto results = bake();
		SWIM_REQUIRE(results.size() == 3);
		const auto open = [&](const char* name)
		{
			return Swim::AssetCompiler::GltfImporter().Import(folder.Path / "Assets" / "Models" / "Boats" / name);
		};
		const auto tug = open("Tug.glb");
		SWIM_REQUIRE(static_cast<bool>(tug));
		SWIM_CHECK_EQUAL(tug.Model.Nodes.size(), std::size_t{ 2 });
		SWIM_CHECK_EQUAL(tug.Model.Materials.size(), std::size_t{ 2 });
		const auto one = open("Raft.glb");
		SWIM_REQUIRE(static_cast<bool>(one));
		SWIM_CHECK_EQUAL(one.Model.Nodes.size(), std::size_t{ 1 });
		SWIM_REQUIRE(one.Model.Materials.size() == 1); // Not the steel it does not use.
		SWIM_CHECK(one.Model.Materials[0].Name == "Materials/Wood.swimmat");

		// Asked for something else, the folder is not even looked into.
		made = 0;
		SWIM_CHECK_EQUAL(bake({ .Only = { "Notes/*" } }).size(), std::size_t{ 1 });
		SWIM_CHECK_EQUAL(made, 0);
		SWIM_CHECK_EQUAL(bake({ .Only = { "Models/Boats/Tug.glb" } }).size(), std::size_t{ 1 });

		// One that is no longer made goes; the rest stays as it was.
		raft = false;
		results = bake();
		SWIM_CHECK_EQUAL(results.size(), std::size_t{ 2 });
		SWIM_CHECK(!std::filesystem::exists(folder.Path / "Assets" / "Models" / "Boats" / "Raft.glb"));
		SWIM_CHECK(std::all_of(results.begin(), results.end(), [](const BakeResult& result) { return result.State == BakeState::Same; }));
	}

	SWIM_TEST("AssetBaker", "Files are made once and again only when they change")
	{
		const ScratchFolder folder("swim_baker_once");
		std::string text = "one";
		const auto bake = [&]
		{
			Baker baker = folder.MakeBaker();
			baker.AddText("Notes/A.txt", [&text] { return text; });
			baker.AddText("Notes/B.txt", [] { return std::string("b"); });
			return baker.Run();
		};
		auto results = bake();
		SWIM_REQUIRE(results.size() == 2);
		SWIM_CHECK(results[0].State == BakeState::Written && results[1].State == BakeState::Written);
		SWIM_CHECK(folder.Read("Notes/A.txt") == "one");
		results = bake();
		SWIM_CHECK(results[0].State == BakeState::Same && results[1].State == BakeState::Same);
		text = "two";
		results = bake();
		SWIM_CHECK(results[0].State == BakeState::Written && results[1].State == BakeState::Same);
		SWIM_CHECK(folder.Read("Notes/A.txt") == "two");
	}

	SWIM_TEST("AssetBaker", "A file that somebody changed is theirs")
	{
		const ScratchFolder folder("swim_baker_hand");
		Baker baker = folder.MakeBaker();
		baker.AddText("A.txt", [] { return std::string("baked"); });
		baker.Run();
		folder.Write("A.txt", "by hand");
		SWIM_CHECK(baker.Run()[0].State == BakeState::Kept);
		SWIM_CHECK(folder.Read("A.txt") == "by hand");
		SWIM_CHECK(baker.Run({ .Overwrite = true })[0].State == BakeState::Written);
		SWIM_CHECK(folder.Read("A.txt") == "baked");

		// One that was there before anything was baked is somebody's as well.
		folder.Write("B.txt", "older");
		baker.AddText("B.txt", [] { return std::string("baked"); });
		SWIM_CHECK(baker.Run()[1].State == BakeState::Kept);
		SWIM_CHECK(folder.Read("B.txt") == "older");
	}

	SWIM_TEST("AssetBaker", "Some of them, checks, failures and what is left over")
	{
		const ScratchFolder folder("swim_baker_some");
		Baker baker = folder.MakeBaker();
		baker.AddText("Models/A.txt", [] { return std::string("a"); });
		baker.AddText("Sounds/B.txt", [] { return std::string("b"); });
		baker.AddText("Sounds/C.txt", []() -> std::string { throw std::runtime_error("no wind"); });
		auto results = baker.Run({ .Only = { "Sounds/*" }, .Check = true });
		SWIM_REQUIRE(results.size() == 2);
		SWIM_CHECK(results[0].State == BakeState::Written && !std::filesystem::exists(folder.Path));
		results = baker.Run({ .Only = { "Sounds/*" } });
		SWIM_CHECK(results[0].State == BakeState::Written);
		SWIM_CHECK(results[1].State == BakeState::Failed && results[1].Error == "no wind");
		SWIM_CHECK(!std::filesystem::exists(folder.Path / "Assets/Models"));
		Baker later = folder.MakeBaker();
		SWIM_REQUIRE(later.GetLeftOver().size() == 1);
		SWIM_CHECK(later.GetLeftOver()[0] == "Sounds/B.txt");
		SWIM_CHECK_THROWS(baker.AddText("Models/A.txt", [] { return std::string(); }), std::invalid_argument);
		SWIM_CHECK_THROWS(baker.AddText("../A.txt", [] { return std::string(); }), std::invalid_argument);
	}

	SWIM_TEST("AssetBaker", "A model with a skeleton is a file the engine reads")
	{
		const ScratchFolder folder("swim_baker_model");
		Baker baker = folder.MakeBaker();
		const auto column = Engine::ProceduralMeshes::MakeSkinnedColumn(0.2f, 2.0f, 2, 6, 2);
		baker.AddModel("Column.glb",
			[&column](ModelBuilder& model)
			{
				const auto paint = model.AddMaterial("Materials/Paint.swimmat", { 1.0f, 0.0f, 0.0f, 1.0f });
				const auto lower = model.AddNode("Lower");
				const auto upper = model.AddNode("Upper", None, { 0.0f, 1.0f, 0.0f }, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), lower);
				const auto skin = model.AddSkin("Column", { lower, upper });
				model.SetSkin(model.AddNode("Body", model.AddMesh("Body", column, paint)), skin);
				model.AddAnimation("Bend", { 0.0f, 1.0f }, { { upper, { glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::angleAxis(1.0f, glm::vec3(1.0f, 0.0f, 0.0f)) } } });
			});
		const auto results = baker.Run();
		SWIM_REQUIRE_MESSAGE(results[0].State == BakeState::Written, results[0].Error);
		const auto read = Swim::AssetCompiler::GltfImporter{}.Import(folder.Path / "Assets/Column.glb");
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(read), read.Error.Message);
		SWIM_REQUIRE(read.Model.Skins.size() == 1 && read.Model.Meshes.size() == 1 && read.Model.Animations.size() == 1);
		SWIM_CHECK(read.Model.Materials[0].Name == "Materials/Paint.swimmat");
		SWIM_CHECK(read.Model.Meshes[0].Primitives[0].Vertices.size() == column.Mesh.Vertices.size());
		SWIM_CHECK(std::abs(read.Model.Skins[0].InverseBindMatrices[1][13] + 1.0f) < 1e-6f);
	}

	SWIM_TEST("AssetBaker", "A cooked model names the project's material files")
	{
		const ScratchFolder folder("swim_baker_cooked");
		Baker baker = folder.MakeBaker();
		baker.AddModel("Models/Kit.glb",
			[](ModelBuilder& model)
			{
				const auto wood = model.AddMaterial("Materials/City/Old Wood.swimmat");
				const auto plain = model.AddMaterial("Plain");
				const auto box = model.AddMesh("Box", Engine::ProceduralMeshes::MakeBox(), wood);
				model.AddPart(box, Engine::ProceduralMeshes::MakeSphere(0.5f, 64, 32), plain);
				model.AddNode("Left", box, { -2.0f, 0.0f, 0.0f });
				model.AddNode("Right", box, { 2.0f, 0.0f, 0.0f });
			});
		SWIM_REQUIRE(baker.Run()[0].State == BakeState::Written);
		const auto read = Swim::AssetCompiler::GltfImporter{}.Import(folder.Path / "Assets/Models/Kit.glb");
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(read), read.Error.Message);
		const auto compiled = Swim::AssetCompiler::StaticModelCompiler{}.Compile(read.Model, "Project/Models/Kit.glb", {});
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(compiled), compiled.Error.Message);
		Engine::CookedFiles cooked;

		for (const auto& asset : compiled.Assets)
		{
			cooked.Files.push_back(asset.Bytes);
		}

		const auto files = Engine::GetModelMaterialFiles(cooked.Files);
		SWIM_REQUIRE(files.size() == 1);
		SWIM_CHECK(files[0] == "Materials/City/Old Wood.swimmat");
		std::string error;
		SWIM_CHECK(Engine::PrepareModel(cooked.Files, {}, error) != nullptr);
		SWIM_CHECK(Engine::PrepareModel(cooked.Files, { .KeepNodes = true, .KeepGeometry = true }, error) != nullptr);
		SWIM_CHECK(error.empty());
		const std::vector<std::vector<std::byte>> broken{ std::vector<std::byte>(64) };
		SWIM_CHECK(Engine::PrepareModel(broken, {}, error) == nullptr);
		SWIM_CHECK(!error.empty());
	}

	SWIM_TEST("AssetBaker", "Sounds are plain wav files")
	{
		const auto bytes = WriteWav({ { 0.0f, 1.0f, -1.0f, 2.0f }, 22050, 2 });
		SWIM_REQUIRE(bytes.size() == 44 + 8);
		SWIM_CHECK(bytes[0] == std::byte{ 'R' } && bytes[22] == std::byte{ 2 });
		SWIM_CHECK(bytes[46] == std::byte{ 0xff } && bytes[47] == std::byte{ 0x7f });
		SWIM_CHECK(bytes[48] == std::byte{ 0x01 } && bytes[49] == std::byte{ 0x80 });
		SWIM_CHECK(bytes[50] == std::byte{ 0xff } && bytes[51] == std::byte{ 0x7f });
		SWIM_CHECK_THROWS(WriteWav({ { 0.0f }, 22050, 2 }), std::invalid_argument);
	}

	Swim::Tooling::Json ShapeRecipe(const std::string& shape)
	{
		return Swim::Tooling::Json::Parse(R"({"materials":[{"name":"Paint"}],"pieces":[{"name":"One","shapes":[)" + shape + "]}]}");
	}

	SWIM_TEST("AssetRecipe", "Every shape is closed and faces outward")
	{
		for (const char* shape : { R"({"shape":"box","size":[1,2,3]})", R"({"shape":"box","size":[1,2,3],"bevel":0.1})", R"({"shape":"sphere"})",
				 R"({"shape":"capsule","radius":0.2,"height":1})", R"({"shape":"cylinder","bevel":0.05})", R"({"shape":"cylinder","topRadius":0})",
				 R"({"shape":"torus"})", R"({"shape":"lathe","profile":[[0,0],[0.5,0],[0.3,1],[0,1]]})",
				 R"({"shape":"extrude","outline":[[0,0],[0,1],[0.3,0.3],[1,0]],"depth":0.5,"bevel":0.02})",
				 R"({"shape":"tube","path":[[0,0,0],[0,1,0],[1,1,0],[1,1,1]],"radius":0.1})",
				 R"({"shape":"tube","path":[[0,0,0],[1,0,0],[1,0,1],[0,0.3,1]],"radius":0.1,"closed":true})",
				 R"({"shape":"mesh","points":[[0,0,0],[1,0,0],[0,1,0],[0,0,1]],"faces":[[0,2,1],[0,1,3],[0,3,2],[1,2,3]]})",
				 R"({"shape":"box","position":[2,0,0],"mirror":"x","scale":[1,-1,2],"copies":{"count":3,"step":[0,0,4]}})" })
		{
			ModelBuilder model;
			const ModelSummary summary = BuildModel(model, ShapeRecipe(shape));
			SWIM_CHECK(summary.Triangles > 0 && summary.Pieces == 1);
			const auto& part = model.GetModel().Meshes[0].Primitives[0];
			float volume = 0.0f;
			std::map<std::array<int, 6>, int> edges;

			for (std::size_t i = 0; i + 2 < part.Indices.size(); i += 3)
			{
				std::array<glm::vec3, 3> p;
				std::array<std::array<int, 3>, 3> rounded;

				for (std::size_t k = 0; k < 3; ++k)
				{
					const auto& vertex = part.Vertices[part.Indices[i + k]];
					p[k] = { vertex.Position[0], vertex.Position[1], vertex.Position[2] };
					const float length = std::hypot(vertex.Normal[0], vertex.Normal[1], vertex.Normal[2]);
					SWIM_CHECK(std::abs(length - 1.0f) < 0.01f);

					for (int c = 0; c < 3; ++c)
					{
						rounded[k][static_cast<std::size_t>(c)] = static_cast<int>(std::lround(p[k][c] * 10000.0f));
					}
				}

				volume += glm::dot(p[0], glm::cross(p[1], p[2])) / 6.0f;

				for (std::size_t k = 0; k < 3; ++k)
				{
					const auto &a = rounded[k], &b = rounded[(k + 1) % 3];
					++edges[{ a[0], a[1], a[2], b[0], b[1], b[2] }];
					--edges[{ b[0], b[1], b[2], a[0], a[1], a[2] }];
				}
			}

			SWIM_CHECK_MESSAGE(volume > 0.0f, std::string(shape) + " is inside out");
			SWIM_CHECK_MESSAGE(std::all_of(edges.begin(), edges.end(), [](const auto& edge) { return edge.second == 0; }), std::string(shape) + " has a hole");
		}
	}

	SWIM_TEST("AssetRecipe", "Pieces hang on each other, and mistakes are named")
	{
		ModelBuilder model;
		const auto summary = BuildModel(model, Swim::Tooling::Json::Parse(R"({"pieces":[{"name":"Post","position":[0,1,0],"shapes":[{"shape":"box"}]},
			{"name":"Lamp","parent":"Post","position":[0,2,0],"shapes":[{"shape":"box"}]}]})"));
		SWIM_CHECK(summary.Pieces == 2 && std::abs(summary.High.y - 3.5f) < 1.0e-4f && std::abs(summary.Low.y - 0.5f) < 1.0e-4f);
		SWIM_CHECK(model.GetModel().Nodes[1].Parent == 0);

		for (const char* wrong : { R"({"shape":"cube"})", R"({"shape":"box","radius":1})", R"({"shape":"box","size":[1,1]})", R"({"shape":"box","material":"Wood"})",
				 R"({"shape":"sphere","segments":100000})", R"({"shape":"mesh","points":[[0,0,0],[1,0,0],[0,1,0]],"faces":[[0,1,7]]})",
				 R"({"shape":"tube","path":[[0,0,0],[0,0,0]]})" })
		{
			ModelBuilder other;
			SWIM_CHECK_THROWS(BuildModel(other, ShapeRecipe(wrong)), std::invalid_argument);
		}
	}

	SWIM_TEST("AssetRecipe", "Pictures are painted in layers")
	{
		const auto paint = [](const char* recipe) { return BuildPicture(Swim::Tooling::Json::Parse(recipe)); };
		const auto image = paint(R"({"size":[64,32],"layers":[{"kind":"fill","color":[1,0,0]},{"kind":"rect","at":[0,0],"size":[32,32],"color":[0,0,1]},
			{"kind":"circle","at":[48,16],"radius":4,"blend":"erase"}]})");
		SWIM_REQUIRE(image.Width == 64 && image.Height == 32 && image.IsValid());
		const auto at = [&image](std::size_t x, std::size_t y) { return &image.Rgba[(y * 64 + x) * 4]; };
		SWIM_CHECK(at(10, 10)[0] == 0 && at(10, 10)[2] == 255 && at(10, 10)[3] == 255);
		SWIM_CHECK(at(60, 2)[0] == 255 && at(60, 2)[2] == 0);
		SWIM_CHECK(at(48, 16)[3] == 0);

		for (const char* kind : { "gradient", "noise", "checker", "stripes", "bricks", "spots" })
		{
			const std::string recipe = R"({"size":[64,64],"background":[0.2,0.2,0.2,1],"output":"normal","layers":[{"kind":")" + std::string(kind) + "\"}]}";
			SWIM_CHECK(paint(recipe.c_str()).IsValid());
		}

		SWIM_CHECK_THROWS(paint(R"({"size":[64,64],"layers":[{"kind":"dots"}]})"), std::invalid_argument);
		SWIM_CHECK_THROWS(paint(R"({"size":[64000,64],"layers":[{"kind":"fill"}]})"), std::invalid_argument);
		SWIM_CHECK_THROWS(paint(R"({"size":[64,64],"layers":[{"kind":"noise","cells":[2,2]}]})"), std::invalid_argument);
	}

} // namespace
