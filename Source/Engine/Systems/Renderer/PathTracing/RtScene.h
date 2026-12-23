#pragma once
#include "Engine/Systems/Renderer/PathTracing/PathTracingSettings.h"
#include "Engine/Systems/Renderer/PathTracing/RtRecords.h"
#include "Engine/Systems/Renderer/RHI/RhiRayTracing.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Swim::Render
{

	class GeometryHeap;
	class GpuMaterialTable;
	class GpuScene;
	struct GeometryGraphResources;

	// Where a geometry's vertices and indices go in the pool: a fill pass writes RtVertex records
	// at Vertices[VertexBase, VertexBase + VertexCount) and 32-bit indices relative to VertexBase
	// at Indices[IndexBase, IndexBase + IndexCount), and declares ReadWrite on both buffers.
	struct RtGeometryFill
	{
		GraphBuffer Vertices;
		GraphBuffer Indices;
		std::uint32_t VertexBase = 0;
		std::uint32_t VertexCount = 0;
		std::uint32_t IndexBase = 0;
		std::uint32_t IndexCount = 0;
	};

	using RtFillRecorder = std::function<void(RenderGraph& graph, const RtGeometryFill& fill)>;

	// One TLAS instance a provider lists for this frame.
	struct RtInstanceDesc
	{
		std::uint64_t Geometry = 0;			// A key passed to RtScene::Ensure.
		std::array<float, 12> Transform{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 }; // Row-major 3x4, object to world.
		std::uint32_t Material = 0;			// GpuMaterialTable row, or the palette base (RtInstanceFlags::Voxel).
		std::uint32_t Flags = 0;			// RtInstanceFlags.
		std::uint32_t ObjectId = 0;
		std::uint8_t Mask = RtMask::Opaque;
	};

	// What the path tracer binds this frame.
	struct RtSceneFrame
	{
		const Rhi::AccelerationStructure* Tlas = nullptr; // Null: nothing to trace yet.
		std::optional<GraphPass> BuildPass;				  // Trace passes depend on it.
		GraphBuffer Vertices;
		GraphBuffer Indices;
		const Rhi::Buffer* Records = nullptr; // RtInstanceRecord per instance (upload memory).
		std::uint64_t RecordBytes = 0;
		std::uint32_t Instances = 0;
	};

	struct RtSceneStats
	{
		std::uint32_t Geometries = 0;
		std::uint32_t BuiltGeometries = 0;
		std::uint32_t BuildsThisFrame = 0;
		std::uint32_t Instances = 0;
		std::uint64_t BlasBytes = 0;
		std::uint64_t PoolVertexBytes = 0;
		std::uint64_t PoolIndexBytes = 0;
		bool PoolFull = false;
	};

	// The ray tracing scene (PathTracingPlan section 4): a pool of RtVertex/index ranges, one
	// bottom-level structure per geometry, and a top-level structure rebuilt every frame from
	// the instances providers list. GPU Scene meshes are imported by the scene itself (AddGpuScene);
	// render features add their own geometry (Ensure + AddInstance).
	//
	// Per frame: BeginFrame, then providers (AddGpuScene, Ensure, AddInstance), then Record.
	// Up to FramesInFlight frames may be in flight: per-frame buffers and top-level structures
	// rotate over that many slots, and released geometry keeps its pool range until then.
	class RtScene
	{
	  public:
		static constexpr std::uint32_t FramesInFlight = 4;
		static constexpr std::uint64_t GpuSceneKeyBit = 1ull << 63; // Keys of imported GPU Scene meshes.

		RtScene(Rhi::Device& device, Rhi::RayTracingDevice& rayTracing, const PathTracingSettings& settings);
		~RtScene();

		RtScene(const RtScene&) = delete;
		RtScene& operator=(const RtScene&) = delete;

		// `cut`: another view or scene; everything it shows is built this frame.
		void BeginFrame(const PathTracingSettings& settings, bool cut = false);

		// Keeps geometry `key` (version: a new value refills and rebuilds it, for edits) with the
		// given counts. The fill runs on a later Record within the build budget; until then and
		// its build, instances of it are skipped. False when the pool has no room.
		bool Ensure(std::uint64_t key, std::uint32_t vertexCount, std::uint32_t indexCount, std::uint64_t version, RtFillRecorder fill,
			bool opaque = true);
		bool IsBuilt(std::uint64_t key) const;
		// Drops it after the frames in flight; also happens to geometry unused for a while.
		void Release(std::uint64_t key);

		void AddInstance(const RtInstanceDesc& instance);

		// The texture array (a 2D array texture of this frame's graph) and palette that
		// RtInstanceFlags::Voxel geometry samples; one provider per frame.
		// Optional surface maps, layer for layer with the textures: `surface` holds metallic (r),
		// emissive strength (g) and perceptual roughness (b); `normal` tangent-space normals (u
		// along +U, v along +V of the texture coordinates). Both or neither.
		void SetVoxelMaterials(GraphTexture textures, std::span<const RtPaletteEntry> palette, std::optional<GraphTexture> surface = {},
			std::optional<GraphTexture> normal = {});
		std::optional<GraphTexture> GetVoxelTextures() const { return voxelTextures; }
		std::optional<GraphTexture> GetVoxelSurface() const { return voxelSurface; }
		std::optional<GraphTexture> GetVoxelNormal() const { return voxelNormal; }
		std::span<const RtPaletteEntry> GetVoxelPalette() const { return voxelPalette; }

		// Every live, visible, non-overlay GPU Scene object whose mesh is resident.
		void AddGpuScene(const GpuScene& scene, std::uint32_t rowCount, const GeometryHeap& heap, const GpuMaterialTable& materials);

		// Records fill passes, the bottom-level builds and the top-level build. importProgram
		// is the RtMeshImport compute program (GPU Scene meshes).
		RtSceneFrame Record(RenderGraph& graph, const GeometryGraphResources& geometry, const Rhi::ComputePipeline& importPipeline,
			const Rhi::PipelineLayout& importLayout, std::uint32_t importSpace);

		RtSceneStats GetStats() const { return stats; }

	  private:

		struct Range
		{
			std::uint64_t Offset = 0;
			std::uint64_t Size = 0;
		};

		// First-fit over a sorted free list.
		class RangePool
		{
		  public:
			explicit RangePool(std::uint64_t capacity = 0);
			std::optional<std::uint64_t> Allocate(std::uint64_t size);
			void Free(std::uint64_t offset, std::uint64_t size);
			std::uint64_t Used() const { return used; }

		  private:
			std::map<std::uint64_t, std::uint64_t> free;
			std::uint64_t used = 0;
		};

		struct Geometry
		{
			std::uint64_t Version = 0;
			std::uint32_t VertexBase = 0;
			std::uint32_t VertexCount = 0;
			std::uint32_t IndexBase = 0;
			std::uint32_t IndexCount = 0;
			bool Opaque = true;
			bool Filled = false;
			RtFillRecorder Fill;
			std::unique_ptr<Rhi::AccelerationStructure> Blas;
			std::uint64_t LastUsed = 0;
			// GPU Scene meshes: where the import reads from.
			std::uint32_t MeshIndex = UINT32_MAX;
			std::uint32_t MeshGeneration = 0;
		};

		struct Retired
		{
			std::uint64_t Frame = 0;
			std::uint32_t VertexBase = 0;
			std::uint32_t VertexCount = 0;
			std::uint32_t IndexBase = 0;
			std::uint32_t IndexCount = 0;
			std::unique_ptr<Rhi::AccelerationStructure> Blas;
		};

		struct Slot
		{
			std::unique_ptr<Rhi::Buffer> Instances; // AccelerationStructureInstance, upload memory.
			std::unique_ptr<Rhi::Buffer> Records;	// RtInstanceRecord, upload memory.
			std::uint32_t Capacity = 0;
			std::unique_ptr<Rhi::AccelerationStructure> Tlas;
		};

		void Retire(std::uint64_t key, Geometry& geometry);
		void Collect();
		void EnsureSlot(Slot& slot, std::uint32_t instances);
		Rhi::Buffer& EnsureScratch(std::unique_ptr<Rhi::Buffer>& scratch, std::uint64_t bytes, const char* name);
		void RecordMeshImports(RenderGraph& graph, const GeometryGraphResources& geometry, std::span<const std::uint64_t> keys, GraphBuffer vertices,
			GraphBuffer indices, const Rhi::ComputePipeline& pipeline, const Rhi::PipelineLayout& layout, std::uint32_t space);

		Rhi::Device& device;
		Rhi::RayTracingDevice& rayTracing;
		PathTracingSettings settings;
		Rhi::RayTracingLimits limits;
		std::unique_ptr<Rhi::Buffer> vertexPool;
		std::unique_ptr<Rhi::Buffer> indexPool;
		RangePool vertexRanges;
		RangePool indexRanges;
		std::unordered_map<std::uint64_t, Geometry> geometries;
		std::vector<Retired> retired;
		std::vector<RtInstanceDesc> instances;
		std::optional<GraphTexture> voxelTextures;
		std::optional<GraphTexture> voxelSurface;
		std::optional<GraphTexture> voxelNormal;
		std::vector<RtPaletteEntry> voxelPalette;
		std::array<Slot, FramesInFlight> slots;
		std::unique_ptr<Rhi::Buffer> blasScratch;
		std::unique_ptr<Rhi::Buffer> tlasScratch;
		const GeometryHeap* importHeap = nullptr;
		std::uint64_t frame = 0;
		bool cameraCut = false;
		RtSceneStats stats;
	};

} // namespace Swim::Render
