#pragma once
#include "Engine/Systems/Renderer/GpuScene/GpuInstanceRecord.h"
#include "Engine/Systems/Renderer/GpuScene/GpuRecordBuffer.h"
#include "Engine/Systems/Renderer/GpuScene/GpuSceneDesc.h"
#include "Engine/Systems/Renderer/GpuScene/GpuSceneGraphResources.h"
#include "Engine/Systems/Renderer/GpuScene/GpuSceneStats.h"
#include "Engine/Systems/Renderer/GpuScene/GpuTransformRecord.h"
#include "Engine/Systems/Renderer/GpuScene/Internal/RenderObjectRecord.h"
#include "Engine/Systems/Renderer/GpuScene/RenderObjectDesc.h"
#include "Engine/Systems/Renderer/Resources/GpuResourceRegistry.h"

#include <array>
#include <functional>
#include <optional>
#include <span>

namespace Swim::Render
{

	// The persistent render-facing object database (critical-path item 46). It is
	// not EnTT: any producer (scene extraction, procedural systems, tools) creates
	// RenderObjects through this API and gets a stable RenderObjectHandle whose
	// Index is the object's row in both GPU buffers.
	//
	//   Create/Set*/Destroy  edit CPU mirrors and mark only the touched rows
	//   Import(graph)        uploads dirty rows (contiguous runs, one staged pass
	//                        per buffer) and ends the frame
	//   Commit/AbortUploads  after the graph's Execute succeeds / fails
	//   Collect/Drain        reuse rows of destroyed objects after their lastUse
	//
	// Transforms keep the previous frame's value for motion vectors: the first
	// SetTransform in a frame moves Current into Previous, and an object that
	// moved in frame N but not in N+1 gets Previous = Current re-uploaded once in
	// N+1 ("settling"). Transform-only changes never touch instance rows.
	//
	// Owner-thread only. Destroyed rows are rewritten as dead (Flags == 0) at the
	// next import; their index is reused only after lastUse completes.
	// A world-space axis-aligned box.
	struct GpuSceneBox
	{
		std::array<float, 3> Min{};
		std::array<float, 3> Max{};
	};

	class GpuScene
	{

	  public:

		GpuScene(Rhi::Device& device, GpuSceneDesc desc = {});

		~GpuScene();

		GpuScene(const GpuScene&) = delete;

		GpuScene& operator=(const GpuScene&) = delete;

		// Empty when every row is live or retiring.
		std::optional<RenderObjectHandle> TryCreate(const RenderObjectDesc& desc);

		// Throws std::length_error when full.
		RenderObjectHandle Create(const RenderObjectDesc& desc);

		// lastUse must cover every submission that may read the rows. False for
		// invalid/stale handles.
		bool Destroy(RenderObjectHandle object, Rhi::TimelinePoint lastUse = {});

		bool IsValid(RenderObjectHandle object) const;

		// Setters return false for invalid/stale handles and mark only the rows
		// whose contents actually change.
		bool SetTransform(RenderObjectHandle object, const RenderAffine& transform);

		// An invalid mesh makes the object undrawable (HasMesh cleared).
		bool SetMesh(RenderObjectHandle object, GpuMeshHandle mesh, const RenderBounds& localBounds);

		bool SetBounds(RenderObjectHandle object, const RenderBounds& localBounds);

		bool SetMaterialSet(RenderObjectHandle object, std::uint32_t materialSet);

		// Producer bits only (RenderObjectFlags::ProducerMask); Live/HasMesh are kept.
		bool SetFlags(RenderObjectHandle object, RenderObjectFlags flags);

		bool SetObjectId(RenderObjectHandle object, std::uint32_t objectId);

		bool SetSkin(RenderObjectHandle object, std::uint32_t skinIndex);

		// GpuInstanceRecord::PreviousVertexOffset (a GPU-skinned mesh's previous positions).
		bool SetPreviousVertexOffset(RenderObjectHandle object, std::uint32_t vertices);

		bool SetLodBias(RenderObjectHandle object, float lodBias);

		// Mirror contents (what the GPU will hold after the next import).
		const GpuInstanceRecord* GetInstance(RenderObjectHandle object) const;

		const GpuTransformRecord* GetTransform(RenderObjectHandle object) const;

		const GpuInstanceRecord& GetInstanceRow(std::uint32_t row) const { return instances.Get(row); }

		const GpuTransformRecord& GetTransformRow(std::uint32_t row) const { return transforms.Get(row); }

		GpuSceneGraphResources Import(RenderGraph& graph);

		void CommitUploads();

		void AbortUploads();

		std::size_t Collect();

		std::size_t Drain();

		Rhi::Buffer& GetInstanceBuffer() const { return instances.GetBuffer(); }

		Rhi::Buffer& GetTransformBuffer() const { return transforms.GetBuffer(); }

		GpuSceneStats GetStats() const;

		// Changes whenever a RenderObjectFlags::Static row is created, destroyed or changed
		// (or a row gains or loses the flag): what a cached static shadow layer depends on.
		//
		// Settled casters: a Static object that moves, changes mesh or bounds after the frame
		// it was created in leaves the static layer (its row loses the flag, one change) and
		// draws as a dynamic caster until it has stayed unchanged for SettleSeconds, then
		// rejoins (another). One that has rejoined and changed again twice is restless and
		// waits RestlessSeconds. So a mislabelled moving or respawned object costs one static
		// rebuild now and then, not one a frame. GetInstance shows the flag as the GPU sees it.
		std::uint64_t GetStaticGeneration() const { return staticGeneration; }

		static constexpr double SettleSeconds = 2.0;
		static constexpr double RestlessSeconds = 30.0;

		// Tests: the clock settled casters are timed on (seconds); default steady_clock.
		void SetClock(std::function<double()> clock);

		// Where the shadow-casting non-static objects of the frame last imported changed: the
		// world bounds of each created, destroyed, moved or edited one (before and after) and
		// of every deforming one. AllDynamicChanged: too many to list (treat everything as
		// changed). What a cached shadow redraws its moving casters over.
		std::span<const GpuSceneBox> GetDynamicChanges() const { return importedChanges; }

		bool AllDynamicChanged() const { return importedAllChanged; }

	  private:

		using Registry = GpuResourceRegistry<RenderObjectTag, Internal::RenderObjectRecord>;

		GpuInstanceRecord& EditInstance(RenderObjectHandle object) { return instances.Edit(object.Index); }

		void Settle();

		void TouchStatic(std::uint32_t flags);
		// Before a shadow-changing edit of a live object: takes a settled Static row out of the
		// static layer and restarts its settle time.
		void Unsettle(RenderObjectHandle object);
		void Resettle(); // Rows whose settle time has passed rejoin the static layer.
		double Now() const;
		std::function<double()> clock;
		std::vector<RenderObjectHandle> unsettled;
		void NoteChange(std::uint32_t row);
		std::vector<GpuSceneBox> dynamicChanges;
		std::vector<GpuSceneBox> importedChanges;
		bool allChanged = false;
		bool importedAllChanged = false;

		Registry objects;
		GpuRecordBuffer<GpuInstanceRecord> instances;
		GpuRecordBuffer<GpuTransformRecord> transforms;
		std::vector<RenderObjectHandle> moved;	  // SetTransform this frame.
		std::vector<RenderObjectHandle> settling; // Moved last frame.
		std::uint32_t rowCount = 0;
		std::uint64_t frame = 1;
		std::uint64_t staticGeneration = 0;
		bool importPending = false;
		GpuSceneStats last;
		std::uint64_t totalBytes = 0;
		std::string name;

	};

} // namespace Swim::Render
