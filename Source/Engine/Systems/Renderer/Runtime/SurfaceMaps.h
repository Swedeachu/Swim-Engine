#pragma once

#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace Engine
{

	// One point of a surface made in code.
	struct SurfaceTexel
	{
		float Height = 0.0f; // In texels: its slope becomes the normal.
		float Shade = 1.0f;	 // Times the material's colour.
		float Roughness = 0.5f;
		float Alpha = 1.0f;
	};

	// A material's maps as pixels (RGBA8, `Size` squared), all painted by one function. They
	// repeat, if it does.
	struct SurfaceMaps
	{
		std::uint32_t Size = 0;
		std::vector<std::uint8_t> Color;
		std::vector<std::uint8_t> Normal;
		std::vector<std::uint8_t> Surface; // As in glTF: roughness in green, metallic in blue.

		bool IsEmpty() const { return Color.empty(); }
	};

	// From u and v, 0 .. 1 (v grows down). Must be safe to call from any thread.
	using SurfaceFunction = std::function<SurfaceTexel(float u, float v)>;

	// Takes a moment (a good part of a second at 1024) and needs no renderer, so it can be
	// done on another thread (SceneLoader::AddTask). With `cutout` the relief is flat toward
	// where alpha is 0. Empty when cancelled.
	SurfaceMaps PaintSurfaceMaps(
		std::uint32_t size, const SurfaceFunction& sample, bool cutout = false, const std::atomic<bool>* cancelled = nullptr);

	// Main thread, like everything else with the libraries: puts them up as "<name> color",
	// "<name> normal" and "<name> roughness".
	void RegisterSurfaceMaps(MeshLibrary& library, std::string_view name, const SurfaceMaps& maps);

	bool HasSurfaceMaps(const MeshLibrary& library, std::string_view name);

	// Has the material use them. Its roughness is a factor on the map's.
	void UseSurfaceMaps(const MeshLibrary& library, std::string_view name, MaterialDesc& material);

} // namespace Engine
