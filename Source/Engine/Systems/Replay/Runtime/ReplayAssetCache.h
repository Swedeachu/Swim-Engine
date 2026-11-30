#pragma once

#include "Engine/Systems/Renderer/Particles/ParticleSettings.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Engine
{

	struct ReplayAssetCacheDesc
	{
		RenderServices Render; // Meshes and Materials are required.

		// Optional: game resolution of asset keys (see SceneReplayPresenterDesc).
		std::function<MeshLibrary::MeshHandle(const Swim::Replay::AssetRecord&)> ResolveMesh;
		std::function<std::uint32_t(const Swim::Replay::AssetRecord&)> ResolveMaterial;
		bool StoredBytesFirst = true;

		// Asynchronous: stored bytes decode on a worker thread and register on the main thread
		// in Update under the budget, and lookups that would wait return "not ready" instead.
		// False: every lookup decodes and registers before it returns (the old behaviour).
		bool Async = true;
		double BudgetMs = 2.0; // Main-thread registration time per Update.
	};

	struct ReplayAssetCacheStats
	{
		std::uint64_t Registered = 0;		// Meshes, textures and materials made from stored bytes.
		std::uint64_t Requested = 0;		// Assets queued (warm or lookups not ready yet).
		std::uint64_t Waited = 0;			// Lookups that had to decode on the spot (synchronous).
		double LastUpdateMs = 0.0;			// Main-thread time of the last Update.
		double MaxUpdateMs = 0.0;			// Since ResetStats.
		std::uint32_t OverBudgetFrames = 0; // Updates that went past the budget (one item can).
		// Textures and materials. A texture found by key only (no stored bytes) that is not in the
		// library yet is retried every Update; the materials made with it are patched when it appears.
		std::uint64_t UnresolvedTextures = 0;			  // Texture entries that found nothing at first.
		std::uint64_t MaterialsWithUnresolvedTexture = 0; // Materials made while a texture field had nothing.
		std::uint64_t PatchedMaterials = 0;				  // ...given their texture later.
		std::uint64_t KeptForMaterials = 0;				  // Idle textures Trim kept because a live material samples them.
		std::uint64_t MaterialsMadeAtOnce = 0;			  // New materials over ready textures made in the lookup (no frame of waiting).
		std::uint64_t Promoted = 0;						  // Warmed decodes moved ahead because a presenter needed them to draw.
	};

	// An asset that is not ready yet, and what it waits for.
	struct ReplayAssetPending
	{
		std::string Key;
		Swim::Replay::AssetKind Kind = Swim::Replay::AssetKind::Other;
		std::string Reason;
		std::uint64_t Updates = 0; // Cache Updates since it was asked for.
	};

	// Resolved replay assets (meshes, textures, materials and particle descriptions from a
	// recording's stored bytes or the game's content) shared by any number of presenters and
	// players. Entries are keyed by kind, content hash and key, so the same asset in two
	// recordings resolves once. Presenters hold the entries they use; destroying or clearing
	// a presenter never releases what another presenter (or a later one) may use: the owner
	// calls Trim or Release. Main thread only, except the internal decode worker.
	class ReplayAssetCache
	{

	  public:
		explicit ReplayAssetCache(ReplayAssetCacheDesc desc);

		// Release()s.
		~ReplayAssetCache();

		ReplayAssetCache(const ReplayAssetCache&) = delete;

		ReplayAssetCache& operator=(const ReplayAssetCache&) = delete;

		const ReplayAssetCacheDesc& GetDesc() const;

		bool IsAsync() const;

		// Lookups by a player's asset id. wait: decode and register now if needed (always so
		// when not Async); otherwise an asset with stored bytes that is not resident yet is
		// queued and an invalid handle (InvalidIndex, nullptr) comes back. holder: who holds the
		// entry (a presenter; 0: nobody). Assets without bytes resolve at once.
		MeshLibrary::MeshHandle Mesh(Swim::Replay::ReplayPlayer& player, Swim::Replay::AssetId id, bool wait, std::uintptr_t holder = 0);

		MeshLibrary::TextureHandle Texture(
			Swim::Replay::ReplayPlayer& player, Swim::Replay::AssetId id, bool wait, std::uintptr_t holder = 0);

		std::uint32_t Material(Swim::Replay::ReplayPlayer& player, Swim::Replay::AssetId id, bool wait, std::uintptr_t holder = 0);

		const Swim::Render::ParticleEmitterDesc* Emitter(
			Swim::Replay::ReplayPlayer& player, Swim::Replay::AssetId id, std::uintptr_t holder = 0);

		// True when the asset is resolved (resident, or resolved to nothing).
		bool IsReady(Swim::Replay::ReplayPlayer& player, Swim::Replay::AssetId id) const;

		// Queues every mesh, texture, material and particle description the nodes reference
		// (the player's current view by default) without creating anything in a scene: bytes
		// decode on the worker, registration happens in Update under the budget. Returns how
		// many assets were queued. Call ahead of a cut on the next clip's player.
		std::size_t Warm(Swim::Replay::ReplayPlayer& player, std::span<const Swim::Replay::NodeState> nodes);

		std::size_t Warm(Swim::Replay::ReplayPlayer& player);

		// Once per frame on the main thread: registers decoded assets until the budget is spent.
		void Update();

		void SetWarmBudget(double milliseconds);

		// Assets queued or decoding and not resident yet.
		std::size_t GetPending() const;

		bool IsWarm() const { return GetPending() == 0; }

		// Every entry not ready yet, oldest first, with what it waits for: the decode worker
		// (and how many jobs are ahead of it), main-thread budget, or a material's textures.
		// At debug level 2 Update also logs each entry still pending after StuckUpdates.
		std::vector<ReplayAssetPending> DescribePending() const;

		static constexpr std::uint64_t StuckUpdates = 30;

		// Moves whenever assets become ready (presenters retry their late entities then).
		std::uint64_t GetGeneration() const;

		// A holder lets go of every entry it held (a presenter's ReleaseAssets).
		void Drop(std::uintptr_t holder);

		// Releases entries no holder uses that have not been asked for (or warmed) in the last
		// idleUpdates Updates.
		std::size_t Trim(std::uint32_t idleUpdates = 120);

		// Releases everything: meshes and textures it registered, materials it created.
		void Release();

		std::size_t GetCount() const;

		const ReplayAssetCacheStats& GetStats() const;

		void ResetStats();

	  private:
		struct State;

		std::unique_ptr<State> state;
	};

} // namespace Engine
