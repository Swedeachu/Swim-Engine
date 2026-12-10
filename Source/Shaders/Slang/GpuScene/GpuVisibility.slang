// GPU-driven visibility and draw generation over the GPU Scene (items 49, 51-55).
// One thread per GPU Scene row. Mirrors VisibilityMath.h / VisibilityReference.cpp;
// bindings follow GpuVisibilityBindings.
#include "GpuScene/GpuSceneRecords.slang"
#include "GpuScene/GeometryRecords.slang"
#include "GpuScene/VisibilityRecords.slang"

struct VisibilityConstants
{
	uint RowCount;
	uint BinCount;
	uint MaterialSetCount;
	uint PageSlotCount;
	uint Phase;		  // VisibilityPhase.
	uint HzbWidth;	  // Depth (HZB level 0) size; late phase only.
	uint HzbHeight;
	uint HzbMipCount; // Hzb mip i is depth level i + 1.
};

[[vk::push_constant]] ConstantBuffer<VisibilityConstants> Constants;
[[vk::binding(0, 0)]] StructuredBuffer<GpuInstanceRecord> Instances;
[[vk::binding(1, 0)]] StructuredBuffer<GpuTransformRecord> Transforms;
[[vk::binding(2, 0)]] StructuredBuffer<GpuMeshMetadata> Meshes;
[[vk::binding(3, 0)]] StructuredBuffer<GpuSubmeshRecord> Submeshes;
[[vk::binding(4, 0)]] StructuredBuffer<GpuViewRecord> Views;
[[vk::binding(5, 0)]] StructuredBuffer<uint> MaterialBins;
[[vk::binding(6, 0)]] StructuredBuffer<VisibilityBinRange> BinRanges;
[[vk::binding(7, 0)]] StructuredBuffer<uint> IndexPages;
[[vk::binding(8, 0)]] RWStructuredBuffer<GpuLodState> LodStates;
[[vk::binding(9, 0)]] RWStructuredBuffer<DrawIndexedIndirectCommand> Commands;
[[vk::binding(10, 0)]] RWStructuredBuffer<GpuDrawRecord> DrawRecords;
[[vk::binding(11, 0)]] RWStructuredBuffer<uint> Counts;
[[vk::binding(12, 0)]] RWStructuredBuffer<uint> Stats;
[[vk::binding(13, 0)]] Texture2D<float> Hzb;
[[vk::binding(14, 0)]] RWStructuredBuffer<uint> OcclusionHistory;

void Count(uint stat)
{
	uint ignored;
	InterlockedAdd(Stats[stat], 1u, ignored);
}

uint LodCount(GpuMeshMetadata mesh)
{
	return clamp(mesh.LodCount, 1u, GeometryMaxLods);
}

uint SelectLod(GpuMeshMetadata mesh, float errorScale, float threshold)
{
	uint lod = 0;
	const uint count = LodCount(mesh);
	for (uint i = 1; i < count; ++i)
	{
		if (mesh.Lods[i].Error * errorScale > threshold)
		{
			break;
		}
		lod = i;
	}
	return lod;
}

