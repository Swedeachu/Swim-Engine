#pragma once

#include "Engine/Systems/Tooling/ImageEncoding.h"

#include <cstddef>
#include <vector>

namespace Swim::AssetCompiler
{

	// For pictures with grain in them, which a PNG stores many times larger. The alpha is left out.
	// `quality`: 1..100. Empty for an invalid image.
	std::vector<std::byte> EncodeJpeg(const Tooling::Image& image, int quality = 92);

} // namespace Swim::AssetCompiler
