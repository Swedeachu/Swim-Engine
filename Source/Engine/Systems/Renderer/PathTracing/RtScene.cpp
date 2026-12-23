#include "Engine/Systems/Renderer/PathTracing/RtScene.h"

#include "Engine/Systems/Renderer/Geometry/GeometryGraphResources.h"
#include "Engine/Systems/Renderer/Geometry/GeometryHeap.h"
#include "Engine/Systems/Renderer/GpuMaterials/GpuMaterialTable.h"
#include "Engine/Systems/Renderer/GpuScene/GpuScene.h"
#include "Engine/Systems/Renderer/GpuScene/RenderObjectFlags.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphBuilder.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>
#include <limits>
#include <functional>
#include <stdexcept>

namespace Swim::Render
{

	namespace
	{

		using S = Rhi::ResourceState;

		constexpr std::uint64_t UnusedFrames = 240; // Geometry no provider listed for this long is released.
		constexpr std::uint32_t MaterialAlphaMask = 1u << 0;
		constexpr std::uint32_t MaterialDoubleSided = 1u << 1;
		constexpr std::uint32_t MaterialAlphaBlend = 1u << 2;
		constexpr std::uint64_t SkinnedKeyBit = 1ull << 62;

		std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment)
		{
			return alignment ? (value + alignment - 1) / alignment * alignment : value;
		}

		Rhi::DescriptorWrite BufferWrite(RenderCommandContext& c, std::uint32_t binding, GraphBuffer buffer)
		{
			const auto range = c.GetRange(buffer);
			Rhi::DescriptorWrite write{};
			write.Binding = binding;
			write.BufferResource = range.Buffer;
			write.BufferOffset = range.Offset;
			write.BufferRange = range.Size;
			return write;
		}

		struct ImportConstants
		{
			std::uint32_t SourceVertex = 0;
			std::uint32_t VertexCount = 0;
			std::uint32_t SourceIndex = 0;
			std::uint32_t IndexCount = 0;
			std::uint32_t IndexBytes = 4;
			std::int32_t IndexBias = 0;
			std::uint32_t PoolVertex = 0;
			std::uint32_t PoolIndex = 0;
		};

