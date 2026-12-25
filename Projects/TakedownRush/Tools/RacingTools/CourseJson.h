#pragma once

#include "Racing/CourseFile.h"

#include <filesystem>
#include <memory>

namespace TakedownRush
{

	// A course written as text (JSON), the way they were kept before they were scenes. Only the
	// converter reads these (TakedownRushTools convert). Throws std::runtime_error.
	std::unique_ptr<CourseDesign> ReadCourseText(const std::filesystem::path& file);

} // namespace TakedownRush
