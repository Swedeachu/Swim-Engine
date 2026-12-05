#pragma once

#include <filesystem>
#include <string>

namespace Engine
{

	// Converts a Wavefront OBJ (with its .mtl: diffuse colour, diffuse texture, opacity) to a
	// glTF 2.0 file (gltf + bin, textures copied beside it), so OBJ models go through the same
	// cooking, spawning and placement as glTF. Polygons are fanned into triangles; faces
	// without normals get flat ones. One primitive per material. False with a reason on failure.
	bool ConvertObjToGltf(const std::filesystem::path& obj, const std::filesystem::path& gltf, std::string* error = nullptr);

} // namespace Engine
