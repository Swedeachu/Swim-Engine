#include "Engine/Systems/Renderer/Runtime/SurfaceMaps.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <string>

namespace Engine
{

	SurfaceMaps PaintSurfaceMaps(
		std::uint32_t size, const SurfaceFunction& sample, bool cutout, const std::atomic<bool>* cancelled)
	{
		if (size == 0 || !sample)
		{
			return {};
		}

		const std::size_t count = std::size_t(size) * size;
		std::vector<SurfaceTexel> texels(count);

		for (std::uint32_t y = 0; y < size; ++y)
		{
			if (cancelled && *cancelled)
			{
				return {};
			}

			for (std::uint32_t x = 0; x < size; ++x)
			{
				texels[std::size_t(y) * size + x] = sample((float(x) + 0.5f) / float(size), (float(y) + 0.5f) / float(size));
			}
		}

		SurfaceMaps maps;
		maps.Size = size;
		maps.Color.assign(count * 4, 255);
		maps.Normal = maps.Color;
		maps.Surface = maps.Color;
		const auto byte = [](float value)
		{
			return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
		};

		for (std::uint32_t y = 0; y < size; ++y)
		{
			for (std::uint32_t x = 0; x < size; ++x)
			{
				const std::size_t i = std::size_t(y) * size + x;
				const SurfaceTexel& texel = texels[i];
				// Flat toward a hole: it has no height, and would be a cliff all around it.
				const auto height = [&](std::uint32_t otherX, std::uint32_t otherY)
				{
					const SurfaceTexel& other = texels[std::size_t(otherY % size) * size + otherX % size];
					return other.Alpha > 0.0f || !cutout ? other.Height : texel.Height;
				};
				// v grows down, the bitangent points up.
				const glm::vec3 normal = glm::normalize(glm::vec3(height(x + size - 1, y) - height(x + 1, y),
					height(x, y + 1) - height(x, y + size - 1), 0.9f));
				maps.Color[i * 4] = maps.Color[i * 4 + 1] = maps.Color[i * 4 + 2] = byte(texel.Shade);
				maps.Color[i * 4 + 3] = byte(texel.Alpha);
				maps.Normal[i * 4] = byte(normal.x * 0.5f + 0.5f);
				maps.Normal[i * 4 + 1] = byte(normal.y * 0.5f + 0.5f);
				maps.Normal[i * 4 + 2] = byte(normal.z * 0.5f + 0.5f);
				maps.Surface[i * 4 + 1] = byte(texel.Roughness);
			}
		}

		return maps;
	}

	void RegisterSurfaceMaps(MeshLibrary& library, std::string_view name, const SurfaceMaps& maps)
	{
		if (!maps.IsEmpty())
		{
			const std::string prefix(name);
			library.RegisterTexture(prefix + " color", maps.Size, maps.Size, maps.Color);
			library.RegisterTexture(prefix + " normal", maps.Size, maps.Size, maps.Normal, false);
			library.RegisterTexture(prefix + " roughness", maps.Size, maps.Size, maps.Surface, false);
		}
	}

	bool HasSurfaceMaps(const MeshLibrary& library, std::string_view name)
	{
		return library.FindTexture(std::string(name) + " color").IsValid();
	}

	void UseSurfaceMaps(const MeshLibrary& library, std::string_view name, MaterialDesc& material)
	{
		const std::string prefix(name);
		material.BaseColorTexture = library.FindTexture(prefix + " color");
		material.NormalTexture = library.FindTexture(prefix + " normal");
		material.MetallicRoughnessTexture = library.FindTexture(prefix + " roughness");
	}

} // namespace Engine
