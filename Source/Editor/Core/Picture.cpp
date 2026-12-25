#include "Editor/Core/Picture.h"

#include "Engine/Platform/AtomicFile.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace SwimEditor
{

	bool ReadPpm(const std::filesystem::path& file, Swim::Tooling::Image& image)
	{
		const auto bytes = Swim::Platform::ReadWholeFile(file);

		if (!bytes || bytes->size() < 16)
		{
			return false;
		}

		const auto* text = reinterpret_cast<const char*>(bytes->data());
		unsigned width = 0;
		unsigned height = 0;
		unsigned most = 0;
		const std::string head(text, std::min<std::size_t>(bytes->size(), 64));
		int used = 0;

#ifdef _MSC_VER
		const int found = sscanf_s(head.c_str(), "P6 %u %u %u%n", &width, &height, &most, &used);
#else
		const int found = std::sscanf(head.c_str(), "P6 %u %u %u%n", &width, &height, &most, &used);
#endif
		const std::size_t start = static_cast<std::size_t>(used) + 1;
		const std::size_t pixels = static_cast<std::size_t>(width) * height;

		if (found != 3 || most != 255 || pixels == 0 || bytes->size() < start + pixels * 3)
		{
			return false;
		}

		image.Width = width;
		image.Height = height;
		image.Rgba.resize(pixels * 4);
		const auto* from = reinterpret_cast<const std::uint8_t*>(bytes->data()) + start;

		for (std::size_t i = 0; i < pixels; ++i)
		{
			std::memcpy(&image.Rgba[i * 4], from + i * 3, 3);
			image.Rgba[i * 4 + 3] = 255;
		}

		return true;
	}

	bool WritePpm(const std::filesystem::path& file, const Swim::Tooling::Image& image)
	{
		if (!image.IsValid())
		{
			return false;
		}

		std::string bytes = "P6\n" + std::to_string(image.Width) + " " + std::to_string(image.Height) + "\n255\n";

		for (std::size_t i = 0; i < image.Rgba.size(); i += 4)
		{
			bytes.append(reinterpret_cast<const char*>(&image.Rgba[i]), 3);
		}

		return Swim::Platform::WriteFileAtomic(file, bytes);
	}

} // namespace SwimEditor
