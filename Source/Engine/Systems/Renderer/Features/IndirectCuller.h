#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Engine
{

	// What a feature asks IndirectCuller to cull: one world-space box and one draw command per
	// item, in graph buffers of this frame (uploads or the output of the feature's compute).
	//
	// Count may be a high-water mark over fixed slots with holes: a command with no vertices
	// or no instances is never drawn. Visibility history is kept per item index, so an item
	// keeps its slot from frame to frame (IndirectCullStore does this).
	struct IndirectCullItems
	{
		Swim::Render::GraphBuffer Bounds;	// float4 min, float4 max (xyz) per item.
		Swim::Render::GraphBuffer Commands; // Swim::Rhi::DrawIndirectCommand per item, copied as is.
		std::uint32_t Count = 0;
		bool ShadowViews = true; // Also cull into a list per rendered shadow tile.
		// The bounds' w lanes hold an axis-aligned half-space per item: Min.w is a face code
		// (0 none; 1..6 the normal n = +X, -X, +Y, -Y, +Z, -Z) and Max.w the plane's w. The
		// camera view skips the item when dot(n, eye) + w < 0 (the eye is behind every face
		// it holds); shadow views ignore it. Off: the w lanes are not read.
		bool FacePlanes = false;
		// IndirectCullBatch only: an upper bound on the items of each group (index = group),
		// sizing its lists; empty means Count for every group. IndirectCullStore::Import
		// fills it with its live slots per group.
		std::span<const std::uint32_t> GroupCounts;
		// IndirectCullBatch cluster groups only: an upper bound on the vertices of each
		// group's items (index = group), sizing its cluster lists; IndirectCullStore::Import
		// fills it.
		std::span<const std::uint64_t> GroupVertices;
	};

	// The face codes of IndirectCullItems::FacePlanes.
	enum class IndirectCullFace : std::uint32_t
	{
		None = 0,
		PositiveX,
		NegativeX,
		PositiveY,
		NegativeY,
		PositiveZ,
		NegativeZ
	};

	// One item of an IndirectCullStore.
	struct IndirectCullItem
	{
		std::array<float, 3> Min{};
		std::array<float, 3> Max{};
		IndirectCullFace Face = IndirectCullFace::None; // With PlaneW: see IndirectCullItems::FacePlanes.
		float PlaneW = 0.0f;
		Swim::Rhi::DrawIndirectCommand Command{}; // No vertices or instances: never drawn.
		// IndirectCullBatch only: the item's group (its list set). Stored in the bounds as
		// Min.w = face + 8 * group, so an IndirectCuller needs group 0.
		std::uint32_t Group = 0;
	};

	// Persistent items for an IndirectCuller, in fixed slots: a slot keeps its index (and so
	// its visibility history) until it is freed, and only changed slots are uploaded.
	//
	//   const auto slot = store.Allocate();      // when a mesh appears
	//   store.Set(slot, item);                   // when it changes
	//   store.Free(slot);                        // when it goes (its command is emptied)
	//   PrepareGeometry: culler.Early(context, store.Import(context));
	//
	// Freed slots are reused lowest first, and Count is the high-water mark (holes are
	// empty commands the culler skips). The buffers grow by doubling, from 1024 slots, and
	// are uploaded again whole when they do; they never shrink. The store must outlive the
	// graphs it imports into.
	class IndirectCullStore
	{

	  public:

		explicit IndirectCullStore(std::string debugName = "Indirect cull items");

		~IndirectCullStore();

		IndirectCullStore(const IndirectCullStore&) = delete;

		IndirectCullStore& operator=(const IndirectCullStore&) = delete;

		// A free slot, holding an empty item until Set.
		std::uint32_t Allocate();

		void Set(std::uint32_t slot, const IndirectCullItem& item);

		void Free(std::uint32_t slot);

		bool IsLive(std::uint32_t slot) const { return slot < live.size() && live[slot]; }

		std::uint32_t GetLiveCount() const { return liveCount; }

		// Live slots per IndirectCullItem::Group (index = group; allocated slots count in
		// group 0 until Set).
		std::span<const std::uint32_t> GetGroupCounts() const { return groupCounts; }

		// Vertices of the live slots' commands per group.
		std::span<const std::uint64_t> GetGroupVertices() const { return groupVertices; }

		// One past the highest live slot: the Count Import gives.
		std::uint32_t GetHighWater() const { return highWater; }

		std::uint32_t GetCapacity() const { return capacity; }

		// Slots uploaded by the last Import.
		std::uint32_t GetUploadedSlots() const { return uploaded; }

		// Imports the bounds and commands and records this frame's uploads (one copy pass
		// every frame, so the frame graph keeps its shape). Once per frame, before Early.
		IndirectCullItems Import(RenderFeatureContext& context, bool shadowViews = true, bool facePlanes = false);

	  private:

		void MarkDirty(std::uint32_t slot);

		std::string name;
		std::vector<std::array<float, 8>> bounds; // Per slot, as the culler reads it.
		std::vector<Swim::Rhi::DrawIndirectCommand> commands;
		std::vector<bool> live;
		std::vector<std::uint32_t> slotGroups;
		std::vector<std::uint32_t> groupCounts;
		std::vector<std::uint64_t> groupVertices;
		std::vector<bool> dirtyFlags;
		std::vector<std::uint32_t> dirty;
		std::vector<std::uint32_t> freeSlots; // A min-heap.
		std::unique_ptr<Swim::Rhi::Buffer> boundsBuffer;
		std::unique_ptr<Swim::Rhi::Buffer> commandBuffer;
		std::vector<std::pair<std::unique_ptr<Swim::Rhi::Buffer>, std::uint32_t>> retired;
		std::uint32_t capacity = 0;
		std::uint32_t highWater = 0;
		std::uint32_t liveCount = 0;
		std::uint32_t uploaded = 0;
		bool full = false; // Upload every slot below the high-water mark (after growth).
	};

	// One compacted list. Of draw commands: Draw records DrawIndirectCount (MaxCount commands at
	// most). Of clusters (ClusterVertices above 0, IndirectCullGroup::ClusterVertices): Draw
	// records one DrawIndirect of ClusterVertices vertices per cluster, its arguments at
	// CountOffset; the program reads the clusters from Arguments (bound as a buffer) starting at
	// record ClusterBase, see Features/IndirectCullClusters.slang.
	struct IndirectCullList
	{
		Swim::Render::GraphBuffer Arguments;
		std::uint64_t Offset = 0;
		Swim::Render::GraphBuffer Counts;
		std::uint64_t CountOffset = 0;
		std::uint32_t MaxCount = 0;
		std::uint32_t ClusterVertices = 0;
		std::uint32_t ClusterBase = 0;
		// Indexed quads (IndirectCullGroup::IndexedQuads): Arguments holds
		// Swim::Rhi::DrawIndexedIndirectCommand records and Draw records DrawIndexedIndirectCount;
		// bind the quad indices (QuadIndexBuffer) with draw.IndexBuffer(...) first.
		bool Indexed = false;

		void Draw(RenderFeatureDraw& draw) const;
	};

	// A static index buffer for quads drawn indexed: quad q's six indices are 4q + Pattern
	// (two triangles over corners 0..3), so a quad costs four vertex invocations instead of
	// six and its corners are shared. The vertex program sees vertex index 4 * quad + corner
	// (plus the draw's vertex offset).
	//
	//   PrepareGeometry: resources.IndexBuffers.push_back(quads.Import(context));
	//   DrawGeometry:    draw.IndexBuffer(quads.Get()); list->Draw(draw);
	//
	// Created and uploaded on first Import (again if a graph that should have uploaded it was
	// abandoned); it never changes after that. It must outlive the graphs it is imported into.
	class QuadIndexBuffer
	{

	  public:

		// Room for quadCount quads per draw (6 * quadCount 32-bit indices).
		explicit QuadIndexBuffer(std::uint32_t quadCount = 65536, std::array<std::uint32_t, 6> pattern = { 0, 1, 2, 2, 3, 0 },
			std::string debugName = "Quad indices");

		~QuadIndexBuffer();

		QuadIndexBuffer(const QuadIndexBuffer&) = delete;

		QuadIndexBuffer& operator=(const QuadIndexBuffer&) = delete;

		// This frame's graph handle of the indices (and their upload, the first time).
		Swim::Render::GraphBuffer Import(RenderFeatureContext& context);

		// The handle the last Import returned.
		Swim::Render::GraphBuffer Get() const { return imported; }

		std::uint32_t GetQuadCount() const { return quadCount; }

	  private:

		std::uint32_t quadCount;
		std::array<std::uint32_t, 6> pattern;
		std::string name;
		std::unique_ptr<Swim::Rhi::Buffer> buffer;
		Swim::Render::GraphBuffer imported{};
		bool uploaded = false;
	};

	// Two-phase GPU culling of a feature's own draw list against the camera (frustum and the
	// main view's HZB) and every shadow tile (frustum), into DrawIndirectCount lists:
	//  - Early (PrepareGeometry): the camera list holds the items visible last frame that are
	//    in the frustum (every item in the frustum after a camera cut or a resize), and each
	//    rendered shadow tile gets the items in its frustum;
	//  - Late (CullGeometry, with UsesOcclusion() true): the camera's items are tested against
	//    the HZB built from this frame's prepass; the visible ones the early list skipped go to
	//    the late list, and every item's visibility is kept for the next frame.
	// Draw List(context) in the depth prepass, the opaque pass (prepassed), the shadow pass and
	// any other pass; draw LateList() in the opaque pass with RenderGeometryState::SkipsPrepass
	// (and in a transparent pass, after List). Program: IndirectCullReset/Early/Late.
	//
	//   PrepareGeometry: culler.Early(context, { bounds, commands, count });
	//                    RenderGeometryResources resources{ { vertices } };
	//                    culler.Declare(resources);
	//   CullGeometry:    culler.Late(context, occlusion);
	//   DrawGeometry:    if (const auto list = culler.List(context)) list->Draw(context.Program(...));
	//                    if (context.Pass() == RenderGeometryPass::Opaque) culler.LateList().Draw(context.Program(..., late));
	class IndirectCuller
	{

	  public:

		explicit IndirectCuller(std::string debugName = "Indirect cull");

		~IndirectCuller();

		IndirectCuller(const IndirectCuller&) = delete;

		IndirectCuller& operator=(const IndirectCuller&) = delete;

		void Early(RenderFeatureContext& context, const IndirectCullItems& items);

		void Late(RenderFeatureContext& context, const RenderFeatureOcclusion& occlusion);

		// Adds the argument and count buffers to the feature's indirect buffers.
		void Declare(RenderGeometryResources& resources) const;

		// This pass's list: the camera's early list, or in the Shadow pass the tile's (none
		// when the tile was not culled this frame).
		std::optional<IndirectCullList> List(const RenderFeatureDrawContext& context) const;

		// The camera items the HZB test found visible that the early list did not draw.
		IndirectCullList LateList() const;

		// Index of a shadow tile's list (1..), -1 when it was not culled this frame.
		int ShadowSlot(std::uint32_t shadowView) const;

		std::uint32_t ViewCount() const { return viewCount; }

		// Off: no HZB test and no history (every item in the camera frustum is drawn early).
		bool Occlusion = true;

		// Items the lists and history have room for: grows (never shrinks) to a rounded
		// high-water mark of Count, keeping history, so the frame graph keeps its shape.
		std::uint32_t Capacity() const { return capacity; }

	  private:

		IndirectCullList Slot(std::uint32_t slot) const;

		std::string name;
		std::unique_ptr<Swim::Rhi::Buffer> history; // Per item: visible last frame.
		// Replaced history buffers, kept until frames that may still use them have finished
		// (frames left before release).
		std::vector<std::pair<std::unique_ptr<Swim::Rhi::Buffer>, std::uint32_t>> retired;
		Swim::Render::GraphBuffer visibility{};
		Swim::Render::GraphBuffer bounds{};
		Swim::Render::GraphBuffer commands{};
		Swim::Render::GraphBuffer views{};
		Swim::Render::GraphBuffer arguments{};
		Swim::Render::GraphBuffer counts{};
		// Draw counts, in two buffers used on alternate frames: each frame's late pass zeroes
		// the one the next frame counts into, so the early pass does not wait on a reset pass
		// of its own (the reset runs alongside the late cull, a wave the frame has anyway).
		std::array<std::unique_ptr<Swim::Rhi::Buffer>, 2> countBuffers;
		std::uint32_t countParity = 0;
		bool countsZeroed = false; // The last late pass zeroed the next count buffer (and its graph ran).
		std::vector<int> shadowSlots;
		std::uint32_t count = 0;
		std::uint32_t capacity = 0;		// List stride and history length, in items.
		std::uint32_t viewCount = 0;	// Lists culled this frame (camera and rendered tiles).
		std::uint32_t viewCapacity = 0; // Lists the argument buffer has room for (grows).
		bool facePlanes = false;
		std::array<float, 3> eye{};
		std::array<std::uint32_t, 2> viewport{};
		bool cut = true;
		bool lateRan = true;

	};

	// How an IndirectCullBatch culls one group of its items.
	struct IndirectCullGroup
	{
		bool Camera = true;		 // Culled into the camera list (and, with Occlusion, the late list).
		bool ShadowViews = true; // Also culled into a list per rendered shadow tile.
		bool Occlusion = true;	 // Camera list from last frame's visibility plus the late HZB test.
		bool FacePlanes = false; // See IndirectCullItems::FacePlanes (camera only).
		// Above 0 (a multiple of 3): the group's lists hold clusters of at most this many
		// vertices instead of draw commands, and each list is a single draw (no draw per
		// item). Its items' commands must be non-instanced (instance count 1). 0: draw commands.
		std::uint32_t ClusterVertices = 0;
		// The group's items are quad lists (6 vertices per quad, vertex count and first vertex
		// multiples of 6): its lists hold indexed commands over a QuadIndexBuffer instead, each
		// item drawn as vertexCount indices from index 0 with vertex offset firstVertex / 6 * 4,
		// so the vertex program sees 4 * quad + corner. Items may not have more quads than the
		// QuadIndexBuffer. Not with ClusterVertices.
		bool IndexedQuads = false;

		// Shadow views also skip items whose face points away from the view: away from the
		// light's position for a perspective tile, or along its direction for an orthographic
		// one. Only for closed, one-sided geometry (any ray from the light enters a solid
		// through a face towards it, so the faces skipped never set the depth). Needs the
		// items' face codes, as FacePlanes does.
		bool ShadowFacePlanes = false;

		bool operator==(const IndirectCullGroup&) const = default;
	};

	// IndirectCuller for many draw lists at once: every group's items live in one pair of
	// bounds and command buffers (each item's group in its bounds, see IndirectCullItem::Group),
	// and each phase is one dispatch over all of them instead of one per list. Each group gets
	// its own camera, shadow-tile and late lists, drawn exactly like an IndirectCuller's.
	//
	//   store.Set(slot, { min, max, face, w, command, group });  // one IndirectCullStore
	//   PrepareGeometry: batch.Early(context, store.Import(context), groups);
	//                    batch.Declare(resources);
	//   CullGeometry:    batch.Late(context, occlusion);
	//   DrawGeometry:    if (const auto list = batch.List(context, group)) list->Draw(...);
	//                    if (const auto late = batch.LateList(group)) late->Draw(...);  // opaque, SkipsPrepass
	//
	// Cluster groups (ClusterVertices) turn a list of thousands of visible items into one draw:
	// the culler compacts each visible item into clusters (vertex slices) and the list's
	// arguments are its cluster count; the vertex program maps (vertex, instance) back with
	// CullClusterVertex. Their cluster buffer is a shader read in every geometry pass.
	//
	// Programs: IndirectCullBatchReset/Early/Late. Groups that only cast shadows set Camera
	// false; groups without Occlusion (or with the batch's Occlusion off) draw every camera
	// item in the frustum early and have no late list.
	class IndirectCullBatch
	{

	  public:

		explicit IndirectCullBatch(std::string debugName = "Indirect cull batch");

		~IndirectCullBatch();

		IndirectCullBatch(const IndirectCullBatch&) = delete;

		IndirectCullBatch& operator=(const IndirectCullBatch&) = delete;

		// groups[g] describes group g; items of a group past the end are never drawn.
		void Early(RenderFeatureContext& context, const IndirectCullItems& items, std::span<const IndirectCullGroup> groups);

		// Tests the occlusion groups' camera items against the HZB. Call it every frame Early
		// ran (it also zeroes the next frame's counts), with any occlusion input.
		void Late(RenderFeatureContext& context, const RenderFeatureOcclusion& occlusion);

		// Adds the argument and count buffers to the feature's indirect buffers.
		void Declare(RenderGeometryResources& resources) const;

		// The group's list for this pass: the camera's early list, or in the Shadow pass the
		// tile's. None when the group is not culled into it this frame.
		std::optional<IndirectCullList> List(const RenderFeatureDrawContext& context, std::uint32_t group) const;

		// The group's camera items the HZB test found visible that its early list did not
		// draw; none when the group has no late test.
		std::optional<IndirectCullList> LateList(std::uint32_t group) const;

		// Index of a shadow tile's list (1..), -1 when it was not culled this frame.
		int ShadowSlot(std::uint32_t shadowView) const;

		std::uint32_t ViewCount() const { return viewCount; }

		std::uint32_t GroupCount() const { return static_cast<std::uint32_t>(groups.size()); }

		// Commands per list of a group: grows (never shrinks) to a rounded high-water mark.
		std::uint32_t Capacity(std::uint32_t group) const { return group < groups.size() ? groups[group].Capacity : 0; }

		// Items the history has room for (grows like IndirectCuller::Capacity).
		std::uint32_t ItemCapacity() const { return capacity; }

		// Off: no group uses the HZB test or history this frame.
		bool Occlusion = true;

		// Above 0: camera lists skip items whose bounds lie wholly farther than this from the eye
		// (content past a view distance that fog has already hidden). Shadow lists keep them.
		float MaxDistance = 0.0f;

	  private:

		struct Group
		{
			IndirectCullGroup Desc;
			std::uint32_t Base = 0;		// First record of the group's lists (arguments or clusters).
			std::uint32_t Capacity = 0; // Records per list.
			std::uint32_t MaxCount = 0; // Items of the group this frame.
			std::uint32_t ClusterVertices = 0;
			bool Indexed = false;
		};


		IndirectCullList Slot(std::uint32_t group, std::uint32_t list) const;

		bool LateTest(std::uint32_t group) const;

		std::string name;
		std::vector<Group> groups;
		std::unique_ptr<Swim::Rhi::Buffer> history;
		std::vector<std::pair<std::unique_ptr<Swim::Rhi::Buffer>, std::uint32_t>> retired;
		Swim::Render::GraphBuffer visibility{};
		Swim::Render::GraphBuffer bounds{};
		Swim::Render::GraphBuffer commands{};
		Swim::Render::GraphBuffer views{};
		Swim::Render::GraphBuffer groupTable{};
		Swim::Render::GraphBuffer arguments{}; // Command groups' lists.
		Swim::Render::GraphBuffer clusters{};  // Cluster groups' lists.
		Swim::Render::GraphBuffer indexed{};   // Indexed quad groups' lists (DrawIndexedIndirectCommand).
		Swim::Render::GraphBuffer counts{};	   // A uint4 per list: (ClusterVertices, count, 0, 0).
		std::array<std::unique_ptr<Swim::Rhi::Buffer>, 2> countBuffers; // As IndirectCuller's.
		std::uint32_t countParity = 0;
		bool countsZeroed = false;
		std::vector<int> shadowSlots;
		std::uint32_t count = 0;
		std::uint32_t capacity = 0;
		std::uint32_t viewCount = 0;
		std::uint32_t viewCapacity = 0;
		std::array<float, 3> eye{};
		std::array<std::uint32_t, 2> viewport{};
		bool cut = true;
		bool lateRan = true;
		bool occlusionUsed = false; // This frame's Occlusion.

	};

} // namespace Engine
