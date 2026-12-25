#pragma once

#include "Engine/Assets/AssetHandle.h"
#include "Engine/Assets/MeshAsset.h"
#include "Engine/Assets/ModelAsset.h"
#include "Engine/Components/Tags.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Assets
{

	class AssetSystem;

}

namespace Engine
{

	class Scene;
	struct RenderServices;

} // namespace Engine

namespace Engine
{

	// Finds a cooked model (a ".model" root loaded by the development asset bootstrap)
	// whose logical path contains every keyword (case-insensitive). Among matches, paths
	// containing a `prefer` keyword win (earlier keywords rank higher) and paths containing
	// an `avoid` keyword lose. Invalid when nothing matches.
	Swim::Assets::AssetHandle<Swim::Assets::ModelAsset> FindCookedModel(const Swim::Assets::AssetSystem& assets,
		const std::vector<std::string>& keywords, const std::vector<std::string>& prefer = {}, const std::vector<std::string>& avoid = {});

	// A model source file (glTF, glb) cooked and loaded at runtime.
	struct ModelSourceResult
	{
		Swim::Assets::AssetHandle<Swim::Assets::ModelAsset> Model; // Invalid on failure.
		std::string Error;
	};

	// Whether this build can cook model sources at runtime (the development asset pipeline).
	bool CanLoadModelSources();

	// Cooks the folder holding a model source through the development asset pipeline (sources
	// already cooked and unchanged are reused, so a second load is quick) and loads the model;
	// then SpawnCookedModel draws it. Owner thread of the asset system (blocking: cook large
	// files at import, not every frame). Fails with an error when the build has no pipeline.
	// Logical paths are relative to that folder: keep each model in a folder of its own.
	ModelSourceResult LoadModelSource(Swim::Assets::AssetSystem& assets, const std::filesystem::path& file);

	struct ModelPlacement
	{
		// Where the bottom center of the model's bounds lands.
		glm::vec3 Position{ 0.0f };
		// Yaw about +Y, in degrees.
		float YawDegrees = 0.0f;
		// Uniform scale so the longest horizontal extent becomes this long (0 keeps the
		// model's own units).
		float TargetLength = 0.0f;
		std::vector<Engine::TagId> Tags;
	};

	// One drawable group of an imported model (one material; for animated models, one node
	// or skin and one material).
	struct ImportedPart
	{
		static constexpr std::uint32_t None = std::numeric_limits<std::uint32_t>::max();

		std::string Name;
		std::string NodeName; // The node it came from (empty: made of several).
		Swim::Assets::AssetHandle<Swim::Assets::MeshAsset> Mesh;
		std::uint32_t MaterialSet = 0;
		// A node an animation moves: the part's vertices are in that node's space and its
		// entity follows the node (PoseModel). None: static, baked into model space.
		std::uint32_t Node = None;
		// A skinned part: the skin it deforms with (index into the model's skeletons) and the
		// skinned mesh it registered (SkinnedMeshRenderer::Mesh); Mesh is then unused.
		std::uint32_t Skin = None;
		std::string SkinnedMesh;
		std::uint32_t JointCount = 0;
		// The part's model-space transform at rest (identity for static parts).
		glm::mat4 Rest{ 1.0f };
		// Its box, in the space of its vertices.
		glm::vec3 BoundsMin{ 0.0f };
		glm::vec3 BoundsMax{ 0.0f };
		// Its finest triangles, when they were asked for (ModelPreparation::KeepGeometry).
		std::shared_ptr<const ProceduralMeshes::MeshData> Geometry;
	};

	// Animation playback state of an imported model (its clips, node hierarchy and skins).
	struct ModelRig;

	struct ImportedModel
	{
		std::vector<ImportedPart> Parts;
		// The entity transform every part uses (the placement).
		glm::vec3 Position{ 0.0f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		float Scale = 1.0f;
		std::vector<entt::entity> Entities;
		// World-space bounds of the placed model.
		glm::vec3 BoundsMin{ 0.0f };
		glm::vec3 BoundsMax{ 0.0f };
		std::uint32_t Triangles = 0;
		std::uint32_t Materials = 0;
		std::uint32_t Textures = 0;
		// The model's animation clips by name, and their state (null for static models).
		std::vector<std::string> Animations;
		std::shared_ptr<ModelRig> Rig;

		bool Valid() const { return !Parts.empty(); }
	};

