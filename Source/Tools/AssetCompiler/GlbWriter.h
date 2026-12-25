#pragma once

#include "Tools/AssetCompiler/IntermediateModel.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace Swim::AssetCompiler
{

	struct GlbWriteResult
	{
		std::vector<std::byte> Bytes;
		std::string Error; // Why there are none.

		explicit operator bool() const noexcept { return Error.empty(); }
	};

	struct GlbWriteOptions
	{
		// Large meshes without skin or blend shapes in Draco's form (KHR_draco_mesh_compression), which is
		// many times smaller. Modelling programs read it. It is not exact: places move by at most a
		// millimetre, on one grid for the whole file, so that corners which met still meet, and vertices
		// and triangles come back in another order.
		bool Compress = false;
	};

	// The counterpart of GltfImporter: a model as a .glb file, which any modelling program opens and
	// the importer reads back the same. For tools that make models: a game's shapes are written
	// once and looked at, changed and cooked like every other model file.
	//
	// Meshes, blend shapes, skins, animations, materials and pictures (EncodedBytes: PNG, JPEG or WebP) go in
	// whole. The same model gives the same bytes every time.
	GlbWriteResult WriteGlb(const IntermediateModel& model, const GlbWriteOptions& options = {});

	// Writes the file, by way of another beside it, only when its bytes would change. False with
	// `error` when it cannot be. `changed`: whether it was written.
	bool SaveGlb(const IntermediateModel& model, const std::filesystem::path& path, std::string& error, bool* changed = nullptr);

} // namespace Swim::AssetCompiler
