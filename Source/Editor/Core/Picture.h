#pragma once

#include "Engine/Systems/Tooling/ImageEncoding.h"

#include <filesystem>

namespace SwimEditor
{

	// The binary PPM the engine's captures are. False while the file is not whole.
	bool ReadPpm(const std::filesystem::path& file, Swim::Tooling::Image& image);

	bool WritePpm(const std::filesystem::path& file, const Swim::Tooling::Image& image);

} // namespace SwimEditor
