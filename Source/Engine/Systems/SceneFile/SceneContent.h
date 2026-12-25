#pragma once

#include "Engine/IO/Pack.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Scene/ModelImporter/ModelImport.h"

#include <array>
#include <cstdint>
#include <vector>
#include <span>
#include <memory>
#include <set>
#include <cstddef>
#include <atomic>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Swim::Assets
{

	struct SassetDecodedAsset;
	class AssetSystem;

}

namespace Engine
{

	class DataAssets;
	class ProjectFiles;
	struct MeshShape;
	struct RenderServices;

	// A material file (.swimmat): the fields of this struct as text, so that it diffs and merges.
	enum class MaterialPattern : std::uint8_t
	{
		None,
		Checker,
		Grid, // Lines on the base colour.
	};

	enum class MaterialSurface : std::uint8_t
	{
		Opaque,
		Transparent,
		CutOut, // Nothing where the picture's alpha is below AlphaCutoff: leaves, wire, signs.
	};

	enum class MaterialSampling : std::uint8_t
	{
		Smooth,
		Pixels, // Pixel art: hard edges between texels.
		Atlas,	// Its pictures are many small ones side by side, which must not run into each other.
	};

	enum class MaterialRain : std::uint8_t // SurfaceRain, in its order.
	{
		None,
		World,
		Body,
	};

	enum class MaterialKind : std::uint8_t
	{
		Standard,
		Water,	  // Moving water: MaterialDesc::Water.
		Land,	  // Ground whose tile never shows repeating: MaterialDesc::LandTile.
		CarPaint, // MaterialDesc::CarPaint.
	};

	struct MaterialAsset
	{
		glm::vec4 BaseColor{ 0.6f, 0.6f, 0.6f, 1.0f }; // Linear.
		float Metallic = 0.0f;
		float Roughness = 0.6f;
		glm::vec3 Emissive{ 0.0f };
		float EmissiveStrength = 1.0f;
		MaterialSurface Surface = MaterialSurface::Opaque;
		bool DoubleSided = false;
		MaterialPattern Pattern = MaterialPattern::None;
		glm::vec4 PatternColor{ 0.2f, 0.2f, 0.2f, 1.0f };
		int PatternCells = 8; // Across the mesh's texture.
		AssetPath BaseColorTexture; // Times the base colour.
		AssetPath NormalTexture;
		float NormalStrength = 1.0f;
		AssetPath SurfaceTexture; // glTF's: occlusion red, roughness green, metal blue.
		AssetPath EmissiveTexture; // Times the emissive colour.
		float AlphaCutoff = 0.5f; // CutOut.
		bool Unlit = false;		  // Shows its emissive colour alone.
		MaterialSampling Sampling = MaterialSampling::Smooth;
		MaterialRain Rain = MaterialRain::None;
		float OcclusionStrength = 1.0f;
		MaterialKind Kind = MaterialKind::Standard;
		float WaterFlow = 0.0f;		  // Water: metres per second.
		float LandTile = 8.0f;		  // Land: metres.
		glm::vec4 PaintEdge{ 0.0f };  // CarPaint: the colour where a panel turns away.
		float PaintFlake = 0.0f;	  // CarPaint: how much metal flake.
	};

	// What a file is cooked for: a picture is compressed differently as a colour than as numbers.
	enum class CookUse : std::uint8_t
	{
		Model,
		Color,
		Data, // Metal, roughness, occlusion.
		Normal,
		CutOut, // A colour whose small copies cover as much as the picture does: leaves, wire, fur.
		Sky,	// SceneContent::SetSkyPicture.
	};

	// A model or picture as the engine loads it: .sasset files in the order to publish them, the
	// asset itself last. One blob for a pack: JoinCooked, SplitCooked.
	struct CookedFiles
	{
		std::vector<std::vector<std::byte>> Files;
		std::string Error; // Why there are none.
	};

	// Reads and cooks a file of an Assets folder; what `cooked` has of it and is current is
	// taken from there. Any thread. Can take seconds for a large file seen for the first time.
	CookedFiles CookAsset(const std::filesystem::path& assets, const std::filesystem::path& cooked, const std::string& assetPath, CookUse use);

	// Its name in a pack: "Assets/Models/Car.glb.model".
	std::string GetCookedName(std::string_view assetPath, CookUse use);

	std::vector<std::byte> JoinCooked(const CookedFiles& files);

	CookedFiles SplitCooked(std::span<const std::byte> bytes);

	// The same without copies: the files are parts of `bytes`. Returns why there are none.
	std::string SplitCooked(std::span<const std::byte> bytes, std::vector<std::span<const std::byte>>& files);

