#pragma once

#include "Engine/Assets/MeshAsset.h"

#include <cstddef>
#include <cstdint>

namespace Swim::AssetCompiler
{

	// Cook-time level-of-detail chains. Each level is the finest level's primitives again with
	// simplified index lists over the same vertices (no vertex data is added, so skinning and
	// morph targets keep working at every level). A level's MeshLod::ScreenCoverage holds its
	// world-space error, the metric the GPU visibility pass projects to pixels
	// (GpuVisibility.md, LOD selection); the finest level's is 0.
	//
	// Levels are only made where they pay: meshes below MinTriangles get none, and the chain
	// stops at the first level that would keep more than MaxKeptFraction of the triangles of
	// the level before it (flat-shaded or already coarse geometry simplifies poorly) or whose
	// error exceeds MaxRelativeError of the mesh's size.
	struct MeshLodOptions
	{
		std::uint32_t MaxLevels = 6; // Finest included (GpuMeshMetadata holds at most 8).
		std::size_t MinTriangles = 512;
		float TargetRatio = 0.5f;	   // Triangles each level aims to keep of the one before.
		float MaxKeptFraction = 0.8f;  // A level keeping more than this is not worth its indices.
		float MaxRelativeError = 0.25f; // Of the mesh's extent.
	};

	struct MeshLodStats
	{
		std::size_t MeshesWithLods = 0;
		std::size_t Levels = 0;		   // Coarser levels added.
		std::size_t AddedIndices = 0;
	};

	// Replaces mesh.Lods with a chain (finest first). The mesh needs UInt32 indices, a Float32x3
	// position attribute and a single finest level covering every primitive (what the static
	// model compiler writes); anything else is left as it is. Returns whether levels were added.
	bool BuildMeshLods(Swim::Assets::MeshAsset& mesh, const MeshLodOptions& options = {}, MeshLodStats* stats = nullptr);

} // namespace Swim::AssetCompiler
