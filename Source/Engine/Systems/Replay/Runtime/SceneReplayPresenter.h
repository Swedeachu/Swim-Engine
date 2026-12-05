#pragma once

#include "Engine/Systems/Replay/ReplayPlayer.h"
#include "Engine/Systems/Replay/Runtime/ReplayAssetCache.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <entt/entity/entity.hpp>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace Swim::Commands
{
	class CommandRegistry;
}

namespace Engine
{

	class AudioSystem;
	class CameraSystem;
	class Scene;

	struct SceneReplayPresenterDesc
	{
		Scene* Scene = nullptr; // Usually an empty scene kept for playback.
		RenderServices Render;	// Meshes and Materials are required.
		Swim::Replay::ReplayPlayer* Player = nullptr;
		CameraSystem* Cameras = nullptr;					 // Follows the player's camera.
		AudioSystem* Audio = nullptr;						 // Plays "sound" events.
		Swim::Commands::CommandRegistry* Commands = nullptr; // Environment values set console variables of the same name.

		// Optional: game resolution of asset keys, tried before the libraries. Return an
		// invalid handle (or InvalidIndex) to fall back.
		std::function<MeshLibrary::MeshHandle(const Swim::Replay::AssetRecord&)> ResolveMesh;
		std::function<std::uint32_t(const Swim::Replay::AssetRecord&)> ResolveMaterial;
		// Assets with bytes (cached in the recording or the player's asset store) are drawn
		// from those bytes before the game resolvers above are asked, so a self-contained
		// project never depends on live game content. False: the resolvers go first.
		bool StoredBytesFirst = true;
		// A camera pose that jumps further than this (metres or degrees) from the last one, a
		// change of shot or rig, and the first pose after Clear (a seek, a clip cut) are camera
		// cuts: the renderer drops its histories and snaps exposure to the new view instead of
		// adapting from the old one (which shows the new shot dark or bright for a while).
		float CutDistance = 4.0f;
		float CutDegrees = 45.0f;
		// Optional: replaces the console-variable mapping of environment values.
		std::function<void(const std::map<std::string, Swim::Replay::Value>&)> Environment;
		// Optional: resolved assets shared with other presenters (and warmed ahead of cuts). The
		// cache's own resolvers and StoredBytesFirst apply then (the ones above are ignored).
		// With an asynchronous cache an entity whose assets are not resident at OnAdd is created
		// at once and drawn when they are (call Update every frame). Unset: a private
		// synchronous cache that ReleaseAssets empties (the old behaviour).
		std::shared_ptr<ReplayAssetCache> Cache;
		// Milliseconds of entity creation per Update. Above 0, OnAdd only queues a node and
		// Update creates the queued ones nearest the camera first until the budget is spent (at
		// least one per call), so a seek or a cold open into a big scene spreads over frames
		// instead of stalling one. Late entities whose assets arrived get their parts within the
		// same budget again (at least one per call). 0: every entity is created in OnAdd and every
		// late one is swapped in at once (pre-roll ahead of a cut usually leaves nothing to queue).
		double AddBudgetMs = 0.0;
	};

	struct SceneReplayPresenterStats
	{
		std::uint64_t Added = 0;		 // Entities created by OnAdd (or from the add queue).
		std::size_t QueuedAdds = 0;		 // Nodes waiting in the add queue (AddBudgetMs).
		std::uint64_t DeferredAdds = 0;	 // Nodes that went through the queue.
		std::uint64_t NotReadyAtAdd = 0; // Of those, created before their assets were resident.
		std::uint64_t LateResolved = 0;	 // Late entities that got their assets since.
		std::size_t Late = 0;			 // Entities still waiting for assets.
		// Changes whose new mesh or material was not resident yet: the entity kept drawing its
		// current parts (only its flags changed) until the new ones are.
		std::uint64_t KeptWhileLoading = 0;
		// Renderers replaced with fewer parts while visible (stays 0: a drawn entity never
		// drops to nothing while its assets load).
		std::uint64_t DroppedParts = 0;
		std::uint64_t CameraCuts = 0; // Cuts requested, including re-snaps once late entities appeared.
		// Nodes drawing their material asset with recorded parameter changes (lighting, hurt
		// tints) through a material of their own, updated in place: no asset, cache entry or
		// load per change.
		std::size_t MaterialVariants = 0;
		std::uint64_t MaterialUpdatesInPlace = 0;
	};

	// Rebuilds a recording made by SceneReplaySource (or any source using the same node
	// kinds) as entities: "mesh" nodes become MeshRenderer entities, "light" nodes Light,
	// "emitter" nodes ParticleEmitter; sounds play through the AudioSystem and the camera
	// follows the player. Other kinds go to presenters registered with RegisterKind and are
	// otherwise ignored. Use with ReplayPlayer::Present every frame.
	class SceneReplayPresenter final : public Swim::Replay::IReplayPresenter
	{

	  public:
		explicit SceneReplayPresenter(SceneReplayPresenterDesc desc);

		// ReleaseAssets()s.
		~SceneReplayPresenter() override;

		SceneReplayPresenter(const SceneReplayPresenter&) = delete;

		SceneReplayPresenter& operator=(const SceneReplayPresenter&) = delete;

		// Nodes and events of this kind go to presenter instead (terrain, skinned actors...).
		void RegisterKind(std::string_view kind, Swim::Replay::IReplayPresenter& presenter);

		void UnregisterKind(std::string_view kind);

		// Destroys the presented entities and restores the camera, depth of field and the
		// console variables it changed. Call ReplayPlayer::ResetPresented before presenting again.
		void Clear();

		// Clear()s, then lets go of its assets: a private cache unregisters the meshes and
		// textures it registered and releases the materials it created (the next Present
		// resolves everything again); a shared cache keeps them for its owner to Trim or Release.
		void ReleaseAssets();

		// Every frame with an asynchronous cache or an add budget (after the cache's Update):
		// creates queued entities within AddBudgetMs, nearest the camera first, and gives late
		// entities their meshes and materials once those are resident (checked every call, once
		// per distinct asset, so a late entity appears the first Update after its assets are,
		// within the budget). Never waits. At debug level 2 an Update over 4 ms logs its laps.
		void Update();

		// The cache it resolves through (the shared one, or its private one).
		ReplayAssetCache& GetCache();

		SceneReplayPresenterStats GetStats() const;

		void ResetStats();

		// The entity presenting a node (entt::null if none, or still queued).
		entt::entity FindEntity(Swim::Replay::NodeId id) const;

		void OnAdd(const Swim::Replay::NodeState& node) override;

		void OnUpdate(const Swim::Replay::NodeState& node, const Swim::Replay::NodeState& before) override;

		void OnRemove(const Swim::Replay::NodeState& node) override;

		void OnEvent(const Swim::Replay::ReplayEvent& event) override;

		void OnCamera(const Swim::Replay::CameraPose& pose) override;

		void OnEnvironment(const std::map<std::string, Swim::Replay::Value>& environment) override;

	  private:
		struct State;

		std::unique_ptr<State> state;
	};

} // namespace Engine
