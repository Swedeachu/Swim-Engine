#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Tools/AssetCompiler/IntermediateModel.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// For the programs with which a project makes its own assets: code that builds a shape, paints a
// picture or works out a sound runs once, on the machine of whoever makes the game, and what
// comes out is a file in the project's Assets like any other. The game only loads files.
//
//   // Tools/Bake/Main.cpp, with swim_add_game_baker(MyGame SOURCES Tools/Bake/Main.cpp)
//   void Bake(Swim::AssetBaker::Baker& baker)
//   {
//       baker.AddModel("Models/Crate.glb", [](Swim::AssetBaker::ModelBuilder& model)
//       {
//           const auto wood = model.AddMaterial("Materials/Wood.swimmat");
//           model.AddNode("Crate", model.AddMesh("Crate", MakeCrate(), wood));
//       });
//       baker.AddPicture("Textures/Wood.png", [] { return PaintWood(); });
//   }
namespace Swim::AssetBaker
{

	inline constexpr std::uint32_t None = 0xffffffffu;

	// What a glTF file is made from. Units are metres, +Y up; the first axis of a texture goes right,
	// the second down.
	class ModelBuilder
	{

	  public:

		// `name`: a material file of the project ("Materials/Wood.swimmat") that the engine is to use,
		// or any other. The colours are what other programs show.
		std::uint32_t AddMaterial(std::string name, const glm::vec4& color = glm::vec4(0.6f, 0.6f, 0.6f, 1.0f), float metallic = 0.0f, float roughness = 0.6f,
			const glm::vec3& emissive = glm::vec3(0.0f));

		// The material itself, for what AddMaterial does not say.
		AssetCompiler::SourceMaterial& GetMaterial(std::uint32_t material);

		// A picture inside the file. Returns the texture, for a SourceMaterial.
		std::uint32_t AddTexture(std::string name, const Tooling::Image& image, bool repeat = true);

		std::uint32_t AddMesh(std::string name, const Engine::ProceduralMeshes::MeshData& mesh, std::uint32_t material = None);

		std::uint32_t AddMesh(std::string name, const Engine::ProceduralMeshes::SkinnedMeshData& mesh, std::uint32_t material = None);

		// Another part of the mesh, with its own material.
		void AddPart(std::uint32_t mesh, const Engine::ProceduralMeshes::MeshData& part, std::uint32_t material);

		// `mesh`: None for one that only holds others.
		std::uint32_t AddNode(std::string name, std::uint32_t mesh = None, const glm::vec3& position = glm::vec3(0.0f),
			const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f), const glm::vec3& scale = glm::vec3(1.0f), std::uint32_t parent = None);

		// The skeleton whose joints are these nodes, in the order that the mesh counts them. Bound
		// as they stand now.
		std::uint32_t AddSkin(std::string name, std::vector<std::uint32_t> joints);

		void SetSkin(std::uint32_t node, std::uint32_t skin);

		// Rotations over time for some of the nodes.
		struct Turn
		{
			std::uint32_t Node = 0;
			std::vector<glm::quat> Keys; // One for each time.
		};

		struct Move
		{
			std::uint32_t Node = 0;
			std::vector<glm::vec3> Keys;
		};

		void AddAnimation(std::string name, const std::vector<float>& times, const std::vector<Turn>& turns, const std::vector<Move>& moves = {});

		const AssetCompiler::IntermediateModel& GetModel() const { return model; }

		// Large meshes many times smaller in the file, for tracks, terrain and buildings; not exact
		// (GlbWriteOptions::Compress says how much). Pieces that are to meet without a gap though they lie
		// in different nodes need nodes at multiples of 1/256 m.
		void SetCompressed(bool value) { compressed = value; }

		bool IsCompressed() const { return compressed; }

	  private:

		AssetCompiler::IntermediateModel model;
		bool compressed = false;

	};

	// Mono or stereo, -1..1, interleaved.
	struct Sound
	{
		std::vector<float> Samples;
		std::uint32_t Rate = 44100;
		std::uint32_t Channels = 1;
	};

	// A 16-bit .wav file.
	std::vector<std::byte> WriteWav(const Sound& sound);

	enum class BakeState : std::uint8_t
	{
		Same,	 // As it was.
		Written, // New, or made anew.
		Kept,	 // Somebody has changed the file since it was baked: it is theirs, and stays.
		Failed,
	};

	struct BakeResult
	{
		std::string Path;
		BakeState State = BakeState::Same;
		std::string Error;
		std::size_t Bytes = 0;
	};

	struct BakeOptions
	{
		std::vector<std::string> Only; // Paths, with * and ?. Empty: everything.
		bool Overwrite = false;		   // Files changed by hand too.
		bool Check = false;			   // Writes nothing: Written says what would be.
		std::function<void(const BakeResult&)> Report; // As each is done; one at a time, from any thread.
	};

	// What a project bakes, by path in its Assets folder. Each is made on a helper thread, several
	// at a time, and only when it is asked for: the functions must not touch what they share.
	class Baker
	{

	  public:

		// `record`: the file that remembers what was baked, by which a change made by hand is told
		// from an old one. It belongs into version control.
		Baker(std::filesystem::path assets, std::filesystem::path record) : assets(std::move(assets)), record(std::move(record)) {}

		void AddModel(std::string path, std::function<void(ModelBuilder&)> make);

		// A folder of models, one file for each node without a parent (and what hangs on it), named
		// after it: "Models/Boats/Tug.glb". The game reads the folder like one file with them all
		// (SceneContent::GetKit("Models/Boats")), and people open one model at a time. Files made
		// before and not any more are deleted, unless somebody has changed them.
		void AddModelFolder(std::string folder, std::function<void(ModelBuilder&)> make);

		void AddPicture(std::string path, std::function<Tooling::Image()> make);

		// A .jpg: for pictures with grain in them, which are many times larger as .png. No alpha.
		void AddPhoto(std::string path, std::function<Tooling::Image()> make, int quality = 92);

		void AddSound(std::string path, std::function<Sound()> make);

		void AddText(std::string path, std::function<std::string()> make);

		// Any file, as its bytes. Throwing std::exception fails it.
		void AddFile(std::string path, std::function<std::vector<std::byte>()> make);

		const std::filesystem::path& GetAssets() const { return assets; }

		std::vector<std::string> GetPaths() const;

		// In the order of the paths. What the record has and nobody bakes any more is not touched;
		// GetLeftOver names it.
		std::vector<BakeResult> Run(const BakeOptions& options = {});

		std::vector<std::string> GetLeftOver() const;

	  private:

		std::map<std::string, std::string> ReadRecord() const; // Hashes by path.

		void OpenFolders(const std::vector<std::string>& only) const; // Finds out what is in them.

		std::filesystem::path assets;
		std::filesystem::path record;
		mutable std::map<std::string, std::function<std::vector<std::byte>()>> items;
		mutable std::map<std::string, std::function<void(ModelBuilder&)>> folders; // Not yet opened.
		mutable std::vector<std::string> opened;

	};

	// The program around a project's Bake function: --list, --check, --overwrite and paths.
	int RunBaker(int argc, char** argv, const std::filesystem::path& project, void (*bake)(Baker&));

} // namespace Swim::AssetBaker
