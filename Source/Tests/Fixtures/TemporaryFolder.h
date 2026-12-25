#pragma once

#include <cstdint>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace Swim::Tests
{

	// A new, empty folder in the system's temporary one, gone with the object. It only ever
	// deletes the folder it made itself: a name that is taken is never used, whoever has it.
	class TemporaryFolder
	{

	  public:

		TemporaryFolder()
		{
			const auto base = std::filesystem::temp_directory_path();
			std::random_device random;

			for (int attempt = 0; attempt < 16; ++attempt)
			{
				const std::uint64_t number = (static_cast<std::uint64_t>(random()) << 32) | random();
				const auto candidate = base / ("SwimTest-" + std::to_string(number));

				// False when there was something already.
				if (std::error_code error; std::filesystem::create_directory(candidate, error) && !error)
				{
					path = candidate;
					return;
				}
			}

			throw std::runtime_error("No temporary folder could be made.");
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		TemporaryFolder(const TemporaryFolder&) = delete;

		TemporaryFolder& operator=(const TemporaryFolder&) = delete;

		const std::filesystem::path& Get() const { return path; }

	  private:

		std::filesystem::path path;

	};

} // namespace Swim::Tests