	// One node of a model file that holds several things for code to place: a car's wheel, a
	// goal's net, one of a crowd's bodies.
	struct ModelPiece
	{
		struct Skinned
		{
			std::string Mesh; // SkinnedMeshRenderer::Mesh; its vertices are in the model's space.
			std::uint32_t MaterialSet = 0;
			std::uint32_t JointCount = 0;
		};

		std::string Name;
		glm::mat4 Rest{ 1.0f }; // Where the file has it.
		std::vector<MeshRendererPart> Parts; // In the node's own space, one for each material.
		std::vector<Skinned> Skins;
		std::vector<std::shared_ptr<const ProceduralMeshes::MeshData>> Geometry; // As Parts, when asked for.
		glm::vec3 BoundsMin{ 0.0f };
		glm::vec3 BoundsMax{ 0.0f };
	};

	struct ModelKit
	{
		std::vector<ModelPiece> Pieces;

		// Null when the file has no node of the name.
		const ModelPiece* Find(std::string_view name) const;
	};

	// The asset files of a project as its scenes use them: material files become material sets,
	// model files imported models. Everything is made once per path and kept until Clear. Models
	// and pictures are read and cooked on helper threads: what uses them shows them once they
	// are there. Main thread only.
	class SceneContent
	{

	  public:

		explicit SceneContent(const TypeRegistry& types);

		~SceneContent();

		// The project's Assets folder. Another one drops what was made from the last. `cooked`:
		// where cooked files are kept (empty: "Cooked" in the Assets folder).
		void SetRoot(std::filesystem::path folder, std::filesystem::path cooked = {});

		const std::filesystem::path& GetRoot() const { return root; }

		// An exported game: everything comes from its pack, cooked ahead.
		void SetPack(std::shared_ptr<const Swim::IO::PackReader> value);

		// Without a job system files are read where they are asked for.
		void SetServices(RenderServices* render, Swim::Assets::AssetSystem* assets, Swim::Jobs::JobSystem* jobs = nullptr);

		RenderServices* GetRender() const { return render; }

		// What the names of its meshes, textures and materials begin with ("Project/"). Another one
		// for content that is read and released beside what a scene shows (the editor's
		// thumbnails): neither replaces nor drops what the other has. Before anything is read.
		void SetNamePrefix(std::string value) { prefix = std::move(value); }

		// All files of the project or pack, for game code that opens its own. The same object as
		// long as they are the same.
		const std::shared_ptr<const ProjectFiles>& GetFiles() const { return files; }

		// The project's data assets (Project/DataAssets.h).
		DataAssets& GetData() { return *data; }

		// Empty when the path leaves the Assets folder.
		std::filesystem::path Resolve(std::string_view assetPath) const;

		// The fields of a small text asset; `error` says why there are none.
		std::optional<ValueObject> LoadFields(std::string_view assetPath, std::string* error = nullptr) const;

		// The same, but what SetFields gave comes first: what a game should read.
		std::optional<ValueObject> GetFields(std::string_view assetPath, std::string* error = nullptr) const;

		// Other fields than the file has, for a small text asset that is being edited.
		void SetFields(std::string_view assetPath, const ValueObject& fields);

		// The material set for a material file ("" and files that cannot be read: plain grey).
		std::uint32_t GetMaterial(std::string_view assetPath);

		// Shows other fields than the file has (the editor, while they are being changed). What
		// uses the material follows at once.
		void SetMaterial(std::string_view assetPath, const ValueObject& fields);

		// Reads the file again at the next use: a material, a model or a picture.
		void Reload(std::string_view assetPath);

		// A picture file as an interface draws it. None until it is read and on the graphics card
		// (ask again), and when it cannot be read.
		struct Picture
		{
			std::uint32_t Texture = 0; // Bindless.
			std::uint32_t Sampler = 0;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
		};

		std::optional<Picture> GetPicture(std::string_view assetPath);

		// Puts a model's parts under the entity, now or in the Update that finds it read. False
		// (with GetError) when it cannot be shown.
		bool SpawnModel(Scene& scene, entt::entity owner, std::string_view assetPath, float scale);

		// Starts reading a model, so that it is there when a scene shows it.
		void Preload(std::string_view assetPath);

		// A model file's nodes, each on its own, for code to place. Null until it is read (ask
		// again; GetPendingCount counts it) and when it cannot be. Stays where it is until Clear,
		// Reload or Release. `geometry`: with the triangles, for code that bends or measures them.
		// A folder ("Models/Boats") is one kit of all the models in it, there when the last is read.
		const ModelKit* GetKit(std::string_view assetPath, bool geometry = false);

