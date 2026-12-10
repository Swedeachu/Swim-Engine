#include "Engine/Systems/Renderer/GpuScene/GpuScene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace Swim::Render
{

	namespace
	{

		constexpr auto ProducerMask = static_cast<std::uint32_t>(RenderObjectFlags::ProducerMask);
		constexpr auto LiveBit = static_cast<std::uint32_t>(RenderObjectFlags::Live);
		constexpr auto HasMeshBit = static_cast<std::uint32_t>(RenderObjectFlags::HasMesh);
		constexpr auto StaticBit = static_cast<std::uint32_t>(RenderObjectFlags::Static);

		void WriteBounds(GpuInstanceRecord& record, const RenderBounds& bounds)
		{
			std::copy(bounds.Center.begin(), bounds.Center.end(), record.LocalCenter);
			std::copy(bounds.Extents.begin(), bounds.Extents.end(), record.LocalExtents);
		}

		bool SameBounds(const GpuInstanceRecord& record, const RenderBounds& bounds)
		{
			return std::equal(bounds.Center.begin(), bounds.Center.end(), record.LocalCenter) &&
				std::equal(bounds.Extents.begin(), bounds.Extents.end(), record.LocalExtents);
		}

		void WriteMesh(GpuInstanceRecord& record, GpuMeshHandle mesh)
		{
			record.MeshIndex = mesh ? mesh.Index : GpuInstanceRecord::InvalidIndex;
			record.MeshGeneration = mesh ? mesh.Generation : 0;
			record.Flags = mesh ? record.Flags | HasMeshBit : record.Flags & ~HasMeshBit;
		}

		bool SameAffine(const float* rows, const RenderAffine& transform)
		{
			return std::memcmp(rows, transform.Rows.data(), sizeof(float) * 12) == 0;
		}

	} // namespace

	GpuScene::GpuScene(Rhi::Device& device, GpuSceneDesc desc)
		: objects({ desc.MaxObjects, desc.DebugName }), instances(device, desc.MaxObjects, desc.DebugName + " instances"),
		  transforms(device, desc.MaxObjects, desc.DebugName + " transforms"), name(std::move(desc.DebugName))
	{
	}

	GpuScene::~GpuScene() = default;

	std::optional<RenderObjectHandle> GpuScene::TryCreate(const RenderObjectDesc& desc)
	{
		Internal::RenderObjectRecord created;
		created.TransformFrame = frame;
		created.CreatedFrame = frame;
		const auto handle = objects.TryCreate(created);

		if (!handle)
		{
			return std::nullopt;
		}

		rowCount = std::max(rowCount, handle->Index + 1);
		auto& instance = instances.Edit(handle->Index);
		instance = {};
		WriteBounds(instance, desc.LocalBounds);
		instance.TransformIndex = handle->Index;
		instance.MaterialSet = desc.MaterialSet;
		instance.ObjectId = desc.ObjectId;
		instance.Flags = (static_cast<std::uint32_t>(desc.Flags) & ProducerMask) | LiveBit;
		WriteMesh(instance, desc.Mesh);
		instance.SkinIndex = desc.SkinIndex;
		instance.LodBias = desc.LodBias;
		instance.PreviousVertexOffset = desc.PreviousVertexOffset;
		instance.Generation = handle->Generation;
		auto& transform = transforms.Edit(handle->Index);
		std::copy(desc.Transform.Rows.begin(), desc.Transform.Rows.end(), transform.Current);
		std::copy(desc.Transform.Rows.begin(), desc.Transform.Rows.end(), transform.Previous); // No motion yet.
		TouchStatic(instance.Flags);
		NoteChange(handle->Index);
		return handle;
	}

	RenderObjectHandle GpuScene::Create(const RenderObjectDesc& desc)
	{
		if (auto handle = TryCreate(desc))
		{
			return *handle;
		}

		throw std::length_error(name + " has no free render object rows");
	}

	bool GpuScene::Destroy(RenderObjectHandle object, Rhi::TimelinePoint lastUse)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		objects.Release(object, lastUse);
		TouchStatic(instances.Get(object.Index).Flags);
		NoteChange(object.Index);
		instances.Edit(object.Index) = {}; // Dead row: Flags and Generation are zero.
		return true;
	}

	bool GpuScene::IsValid(RenderObjectHandle object) const
	{
		return objects.IsValid(object);
	}

	bool GpuScene::SetTransform(RenderObjectHandle object, const RenderAffine& transform)
	{
		auto* record = objects.Get(object);

		if (!record)
		{
			return false;
		}

		const auto& current = transforms.Get(object.Index);

		if (SameAffine(current.Current, transform))
		{
			return true;
		}

		Unsettle(object);
		TouchStatic(instances.Get(object.Index).Flags);
		NoteChange(object.Index);
		auto& row = transforms.Edit(object.Index);

		if (record->TransformFrame != frame)
		{
			// First move this frame: what the GPU drew last frame becomes Previous.
			std::copy(std::begin(row.Current), std::end(row.Current), row.Previous);
			record->TransformFrame = frame;
			moved.push_back(object);
		}

		std::copy(transform.Rows.begin(), transform.Rows.end(), row.Current);
		NoteChange(object.Index);
		return true;
	}

	bool GpuScene::SetMesh(RenderObjectHandle object, GpuMeshHandle mesh, const RenderBounds& localBounds)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		const auto& current = instances.Get(object.Index);
		const auto meshIndex = mesh ? mesh.Index : GpuInstanceRecord::InvalidIndex;

		if (current.MeshIndex == meshIndex && current.MeshGeneration == (mesh ? mesh.Generation : 0) && SameBounds(current, localBounds))
		{
			return true;
		}

		Unsettle(object);
		TouchStatic(current.Flags);
		NoteChange(object.Index);
		auto& row = EditInstance(object);
		WriteMesh(row, mesh);
		WriteBounds(row, localBounds);
		NoteChange(object.Index);
		return true;
	}

	bool GpuScene::SetBounds(RenderObjectHandle object, const RenderBounds& localBounds)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		if (!SameBounds(instances.Get(object.Index), localBounds))
		{
			Unsettle(object);
			TouchStatic(instances.Get(object.Index).Flags);
			NoteChange(object.Index);
			WriteBounds(EditInstance(object), localBounds);
			NoteChange(object.Index);
		}

		return true;
	}

	bool GpuScene::SetMaterialSet(RenderObjectHandle object, std::uint32_t materialSet)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		if (instances.Get(object.Index).MaterialSet != materialSet)
		{
			TouchStatic(instances.Get(object.Index).Flags);
			NoteChange(object.Index);
			EditInstance(object).MaterialSet = materialSet;
		}

		return true;
	}

	bool GpuScene::SetFlags(RenderObjectHandle object, RenderObjectFlags flags)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		const auto current = instances.Get(object.Index).Flags;
		auto updated = (current & ~ProducerMask) | (static_cast<std::uint32_t>(flags) & ProducerMask);
		auto* record = objects.Get(object);

		if ((updated & StaticBit) == 0)
		{
			record->Unsettled = false; // No longer asks for the layer.
		}
		else if (record->Unsettled)
		{
			updated &= ~StaticBit; // Still settling: Resettle adds it.
		}

		if (updated != current)
		{
			TouchStatic(current | updated);
			NoteChange(object.Index);
			EditInstance(object).Flags = updated;
			NoteChange(object.Index);
		}

		return true;
	}

	bool GpuScene::SetObjectId(RenderObjectHandle object, std::uint32_t objectId)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		if (instances.Get(object.Index).ObjectId != objectId)
		{
			EditInstance(object).ObjectId = objectId;
		}

		return true;
	}

	bool GpuScene::SetSkin(RenderObjectHandle object, std::uint32_t skinIndex)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		if (instances.Get(object.Index).SkinIndex != skinIndex)
		{
			EditInstance(object).SkinIndex = skinIndex;
		}

		return true;
	}

	bool GpuScene::SetPreviousVertexOffset(RenderObjectHandle object, std::uint32_t vertices)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		if (instances.Get(object.Index).PreviousVertexOffset != vertices)
		{
			EditInstance(object).PreviousVertexOffset = vertices;
		}

		return true;
	}

	bool GpuScene::SetLodBias(RenderObjectHandle object, float lodBias)
	{
		if (!objects.IsValid(object))
		{
			return false;
		}

		if (instances.Get(object.Index).LodBias != lodBias)
		{
			TouchStatic(instances.Get(object.Index).Flags);
			EditInstance(object).LodBias = lodBias;
		}

		return true;
	}

	void GpuScene::NoteChange(std::uint32_t row)
	{
		constexpr std::size_t MaxChanges = 256;
		constexpr auto casts = static_cast<std::uint32_t>(RenderObjectFlags::CastShadows);
		constexpr auto fixed = static_cast<std::uint32_t>(RenderObjectFlags::Static);
		const auto& instance = instances.Get(row);

		if (allChanged || (instance.Flags & LiveBit) == 0 || (instance.Flags & casts) == 0 || (instance.Flags & fixed) != 0)
		{
			return;
		}

		if (dynamicChanges.size() == MaxChanges)
		{
			allChanged = true;
			dynamicChanges.clear();
			return;
		}

		// The local box through the 3 x 4 row-major affine: centre moved, extents by |M|.
		const float* m = transforms.Get(row).Current;
		GpuSceneBox box;

		for (int r = 0; r < 3; ++r)
		{
			float centre = m[r * 4 + 3];
			float extent = 0.0f;

			for (int c = 0; c < 3; ++c)
			{
				centre += m[r * 4 + c] * instance.LocalCenter[c];
				extent += std::abs(m[r * 4 + c]) * instance.LocalExtents[c];
			}

			box.Min[r] = centre - extent;
			box.Max[r] = centre + extent;
		}

		dynamicChanges.push_back(box);
	}

	void GpuScene::TouchStatic(std::uint32_t flags)
	{
		if ((flags & static_cast<std::uint32_t>(RenderObjectFlags::Static)) != 0)
		{
			++staticGeneration;
		}
	}

	const GpuInstanceRecord* GpuScene::GetInstance(RenderObjectHandle object) const
	{
		return objects.IsValid(object) ? &instances.Get(object.Index) : nullptr;
	}

	const GpuTransformRecord* GpuScene::GetTransform(RenderObjectHandle object) const
	{
		return objects.IsValid(object) ? &transforms.Get(object.Index) : nullptr;
	}

	void GpuScene::SetClock(std::function<double()> newClock)
	{
		clock = std::move(newClock);
	}

	double GpuScene::Now() const
	{
		if (clock)
		{
			return clock();
		}

		return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	void GpuScene::Unsettle(RenderObjectHandle object)
	{
		auto* record = objects.Get(object);
		const auto flags = instances.Get(object.Index).Flags;

		// The frame it was made in places it: still part of its creation, not a change.
		if (!record || record->CreatedFrame == frame)
		{
			return;
		}

		if ((flags & StaticBit) != 0)
		{
			TouchStatic(flags);					 // The layer loses it.
			NoteChange(object.Index);			 // Not static now: drawn where it is.
			EditInstance(object).Flags &= ~StaticBit; // As a dynamic caster from here.
			NoteChange(object.Index);
			record->Settles = static_cast<std::uint8_t>(std::min(record->Settles + 1, 255));
			record->Unsettled = true;
			unsettled.push_back(object);
		}

		if (record->Unsettled)
		{
			record->SettleTime = Now() + (record->Settles > 2 ? RestlessSeconds : SettleSeconds);
		}
	}

	void GpuScene::Resettle()
	{
		if (unsettled.empty())
		{
			return;
		}

		const double now = Now();
		std::erase_if(unsettled,
			[&](RenderObjectHandle object)
			{
				auto* record = objects.Get(object);

				if (!record || !record->Unsettled)
				{
					return true; // Destroyed, or no longer asks for the layer.
				}

				if (record->SettleTime > now)
				{
					return false;
				}

				record->Unsettled = false;
				NoteChange(object.Index); // Leaves the dynamic casters.
				EditInstance(object).Flags |= StaticBit;
				TouchStatic(StaticBit); // And joins the layer.
				return true;
			});
	}

	void GpuScene::Settle()
	{
		for (auto object : settling)
		{
			const auto* record = objects.Get(object);

			if (!record || record->TransformFrame == frame)
			{
				continue; // Destroyed, or moved again this frame (Previous already updated).
			}

			const auto& row = transforms.Get(object.Index);

			if (std::memcmp(row.Previous, row.Current, sizeof(row.Current)) != 0)
			{
				auto& edited = transforms.Edit(object.Index);
				std::copy(std::begin(edited.Current), std::end(edited.Current), edited.Previous);
			}
		}

		settling.clear();
	}

	GpuSceneGraphResources GpuScene::Import(RenderGraph& graph)
	{
		if (importPending)
		{
			throw std::logic_error(name + " has uploads awaiting CommitUploads/AbortUploads");
		}

		Settle();
		Resettle();
		GpuSceneGraphResources resources;
		auto instanceImport = instances.Import(graph);
		GpuRecordBuffer<GpuTransformRecord>::ImportResult transformImport;

		try
		{
			transformImport = transforms.Import(graph);
		}
		catch (...)
		{
			instances.Abort();
			throw;
		}

		resources.Instances = instanceImport.Buffer;
		resources.Transforms = transformImport.Buffer;
		resources.RowCount = rowCount;

		for (auto* pass : { &instanceImport.Pass, &transformImport.Pass })
		{
			if (*pass)
			{
				resources.UploadPasses.push_back(**pass);
			}
		}

		resources.InstanceRows = instanceImport.Rows;
		resources.TransformRows = transformImport.Rows;
		resources.UploadRuns = instanceImport.Runs + transformImport.Runs;
		resources.UploadBytes = instanceImport.Bytes + transformImport.Bytes;

		last.LastInstanceRows = resources.InstanceRows;
		last.LastTransformRows = resources.TransformRows;
		last.LastUploadRuns = resources.UploadRuns;
		last.LastUploadBytes = resources.UploadBytes;
		totalBytes += resources.UploadBytes;
		importPending = !resources.UploadPasses.empty();

		if (!importPending)
		{
			instances.Commit();
			transforms.Commit();
		}

		// Deforming meshes change their shadow without any setter call.
		for (std::uint32_t row = 0; row < rowCount; ++row)
		{
			const auto& instance = instances.Get(row);

			if (instance.SkinIndex != GpuInstanceRecord::InvalidIndex || instance.PreviousVertexOffset != 0)
			{
				NoteChange(row);
			}
		}

		importedChanges = std::move(dynamicChanges);
		importedAllChanged = allChanged;
		dynamicChanges.clear();
		allChanged = false;
		// The frame ends here: objects moved this frame settle during the next import.
		settling = std::move(moved);
		moved.clear();
		++frame;
		return resources;
	}

	void GpuScene::CommitUploads()
	{
		instances.Commit();
		transforms.Commit();
		importPending = false;
	}

	void GpuScene::AbortUploads()
	{
		instances.Abort();
		transforms.Abort();
		importPending = false;
	}

	std::size_t GpuScene::Collect()
	{
		return objects.CollectRetired();
	}

	std::size_t GpuScene::Drain()
	{
		return objects.Drain();
	}

	GpuSceneStats GpuScene::GetStats() const
	{
		auto stats = last;
		const auto registry = objects.GetStats();
		stats.LiveObjects = registry.Live;
		stats.RetiringObjects = registry.Retiring;
		stats.RowCount = rowCount;
		stats.Capacity = registry.MaxSlots;
		stats.DirtyInstanceRows = instances.GetDirtyRows();
		stats.DirtyTransformRows = transforms.GetDirtyRows();
		stats.SettlingTransforms = static_cast<std::uint32_t>(settling.size());
		stats.TotalUploadBytes = totalBytes;
		stats.Frame = frame - 1;
		return stats;
	}

} // namespace Swim::Render
