#include "Tools/AssetCompiler/JpegWriter.h"

#include <algorithm>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO

#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4505)
#endif
#include <stb_image_write.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace Swim::AssetCompiler
{

	std::vector<std::byte> EncodeJpeg(const Tooling::Image& image, int quality)
	{
		std::vector<std::byte> bytes;

		if (!image.IsValid())
		{
			return bytes;
		}

		const auto take = [](void* context, void* data, int size)
		{
			auto& out = *static_cast<std::vector<std::byte>*>(context);
			const auto* from = static_cast<const std::byte*>(data);
			out.insert(out.end(), from, from + size);
		};
		stbi_write_jpg_to_func(take, &bytes, static_cast<int>(image.Width), static_cast<int>(image.Height), 4, image.Rgba.data(), std::clamp(quality, 1, 100));
		return bytes;
	}

} // namespace Swim::AssetCompiler