	struct ModelPreparation
	{
		bool Skins = true;		   // False: skinned nodes stand still in their bind pose.
		bool KeepNodes = false;	   // Every node stays a part of its own, in its own space.
		bool KeepGeometry = false; // See ImportedPart::Geometry.
	};

	// A model with everything done that needs no renderer: its primitives grouped by material,
	// detail levels, tangents.
	struct PreparedModel;

	// From the files of a cooked model (.sasset, what they need first, the model last). Any
	// thread. Null with `error` when they cannot be used.
	std::shared_ptr<PreparedModel> PrepareModel(
		std::span<const std::span<const std::byte>> cooked, const ModelPreparation& preparation, std::string& error);

	std::shared_ptr<PreparedModel> PrepareModel(
		std::span<const std::vector<std::byte>> cooked, const ModelPreparation& preparation, std::string& error);

	// The same of a model an asset system has already; its owner thread. Null: nothing to show.
	std::shared_ptr<PreparedModel> PrepareModel(const Swim::Assets::AssetSystem& assets,
		Swim::Assets::AssetHandle<Swim::Assets::ModelAsset> model, std::string_view name, const ModelPreparation& preparation);

	// The material set for a material that is a file of the project: glTF materials whose name is
	// the path of a .swimmat.
	using ModelMaterialSource = std::function<std::uint32_t(std::string_view file)>;

	// Hands a prepared model to the renderer (main thread). No entities: RespawnModel makes them.
	// The prepared model is used up.
	ImportedModel RegisterModel(Engine::RenderServices& render, PreparedModel& model, std::string_view name,
		const ModelPlacement& placement = {}, const ModelMaterialSource& materials = {});

	// The .swimmat files a cooked model's materials are.
	std::vector<std::string> GetModelMaterialFiles(std::span<const std::vector<std::byte>> cooked);

	// Instantiates a cooked model for the modern renderer. The GPU scene draws one
	// material per object, so the model's primitives are regrouped by material: every
	// (material) group becomes one mesh (node transforms baked in, vertices compacted,
	// tangents generated when the source has none) published through the MeshLibrary,
	// and one entity with a MeshRenderer. Materials come from the cooked material
	// instances (factors, alpha mode, double-sidedness and all five texture slots); their
	// textures are requested from residency (unsupported payloads fall back to white).
	// Meshes and materials are registered once per `name` and reused on scene reloads.
	// Animated models keep what moves apart: parts under a node an animation targets stay
	// in node space, one entity per (node, material), and skinned nodes become GPU-skinned
	// meshes (SkinnedMeshRenderer; needs RenderServices::Bridge, else they draw in their
	// bind pose). Drive them with PoseModel.
	// Requires a renderer; returns an empty result without one or on unusable data.
	ImportedModel SpawnCookedModel(Engine::Scene& scene, Engine::RenderServices& render, Swim::Assets::AssetSystem& assets,
		Swim::Assets::AssetHandle<Swim::Assets::ModelAsset> model, std::string_view name, const ModelPlacement& placement);

	// Creates the entities of an already imported model again (after a scene reset): no
	// CPU geometry work, the meshes and materials are already registered.
	std::vector<entt::entity> RespawnModel(Engine::Scene& scene, const ImportedModel& model, const std::vector<Engine::TagId>& tags);

	// Poses an animated model's entities at `time` seconds of a clip (by name; empty: the
	// first), wrapped into the clip when `loop`, else clamped. Moves node parts and updates
	// skin palettes. False when the model has no such clip (nothing changes).
	bool PoseModel(Engine::Scene& scene, const ImportedModel& model, std::string_view animation, float time, bool loop = true);

	// A clip's length in seconds (0 when the model has no such clip).
	float ModelAnimationDuration(const ImportedModel& model, std::string_view animation);

} // namespace Engine