// VisibilityMath::OccludedByHzb, line for line.
bool OccludedByHzb(GpuViewRecord view, float3 center, float radius)
{
	if (Constants.HzbMipCount == 0 || Constants.HzbWidth == 0 || Constants.HzbHeight == 0)
	{
		return false;
	}
	const bool reverse = (view.Flags & GpuViewFlagForwardDepth) == 0;
	const float width = float(Constants.HzbWidth);
	const float height = float(Constants.HzbHeight);
	float minX = 3.0e38;
	float minY = 3.0e38;
	float maxX = -3.0e38;
	float maxY = -3.0e38;
	float nearest = reverse ? -3.0e38 : 3.0e38;
	for (uint i = 0; i < 8; ++i)
	{
		const float3 p = center + float3((i & 1u) != 0 ? radius : -radius, (i & 2u) != 0 ? radius : -radius,
			(i & 4u) != 0 ? radius : -radius);
		const float4 point = float4(p, 1.0);
		const float cx = dot(view.ViewProjection[0], point);
		const float cy = dot(view.ViewProjection[1], point);
		const float cz = dot(view.ViewProjection[2], point);
		const float cw = dot(view.ViewProjection[3], point);
		if (cw <= 1.0e-5)
		{
			return false;
		}
		const float z = cz / cw;
		if (reverse ? z > 1.0 : z < 0.0)
		{
			return false;
		}
		const float sx = (cx / cw * 0.5 + 0.5) * width;
		const float sy = (0.5 - cy / cw * 0.5) * height;
		minX = min(minX, sx);
		maxX = max(maxX, sx);
		minY = min(minY, sy);
		maxY = max(maxY, sy);
		nearest = reverse ? max(nearest, z) : min(nearest, z);
	}
	if (maxX < 0.0 || maxY < 0.0 || minX >= width || minY >= height)
	{
		return false;
	}
	const uint x0 = uint(floor(max(minX, 0.0)));
	const uint y0 = uint(floor(max(minY, 0.0)));
	const uint x1 = uint(floor(min(maxX, width - 1.0)));
	const uint y1 = uint(floor(min(maxY, height - 1.0)));
	uint level = 1;
	while (level < Constants.HzbMipCount && (((x1 >> level) - (x0 >> level)) > 1u || ((y1 >> level) - (y0 >> level)) > 1u))
	{
		++level;
	}
	float farthest = reverse ? 3.0e38 : -3.0e38;
	for (uint ty = y0 >> level; ty <= (y1 >> level); ++ty)
	{
		for (uint tx = x0 >> level; tx <= (x1 >> level); ++tx)
		{
			const float value = Hzb.Load(int3(int(tx), int(ty), int(level - 1)));
			farthest = reverse ? min(farthest, value) : max(farthest, value);
		}
	}
	return reverse ? farthest > nearest : farthest < nearest;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const uint row = id.x;
	if (row >= Constants.RowCount)
	{
		return;
	}
	const GpuInstanceRecord instance = Instances[row];
	if ((instance.Flags & GpuSceneFlagLive) == 0)
	{
		return;
	}
	Count(VisibilityStatTested);
	// Read once: GPU-assisted validation instruments every buffer load (75 per shader at
	// most), and Slang otherwise re-loads the field at each use.
	const uint viewFlags = Views[0].Flags;
	const uint casters = (viewFlags & GpuViewFlagShadowCasters) != 0 ? GpuSceneFlagCastShadows : 0u;
	const uint drawable = GpuSceneFlagLive | GpuSceneFlagHasMesh | GpuSceneFlagVisible | casters;
	uint meshCount;
	uint meshStride;
	Meshes.GetDimensions(meshCount, meshStride);
	const bool late = Constants.Phase == VisibilityPhaseLate;
	const uint excluded = Views[0].ExcludedObjectId;
	const bool overlay = (instance.Flags & GpuSceneFlagOverlay) != 0u;
	const bool isStatic = (instance.Flags & GpuSceneFlagStatic) != 0u;
	const bool wrongLayer = isStatic ? (viewFlags & GpuViewFlagDynamicCasters) != 0u : (viewFlags & GpuViewFlagStaticCasters) != 0u;
	if ((instance.Flags & drawable) != drawable || instance.MeshIndex >= meshCount || (excluded != 0u && instance.ObjectId + 1u == excluded) ||
		(overlay && (viewFlags & GpuViewFlagOverlay) == 0u) || wrongLayer ||
		(instance.Flags & (viewFlags >> 8) & GpuSceneViewGroupMask) != 0u)
	{
		Count(VisibilityStatNotDrawable);
		if (late)
		{
			OcclusionHistory[row] = 0;
		}
		return;
	}

	// World bounding sphere of the local AABB under the current transform.
	const GpuViewRecord view = Views[0];
	float4 current[3];
	for (uint r = 0; r < 3; ++r)
	{
		current[r] = Transforms[instance.TransformIndex].Current[r];
	}
	const float3 center = GpuSceneTransformPoint(current, instance.LocalCenter);
	const float3 e = instance.LocalExtents;
	const bool unbounded = max(e.x, max(e.y, e.z)) >= 0.5e30;
	float scale = 0.0;
	for (uint c = 0; c < 3; ++c)
	{
		const float3 column = float3(current[0][c], current[1][c], current[2][c]);
		scale = max(scale, length(column));
	}
	const float radius = sqrt(dot(e, e)) * scale;

	if (!unbounded && !overlay && (viewFlags & GpuViewFlagDisableFrustumCulling) == 0)
	{
		for (uint p = 0; p < 6; ++p)
		{
			const float4 plane = view.FrustumPlanes[p];
			if (dot(plane.xyz, center) + plane.w < -radius)
			{
				Count(VisibilityStatFrustumCulled);
				if (late)
				{
					OcclusionHistory[row] = 0;
				}
				return;
			}
		}
	}

	// VisibilityMath::TooSmall, line for line; counted with the frustum culls.
	if (!unbounded && !overlay && view.MinSizeSquared != 0.0)
	{
		const float radiusSquared = radius * radius;
		const float3 toCenter = center - view.CameraPosition;
		const float distanceSquared = dot(toCenter, toCenter);
		const bool tooSmall = view.MinSizeSquared < 0.0 ? radiusSquared < -view.MinSizeSquared
			: distanceSquared > radiusSquared && radiusSquared < view.MinSizeSquared * distanceSquared;
		if (tooSmall)
		{
			Count(VisibilityStatFrustumCulled);
			if (late)
			{
				OcclusionHistory[row] = 0;
			}
			return;
		}
	}

	// Two-phase occlusion: early draws last frame's visible set, late the rest.
	const bool visibleLastFrame =
		overlay || (viewFlags & GpuViewFlagResetOcclusionHistory) != 0 || OcclusionHistory[row] == instance.Generation;
	if (Constants.Phase == VisibilityPhaseEarly && !visibleLastFrame)
	{
		Count(VisibilityStatDeferred);
		return;
	}
	if (late)
	{
		const bool occluded = (viewFlags & GpuViewFlagDisableOcclusion) == 0 && !unbounded && !overlay && OccludedByHzb(view, center, radius);
		OcclusionHistory[row] = occluded ? 0u : instance.Generation;
		if (visibleLastFrame)
		{
			Count(VisibilityStatAlreadyDrawn);
			return;
		}
		if (occluded)
		{
			Count(VisibilityStatOccluded);
			return;
		}
	}
	Count(VisibilityStatVisible);

	// LOD with hysteresis against this row's history.
	const GpuMeshMetadata mesh = Meshes[instance.MeshIndex];
	const float distance = max(length(center - view.CameraPosition) - radius, 1.0e-4);
	const float errorScale = view.LodScale / distance;
	const float threshold = view.LodPixelError * exp2(instance.LodBias);
	const GpuLodState history = LodStates[row];
	const bool hasHistory = (viewFlags & GpuViewFlagResetLodHistory) == 0 && history.Generation == instance.Generation &&
		history.Lod < LodCount(mesh);
	uint lod = SelectLod(mesh, errorScale, threshold);
	if (hasHistory && lod != history.Lod)
	{
		// Moving to a coarser LOD needs the error past the lowered threshold, a finer one
		// past the raised threshold (one selection site for both).
		const bool coarser = lod > history.Lod;
		const uint again = SelectLod(mesh, errorScale, threshold * (1.0 + (coarser ? -view.LodHysteresis : view.LodHysteresis)));
		lod = coarser ? max(history.Lod, again) : min(history.Lod, again);
	}
	GpuLodState updated;
	updated.Generation = instance.Generation;
	updated.Lod = lod;
	LodStates[row] = updated;
	Count(VisibilityStatLodCounts + lod);

	// Bin: material bin x index-page slot.
	uint materialBin = instance.MaterialSet < Constants.MaterialSetCount ? MaterialBins[instance.MaterialSet] : 0u;
	const uint materialBins = Constants.BinCount / Constants.PageSlotCount;
	materialBin = materialBin < materialBins ? materialBin : 0u;
	uint slot = 0xffffffffu;
	for (uint i = 0; i < Constants.PageSlotCount; ++i)
	{
		if (IndexPages[i] == mesh.IndexPage)
		{
			slot = i;
			break;
		}
	}
	const uint first = mesh.LodCount == 0 ? mesh.FirstSubmesh : mesh.Lods[lod].FirstSubmesh;
	const uint count = mesh.LodCount == 0 ? mesh.SubmeshCount : mesh.Lods[lod].SubmeshCount;
	for (uint s = first; s < first + count; ++s)
	{
		if (slot == 0xffffffffu)
		{
			Count(VisibilityStatOtherPage);
			continue;
		}
		const uint bin = materialBin * Constants.PageSlotCount + slot;
		const VisibilityBinRange range = BinRanges[bin];
		uint index;
		InterlockedAdd(Counts[bin], 1u, index);
		if (index >= range.Capacity)
		{
			Count(VisibilityStatDropped);
			continue;
		}
		const GpuSubmeshRecord submesh = Submeshes[s];
		DrawIndexedIndirectCommand command;
		command.IndexCount = submesh.IndexCount;
		command.InstanceCount = 1;
		command.FirstIndex = submesh.FirstIndex;
		command.VertexOffset = submesh.VertexOffset;
		command.FirstInstance = range.First + index;
		Commands[range.First + index] = command;
		GpuDrawRecord record;
		record.InstanceRow = row;
		record.SubmeshRow = s;
		DrawRecords[range.First + index] = record;
		Count(VisibilityStatDraws);
	}
}