		// The LOD 0 submeshes of a resident mesh.
		std::span<const GpuSubmeshRecord> Lod0(const GeometryHeap& heap, GpuMeshHandle mesh, const GpuMeshMetadata& metadata)
		{
			const auto all = heap.GetSubmeshes(mesh);

			if (metadata.LodCount == 0 || metadata.Lods[0].SubmeshCount == 0)
			{
				return all;
			}

			const auto first = metadata.Lods[0].FirstSubmesh - metadata.FirstSubmesh;

			if (first >= all.size())
			{
				return all;
			}

			return all.subspan(first, std::min<std::size_t>(metadata.Lods[0].SubmeshCount, all.size() - first));
		}

	} // namespace

	RtScene::RangePool::RangePool(std::uint64_t capacity)
	{
		if (capacity)
		{
			free.emplace(0, capacity);
		}
	}

	std::optional<std::uint64_t> RtScene::RangePool::Allocate(std::uint64_t size)
	{
		if (!size)
		{
			return 0;
		}

		for (auto it = free.begin(); it != free.end(); ++it)
		{
			if (it->second >= size)
			{
				const auto offset = it->first;
				const auto left = it->second - size;
				free.erase(it);

				if (left)
				{
					free.emplace(offset + size, left);
				}

				used += size;
				return offset;
			}
		}

		return std::nullopt;
	}

	void RtScene::RangePool::Free(std::uint64_t offset, std::uint64_t size)
	{
		if (!size)
		{
			return;
		}

		used -= size;
		auto [it, inserted] = free.emplace(offset, size);

		if (auto next = std::next(it); next != free.end() && it->first + it->second == next->first)
		{
			it->second += next->second;
			free.erase(next);
		}

		if (it != free.begin())
		{
			auto previous = std::prev(it);

			if (previous->first + previous->second == it->first)
			{
				previous->second += it->second;
				free.erase(it);
			}
		}
	}

	RtScene::RtScene(Rhi::Device& device, Rhi::RayTracingDevice& rayTracing, const PathTracingSettings& settingsInput)
		: device(device), rayTracing(rayTracing), settings(settingsInput), limits(rayTracing.GetRayTracingLimits())
	{
		const auto poolBytes = std::max<std::uint64_t>(settings.GeometryPoolBytes, 16ull << 20);
		const auto vertexBytes = AlignUp(poolBytes / 3 * 2, sizeof(RtVertex));
		const auto indexBytes = AlignUp(poolBytes - vertexBytes, 4);
		constexpr auto usage = Rhi::BufferUsage::Storage | Rhi::BufferUsage::ShaderDeviceAddress |
			Rhi::BufferUsage::AccelerationStructureBuildInput | Rhi::BufferUsage::TransferDestination;
		vertexPool = device.CreateBuffer({ vertexBytes, usage, Rhi::MemoryPreference::DeviceLocal, "RT vertex pool" });
		indexPool = device.CreateBuffer({ indexBytes, usage, Rhi::MemoryPreference::DeviceLocal, "RT index pool" });

		if (!vertexPool || !indexPool)
		{
			throw std::runtime_error("RtScene: cannot allocate the geometry pool");
		}

		vertexRanges = RangePool(vertexBytes / sizeof(RtVertex));
		indexRanges = RangePool(indexBytes / 4);
	}

	RtScene::~RtScene() = default;

	void RtScene::BeginFrame(const PathTracingSettings& settingsInput, bool cut)
	{
		settings = settingsInput;
		++frame;
		instances.clear();
		voxelTextures.reset();
		voxelSurface.reset();
		voxelNormal.reset();
		voxelPalette.clear();
		stats.BuildsThisFrame = 0;
		cameraCut = cut;
		Collect();
	}

	bool RtScene::Ensure(std::uint64_t key, std::uint32_t vertexCount, std::uint32_t indexCount, std::uint64_t version, RtFillRecorder fill,
		bool opaque)
	{
		if (!vertexCount || indexCount < 3)
		{
			return false;
		}

		auto found = geometries.find(key);

		if (found != geometries.end())
		{
			auto& geometry = found->second;
			geometry.LastUsed = frame;

			if (geometry.Version == version && geometry.VertexCount == vertexCount && geometry.IndexCount == indexCount)
			{
				geometry.Opaque = opaque;
				geometry.Fill = std::move(fill);
				return true;
			}

			if (geometry.VertexCount == vertexCount && geometry.IndexCount == indexCount && geometry.Filled)
			{
				// Same counts: refill in place. Frames still in flight read the old contents
				// through the old structure; the fill and rebuild are ordered after them on the queue.
				geometry.Version = version;
				geometry.Opaque = opaque;
				geometry.Fill = std::move(fill);
				geometry.Filled = false;
				return true;
			}

			Retire(key, geometry);
			geometries.erase(found);
		}

		const auto vertexBase = vertexRanges.Allocate(vertexCount);
		const auto indexBase = vertexBase ? indexRanges.Allocate(indexCount) : std::nullopt;

		if (!vertexBase || !indexBase)
		{
			if (vertexBase)
			{
				vertexRanges.Free(*vertexBase, vertexCount);
			}

			// What the last scene left behind goes first; its room is free in a few frames.
			for (auto it = geometries.begin(); it != geometries.end();)
			{
				if (it->second.LastUsed + 2 < frame)
				{
					Retire(it->first, it->second);
					it = geometries.erase(it);
				}
				else
				{
					++it;
				}
			}

			stats.PoolFull = true;
			return false;
		}

		auto& geometry = geometries[key];
		geometry.Version = version;
		geometry.VertexBase = static_cast<std::uint32_t>(*vertexBase);
		geometry.VertexCount = vertexCount;
		geometry.IndexBase = static_cast<std::uint32_t>(*indexBase);
		geometry.IndexCount = indexCount;
		geometry.Opaque = opaque;
		geometry.Fill = std::move(fill);
		geometry.LastUsed = frame;
		return true;
	}

	bool RtScene::IsBuilt(std::uint64_t key) const
	{
		const auto found = geometries.find(key);
		return found != geometries.end() && found->second.Blas;
	}

	void RtScene::Release(std::uint64_t key)
	{
		if (auto found = geometries.find(key); found != geometries.end())
		{
			Retire(key, found->second);
			geometries.erase(found);
		}
	}

	void RtScene::AddInstance(const RtInstanceDesc& instance)
	{
		if (instances.size() < settings.MaxInstances)
		{
			instances.push_back(instance);
		}
	}

	void RtScene::SetVoxelMaterials(
		GraphTexture textures, std::span<const RtPaletteEntry> palette, std::optional<GraphTexture> surface, std::optional<GraphTexture> normal)
	{
		voxelTextures = textures;
		voxelSurface = surface && normal ? surface : std::nullopt;
		voxelNormal = surface && normal ? normal : std::nullopt;
		voxelPalette.assign(palette.begin(), palette.end());
	}

	void RtScene::AddGpuScene(const GpuScene& scene, std::uint32_t rowCount, const GeometryHeap& heap, const GpuMaterialTable& materials)
	{
		importHeap = &heap;

		for (std::uint32_t row = 0; row < rowCount; ++row)
		{
			const auto& instance = scene.GetInstanceRow(row);
			const auto flags = static_cast<RenderObjectFlags>(instance.Flags);

			if (!instance.Generation || !HasAny(flags, RenderObjectFlags::Visible) || HasAny(flags, RenderObjectFlags::Overlay) ||
				instance.MeshIndex == GpuInstanceRecord::InvalidIndex || instance.TransformIndex == GpuInstanceRecord::InvalidIndex)
			{
				continue;
			}

			const GpuMeshHandle mesh{ instance.MeshIndex, instance.MeshGeneration };

			if (heap.GetResidency(mesh) != GeometryResidency::Resident)
			{
				continue;
			}

			const auto* metadata = heap.GetMetadata(mesh);

			if (!metadata || metadata->VertexCount == 0 || metadata->VertexStride != 48 || metadata->IndexBytes == 0)
			{
				continue;
			}

			const auto materialFlags = materials.ReadRowUint(instance.MaterialSet, "Flags");

			if ((materialFlags & MaterialAlphaBlend) != 0)
			{
				continue; // Translucent: the raster transparent layers draw it over the traced image.
			}

			std::uint32_t indexCount = 0;

			for (const auto& submesh : Lod0(heap, mesh, *metadata))
			{
				indexCount += submesh.IndexCount;
			}

			// A skinned object's output mesh changes every frame: refilled and rebuilt per frame.
			const bool skinned = instance.SkinIndex != GpuInstanceRecord::InvalidIndex;
			const auto key = skinned ? (GpuSceneKeyBit | SkinnedKeyBit | row) : (GpuSceneKeyBit | mesh.Pack());
			const bool opaque = (materialFlags & MaterialAlphaMask) == 0;

			if (!Ensure(key, metadata->VertexCount, indexCount, skinned ? frame : 0, {}, opaque))
			{
				continue;
			}

			auto& geometry = geometries[key];
			geometry.MeshIndex = mesh.Index;
			geometry.MeshGeneration = mesh.Generation;
			RtInstanceDesc desc;
			desc.Geometry = key;
			const auto& transform = scene.GetTransformRow(instance.TransformIndex);
			std::copy(std::begin(transform.Current), std::end(transform.Current), desc.Transform.begin());
			desc.Material = instance.MaterialSet;
			desc.Flags = ((materialFlags & MaterialDoubleSided) ? RtInstanceFlags::DoubleSided : 0u) |
				(opaque ? 0u : RtInstanceFlags::AlphaTest);
			desc.ObjectId = instance.ObjectId;
			desc.Mask = opaque ? RtMask::Opaque : RtMask::AlphaTested;
			AddInstance(desc);
		}
	}

	void RtScene::RecordMeshImports(RenderGraph& graph, const GeometryGraphResources& geometry, std::span<const std::uint64_t> keys,
		GraphBuffer vertices, GraphBuffer indices, const Rhi::ComputePipeline& pipeline, const Rhi::PipelineLayout& layout, std::uint32_t space)
	{
		// One pass for all of them: a new scene brings hundreds.
		struct Dispatch
		{
			std::uint32_t VertexPage = 0;
			std::uint32_t IndexPage = 0;
			ImportConstants Constants;
		};

		std::vector<Dispatch> dispatches;
		std::vector<std::uint32_t> pages;

		for (const auto key : keys)
		{
			const auto& entry = geometries.at(key);
			const GpuMeshHandle mesh{ entry.MeshIndex, entry.MeshGeneration };
			const auto* metadata = importHeap->GetMetadata(mesh);
			auto poolIndex = entry.IndexBase;
			bool first = true;

			for (const auto& submesh : Lod0(*importHeap, mesh, *metadata))
			{
				ImportConstants c;
				c.SourceVertex = metadata->VertexOffset;
				c.VertexCount = std::exchange(first, false) ? metadata->VertexCount : 0;
				c.SourceIndex = submesh.FirstIndex;
				c.IndexCount = submesh.IndexCount;
				c.IndexBytes = metadata->IndexBytes;
				c.IndexBias = submesh.VertexOffset - static_cast<std::int32_t>(metadata->VertexOffset);
				c.PoolVertex = entry.VertexBase;
				c.PoolIndex = poolIndex;
				poolIndex += submesh.IndexCount;
				dispatches.push_back({ metadata->VertexPage, metadata->IndexPage, c });
			}

			pages.push_back(metadata->VertexPage);
			pages.push_back(metadata->IndexPage);
		}

		std::sort(pages.begin(), pages.end());
		pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
		std::stable_sort(dispatches.begin(), dispatches.end(),
			[](const Dispatch& a, const Dispatch& b) { return std::pair(a.VertexPage, a.IndexPage) < std::pair(b.VertexPage, b.IndexPage); });
		std::vector<GraphBuffer> buffers(geometry.Pages.begin(), geometry.Pages.end());
		graph.AddPass(
			"RT mesh import", Rhi::QueueType::Compute,
			[&](RenderGraphBuilder& b)
			{
				for (const auto page : pages)
				{
					b.Read(buffers[page], S::ShaderRead);
				}

				b.ReadWrite(vertices, S::ShaderRead | S::ShaderWrite);
				b.ReadWrite(indices, S::ShaderRead | S::ShaderWrite);
			},
			[dispatches = std::move(dispatches), buffers, vertices, indices, pipeline = &pipeline, layout = &layout, space](RenderCommandContext& c)
			{
				auto& list = c.Commands();
				list.BindComputePipeline(const_cast<Rhi::ComputePipeline&>(*pipeline));
				std::pair bound(UINT32_MAX, UINT32_MAX);

				for (const auto& d : dispatches)
				{
					if (const std::pair wanted(d.VertexPage, d.IndexPage); wanted != bound)
					{
						bound = wanted;
						auto table = c.CreateDescriptorTable({ const_cast<Rhi::PipelineLayout*>(layout), space, 0, "RT mesh import" });

						if (!table)
						{
							throw std::runtime_error("RT mesh import descriptor table could not be created");
						}

						const std::array<Rhi::DescriptorWrite, 4> writes{ BufferWrite(c, 0, buffers[d.VertexPage]), BufferWrite(c, 1, buffers[d.IndexPage]),
							BufferWrite(c, 2, vertices), BufferWrite(c, 3, indices) };
						table->WriteIfChanged(writes);
						auto& retained = static_cast<Rhi::DescriptorTable&>(c.Retain(std::move(table)));
						list.BindDescriptorTable(space, retained);
					}

					list.PushConstants(Rhi::ShaderStageMask::Compute, 0, std::as_bytes(std::span(&d.Constants, 1)));
					list.Dispatch((std::max(d.Constants.VertexCount, d.Constants.IndexCount) + 63) / 64, 1, 1);
				}
			});
	}

	RtSceneFrame RtScene::Record(RenderGraph& graph, const GeometryGraphResources& geometry, const Rhi::ComputePipeline& importPipeline,
		const Rhi::PipelineLayout& importLayout, std::uint32_t importSpace)
	{
		RtSceneFrame out;
		out.Vertices = graph.ImportBuffer(*vertexPool, S::ShaderRead);
		out.Indices = graph.ImportBuffer(*indexPool, S::ShaderRead);
		graph.Export(out.Vertices, S::ShaderRead);
		graph.Export(out.Indices, S::ShaderRead);

		// Fills and bottom-level builds of new and changed geometry, nearest the budget.
		struct BlasBuild
		{
			Rhi::AccelerationStructure* Destination = nullptr;
			Rhi::TriangleGeometryDesc Triangles;
			std::uint64_t ScratchOffset = 0;
			std::uint32_t Batch = 0; // Batches run one after another over the same scratch memory.
		};

		std::vector<BlasBuild> builds;
		std::vector<std::uint64_t> filledKeys;
		std::vector<std::uint64_t> imports;
		std::uint64_t scratchBytes = 0;
		std::uint64_t scratchNeeded = 0;
		std::uint32_t batch = 0;
		constexpr std::uint64_t BatchScratch = 96ull << 20;

		// What this frame shows and has no structure for yet, the largest first. Spread over a few
		// frames while there is a scene to show meanwhile; when most of it is missing (a new scene:
		// the podium after the race) all at once, or it would be traced with holes in it.
		std::vector<std::pair<std::uint32_t, std::uint64_t>> waiting;
		std::size_t shown = 0;

		for (const auto& [key, entry] : geometries)
		{
			if (entry.LastUsed == frame)
			{
				++shown;

				if (!entry.Filled)
				{
					waiting.push_back({ entry.IndexCount, key });
				}
			}
		}

		std::sort(waiting.begin(), waiting.end(), std::greater<>());
		const bool newScene = cameraCut || waiting.size() * 5 > shown;
		auto budget = newScene ? std::numeric_limits<std::uint32_t>::max() : std::max<std::uint32_t>(settings.BlasBuildsPerFrame, 1);
		std::uint64_t indexBudget = newScene ? std::numeric_limits<std::uint64_t>::max() : settings.BlasIndicesPerFrame;

		for (const auto& [count, key] : waiting)
		{
			auto& entry = geometries.at(key);

			if (!budget || !indexBudget)
			{
				break;
			}

			indexBudget -= std::min<std::uint64_t>(indexBudget, count);

			const RtGeometryFill fill{ out.Vertices, out.Indices, entry.VertexBase, entry.VertexCount, entry.IndexBase, entry.IndexCount };

			if ((key & GpuSceneKeyBit) != 0)
			{
				const auto* metadata = importHeap ? importHeap->GetMetadata({ entry.MeshIndex, entry.MeshGeneration }) : nullptr;

				if (!metadata || metadata->VertexPage >= geometry.Pages.size() || metadata->IndexPage >= geometry.Pages.size())
				{
					continue; // Nothing to read it from: a structure over what lay there before is worse than none.
				}

				imports.push_back(key);
			}
			else if (entry.Fill)
			{
				entry.Fill(graph, fill);
			}
			else
			{
				continue;
			}

			BlasBuild build;
			build.Triangles.Vertices = vertexPool.get();
			build.Triangles.VertexOffset = std::uint64_t(entry.VertexBase) * sizeof(RtVertex);
			build.Triangles.VertexStride = sizeof(RtVertex);
			build.Triangles.VertexCount = entry.VertexCount;
			build.Triangles.Indices = indexPool.get();
			build.Triangles.IndexOffset = std::uint64_t(entry.IndexBase) * 4;
			build.Triangles.IndexCount = entry.IndexCount;
			build.Triangles.Opaque = entry.Opaque;
			Rhi::AccelerationStructureBuildInputs inputs;
			inputs.Type = Rhi::AccelerationStructureType::BottomLevel;
			inputs.Flags = Rhi::AccelerationStructureBuildFlags::PreferFastTrace;
			inputs.Triangles = { &build.Triangles, 1 };
			const auto sizes = rayTracing.GetAccelerationStructureSizes(inputs);
			auto blas = rayTracing.CreateAccelerationStructure({ Rhi::AccelerationStructureType::BottomLevel, sizes.Result, "RT BLAS" });

			if (!blas)
			{
				continue;
			}

			if (entry.Blas)
			{
				retired.push_back({ frame, 0, 0, 0, 0, std::move(entry.Blas) });
			}

			entry.Blas = std::move(blas);
			entry.Filled = true;
			build.Destination = entry.Blas.get();

			if (scratchBytes && scratchBytes + sizes.BuildScratch > BatchScratch)
			{
				scratchBytes = 0;
				++batch;
			}

			build.ScratchOffset = scratchBytes;
			build.Batch = batch;
			scratchBytes = AlignUp(scratchBytes + sizes.BuildScratch, limits.ScratchAlignment);
			scratchNeeded = std::max(scratchNeeded, scratchBytes);
			builds.push_back(build);
			filledKeys.push_back(key);
			--budget;
		}

		if (!imports.empty())
		{
			RecordMeshImports(graph, geometry, imports, out.Vertices, out.Indices, importPipeline, importLayout, importSpace);
		}

		if (!filledKeys.empty())
		{
			// A frame that never runs: fill and build again next time.
			graph.OnAbandoned(
				[this, keys = filledKeys]
				{
					for (const auto key : keys)
					{
						if (auto found = geometries.find(key); found != geometries.end())
						{
							found->second.Filled = false;
						}
					}
				});
		}

		// This frame's instances: only geometry whose structure is built (this frame's builds
		// run first in the same pass).
		auto& slot = slots[frame % FramesInFlight];
		std::vector<Rhi::AccelerationStructureInstance> native;
		std::vector<RtInstanceRecord> records;
		native.reserve(instances.size());
		records.reserve(instances.size());

		for (const auto& instance : instances)
		{
			const auto found = geometries.find(instance.Geometry);

			if (found == geometries.end() || !found->second.Blas || !found->second.Filled)
			{
				continue;
			}

			found->second.LastUsed = frame;
			Rhi::AccelerationStructureInstance item;
			std::memcpy(item.Transform, instance.Transform.data(), sizeof(item.Transform));
			item.InstanceId = static_cast<std::uint32_t>(records.size());
			item.Mask = instance.Mask;
			item.Flags = static_cast<std::uint32_t>((instance.Flags & RtInstanceFlags::AlphaTest) != 0
					? Rhi::AccelerationStructureInstanceFlags::ForceNonOpaque
					: Rhi::AccelerationStructureInstanceFlags::ForceOpaque) |
				static_cast<std::uint32_t>(Rhi::AccelerationStructureInstanceFlags::CullDisable);
			item.AccelerationStructure = found->second.Blas->GetGpuAddress();
			native.push_back(item);
			RtInstanceRecord record;
			record.VertexBase = found->second.VertexBase;
			record.IndexBase = found->second.IndexBase;
			record.Material = instance.Material;
			record.Flags = instance.Flags;
			record.ObjectId = instance.ObjectId;
			records.push_back(record);
		}

		stats.Geometries = static_cast<std::uint32_t>(geometries.size());
		stats.BuiltGeometries = 0;
		stats.BlasBytes = 0;

		for (const auto& [key, entry] : geometries)
		{
			if (entry.Blas)
			{
				++stats.BuiltGeometries;
				stats.BlasBytes += entry.Blas->GetDesc().Size;
			}
		}

		stats.BuildsThisFrame = static_cast<std::uint32_t>(builds.size());
		stats.Instances = static_cast<std::uint32_t>(native.size());
		stats.PoolVertexBytes = vertexRanges.Used() * sizeof(RtVertex);
		stats.PoolIndexBytes = indexRanges.Used() * 4;

		if (native.empty() && builds.empty())
		{
			return out;
		}

		Rhi::Buffer* blasScratchBuffer = builds.empty() ? nullptr : &EnsureScratch(blasScratch, scratchNeeded, "RT BLAS scratch");
		Rhi::AccelerationStructureBuildInputs tlasInputs;

		if (!native.empty())
		{
			EnsureSlot(slot, static_cast<std::uint32_t>(native.size()));
			const auto instanceBytes = std::as_bytes(std::span(native));
			std::memcpy(slot.Instances->GetMappedWriteSpan().data(), instanceBytes.data(), instanceBytes.size());
			slot.Instances->FlushMappedWrites(0, instanceBytes.size());
			const auto recordBytes = std::as_bytes(std::span(records));
			std::memcpy(slot.Records->GetMappedWriteSpan().data(), recordBytes.data(), recordBytes.size());
			slot.Records->FlushMappedWrites(0, recordBytes.size());
			tlasInputs.Type = Rhi::AccelerationStructureType::TopLevel;
			tlasInputs.Flags = Rhi::AccelerationStructureBuildFlags::PreferFastTrace;
			tlasInputs.Instances = slot.Instances.get();
			tlasInputs.InstanceCount = static_cast<std::uint32_t>(native.size());
			const auto sizes = rayTracing.GetAccelerationStructureSizes(tlasInputs);
			EnsureScratch(tlasScratch, sizes.BuildScratch, "RT TLAS scratch");
			out.Tlas = slot.Tlas.get();
			out.Records = slot.Records.get();
			out.RecordBytes = recordBytes.size();
			out.Instances = tlasInputs.InstanceCount;
		}

		out.BuildPass = graph.AddPass(
			"RT acceleration structures", Rhi::QueueType::Graphics,
			[&](RenderGraphBuilder& b)
			{
				b.Read(out.Vertices, S::ShaderRead);
				b.Read(out.Indices, S::ShaderRead);
				b.SideEffect();
			},
			[this, builds = std::move(builds), blasScratchBuffer, tlasInputs, tlas = slot.Tlas.get(), hasTlas = !native.empty()](
				RenderCommandContext& c)
			{
				auto& list = c.Commands();

				if (!builds.empty())
				{
					std::vector<Rhi::AccelerationStructureBuildInputs> inputs(builds.size());
					std::vector<Rhi::AccelerationStructureBuild> natives(builds.size());

					for (std::size_t i = 0; i < builds.size(); ++i)
					{
						inputs[i].Type = Rhi::AccelerationStructureType::BottomLevel;
						inputs[i].Flags = Rhi::AccelerationStructureBuildFlags::PreferFastTrace;
						inputs[i].Triangles = { &builds[i].Triangles, 1 };
						natives[i] = { &inputs[i], builds[i].Destination, nullptr, blasScratchBuffer, builds[i].ScratchOffset };
					}

					for (std::size_t first = 0; first < builds.size();)
					{
						std::size_t last = first;

						while (last < builds.size() && builds[last].Batch == builds[first].Batch)
						{
							++last;
						}

						rayTracing.BuildAccelerationStructures(list, std::span(natives).subspan(first, last - first));
						first = last;
					}
				}

				if (hasTlas)
				{
					const Rhi::AccelerationStructureBuild build{ &tlasInputs, tlas, nullptr, tlasScratch.get(), 0 };
					rayTracing.BuildAccelerationStructures(list, { &build, 1 });
				}
			});
		return out;
	}

	void RtScene::EnsureSlot(Slot& slot, std::uint32_t count)
	{
		if (slot.Capacity >= count && slot.Tlas)
		{
			return;
		}

		const auto capacity = std::max<std::uint32_t>(256, std::bit_ceil(count));
		Rhi::BufferDesc instanceDesc{ std::uint64_t(capacity) * sizeof(Rhi::AccelerationStructureInstance),
			Rhi::BufferUsage::Storage | Rhi::BufferUsage::ShaderDeviceAddress | Rhi::BufferUsage::AccelerationStructureBuildInput,
			Rhi::MemoryPreference::CpuToGpu, "RT instances", true };
		Rhi::BufferDesc recordDesc{ std::uint64_t(capacity) * sizeof(RtInstanceRecord), Rhi::BufferUsage::Storage,
			Rhi::MemoryPreference::CpuToGpu, "RT instance records", true };
		slot.Instances = device.CreateBuffer(instanceDesc);
		slot.Records = device.CreateBuffer(recordDesc);

		if (!slot.Instances || !slot.Records)
		{
			throw std::runtime_error("RtScene: cannot allocate the instance buffers");
		}

		Rhi::AccelerationStructureBuildInputs inputs;
		inputs.Type = Rhi::AccelerationStructureType::TopLevel;
		inputs.Flags = Rhi::AccelerationStructureBuildFlags::PreferFastTrace;
		inputs.Instances = slot.Instances.get();
		inputs.InstanceCount = capacity;
		const auto sizes = rayTracing.GetAccelerationStructureSizes(inputs);
		slot.Tlas = rayTracing.CreateAccelerationStructure({ Rhi::AccelerationStructureType::TopLevel, sizes.Result, "RT TLAS" });

		if (!slot.Tlas)
		{
			throw std::runtime_error("RtScene: cannot create the top-level structure");
		}

		slot.Capacity = capacity;
	}

	Rhi::Buffer& RtScene::EnsureScratch(std::unique_ptr<Rhi::Buffer>& scratch, std::uint64_t bytes, const char* name)
	{
		bytes = std::max<std::uint64_t>(AlignUp(bytes, limits.ScratchAlignment), 64 * 1024);

		if (!scratch || scratch->GetDesc().Size < bytes)
		{
			// The old buffer is released once the frames that used it complete (deferred release).
			scratch = device.CreateBuffer({ std::bit_ceil(bytes), Rhi::BufferUsage::Storage | Rhi::BufferUsage::ShaderDeviceAddress,
				Rhi::MemoryPreference::DeviceLocal, name });

			if (!scratch)
			{
				throw std::runtime_error("RtScene: cannot allocate scratch memory");
			}
		}

		return *scratch;
	}

	void RtScene::Retire(std::uint64_t, Geometry& geometry)
	{
		retired.push_back({ frame, geometry.VertexBase, geometry.VertexCount, geometry.IndexBase, geometry.IndexCount, std::move(geometry.Blas) });
	}

	void RtScene::Collect()
	{
		for (auto it = geometries.begin(); it != geometries.end();)
		{
			if (it->second.LastUsed + UnusedFrames < frame)
			{
				Retire(it->first, it->second);
				it = geometries.erase(it);
			}
			else
			{
				++it;
			}
		}

		std::erase_if(retired,
			[&](Retired& item)
			{
				if (item.Frame + FramesInFlight >= frame)
				{
					return false;
				}

				vertexRanges.Free(item.VertexBase, item.VertexCount);
				indexRanges.Free(item.IndexBase, item.IndexCount);
				return true;
			});
	}

} // namespace Swim::Render
