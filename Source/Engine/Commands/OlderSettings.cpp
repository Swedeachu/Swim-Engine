#include "Engine/Commands/OlderSettings.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Platform/AtomicFile.h"

#include <algorithm>
#include <fstream>

namespace Swim::Commands
{

	std::filesystem::path FindOlderSettings(const std::filesystem::path& userDataRoot, std::string_view folder)
	{
		const auto relative = Platform::PathFromUtf8(folder).lexically_normal();

		if (userDataRoot.empty() || folder.empty() || relative.is_absolute() || relative.has_root_name() || relative.has_root_directory() ||
			relative == "." || *relative.begin() == "..")
		{
			return {};
		}

		auto root = userDataRoot.lexically_normal();

		if (!root.has_filename())
		{
			root = root.parent_path(); // It ended with a slash.
		}

		return root.parent_path().parent_path() / relative / "config.cfg";
	}

	std::size_t ImportOlderSettings(CommandRegistry& registry, const std::filesystem::path& file, std::span<const std::string> prefixes)
	{
		constexpr std::size_t ShortestPrefix = 3;
		std::ifstream input(file);
		std::size_t count = 0;

		for (std::string line; std::getline(input, line);)
		{
			while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
			{
				line.pop_back();
			}

			const std::string_view name = std::string_view(line).substr(0, line.find_first_of(" \t"));
			const bool wanted = name.size() < line.size() &&
				std::any_of(prefixes.begin(), prefixes.end(),
					[&](const std::string& prefix)
					{
						return prefix.size() >= ShortestPrefix && name.starts_with(prefix);
					});

			if (wanted && (registry.FindVariable(name) || !registry.Contains(name)))
			{
				registry.ExecuteConfigLine(line);
				++count;
			}
		}

		return count;
	}

} // namespace Swim::Commands