		// What a material file says, for code that makes its own variation of it (a team's
		// colour). False until its pictures are read.
		bool GetMaterialDesc(std::string_view assetPath, MaterialDesc& desc);

		// A picture for a material that is code. Invalid until it is read.
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> GetTexture(std::string_view assetPath, CookUse use);

		// A picture round everything instead of the painted sky: six square faces side by side, right,
		// left, up, down, ahead (-Z) and behind, each as seen from inside. Empty: the painted sky
		// again. True once it is shown; until then what was there stays. It goes with Clear.
		bool SetSkyPicture(std::string_view assetPath);

		// Drops everything under a folder of the Assets folder ("Models/Harbour/"), for a game
		// that leaves a place for good. Nothing may show it any more. What Keep was told of stays.
		void Release(std::string_view folder);

		// What is loaded now stays until Clear, whatever is released: the editor shows its scene
		// again when a game stops, and the game leaves only after that.
		void Keep();

		// Once a frame: puts to use what was read since, a few milliseconds' worth.
		void Update(Scene& scene);

		// Waits for everything that was asked for.
		void Finish(Scene& scene);

		// Files being read, or read and not yet put to use.
		std::size_t GetPendingCount() const;

		std::string GetPendingName() const; // One of them.

		// The model's box, in the space of an entity that shows it at scale 1.
		std::optional<std::pair<glm::vec3, glm::vec3>> GetModelBounds(std::string_view assetPath) const;

		const std::string& GetError() const { return error; }

		// Drops what was made (the renderer went away, another project).
		void Clear();

	  private:

		// Filled by a helper thread.
		struct Reading
		{
			CookedFiles Result;
			std::shared_ptr<PreparedModel> Prepared;
			std::shared_ptr<Swim::Assets::SassetDecodedAsset> Picture;
			std::array<std::vector<std::byte>, 6> Faces; // Of a sky.
			std::uint32_t FaceSize = 0;
			std::atomic<bool> Done = false;
			Swim::Jobs::JobHandle Job;
		};

		struct Material
		{
			std::uint32_t Set = 0;
			bool Loaded = false;
			ValueObject Fields; // As shown.
			MaterialDesc Desc;
			std::vector<std::string> Textures; // Keys of the pictures it uses.
		};

		struct Model
		{
			std::shared_ptr<Reading> Read; // Until it is put to use.
			ImportedModel Imported;
			std::unique_ptr<ModelKit> Kit;
			bool Failed = false;
		};

		struct Texture
		{
			std::shared_ptr<Reading> Read;
			Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> Handle;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
		};

		bool Ready(); // There is a renderer; forgets what belonged to an earlier one.

		std::shared_ptr<Reading> Read(const std::string& assetPath, CookUse use, const ModelPreparation& preparation = {});

		void MakeMaterial(const std::string& name, Material& material, const ValueObject& fields);

		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> GetTexture(const std::string& assetPath, CookUse use, Material& user);

		bool TakeTexture(const std::string& key, Texture& texture); // Once it is read.

		void ShowSky(); // The same.

		bool ImportModel(const std::string& assetPath, Model& model); // Once it is read.

		std::string GetRegisteredName(const std::string& assetPath) const;

		const TypeRegistry& types;
		std::filesystem::path root;
		std::shared_ptr<const ProjectFiles> files;
		std::unique_ptr<DataAssets> data;
		std::filesystem::path cookedFolder;
		std::shared_ptr<const Swim::IO::PackReader> pack;
		RenderServices* render = nullptr;
		Swim::Assets::AssetSystem* assets = nullptr;
		Swim::Jobs::JobSystem* jobs = nullptr;
		std::uint64_t serial = 0; // UiRuntime::GetSerial of the renderer the sets belong to.
		std::map<std::string, Material, std::less<>> materials;
		std::map<std::string, ValueObject, std::less<>> editedFields;
		std::map<std::string, Model, std::less<>> models;
		std::array<std::map<std::string, Model, std::less<>>, 2> kits; // Without and with triangles.
		std::map<std::string, Texture, std::less<>> textures; // By cooked name.
		std::map<std::string, int, std::less<>> versions;	  // Of models that were read again.
		std::set<std::string, std::less<>> kept;			  // Names in the maps above that Release leaves.
		std::string sky;
		std::shared_ptr<Reading> skyReading;
		bool skyShown = false;
		std::string error;
		std::string prefix = "Project/";

	};

	// The entity's box in its own space: its shape or model, else nothing.
	std::optional<std::pair<glm::vec3, glm::vec3>> GetShapeBounds(const Scene& scene, entt::entity entity, const SceneContent* content);

} // namespace Engine
