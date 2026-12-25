#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Swim::Commands
{

	class CommandRegistry;

	// A game that used to be part of another program keeps what its players had set and reached
	// there: on its first start it takes the values over, once. The old file is only read.

	// The settings file of another program: `folder` ("Company/Program") beside the folders that
	// userDataRoot (".../Company/Game") is in. Empty for a folder that leads elsewhere.
	std::filesystem::path FindOlderSettings(const std::filesystem::path& userDataRoot, std::string_view folder);

	// Applies the lines of `file` that set a variable whose name begins with one of `prefixes`.
	// Commands are never run, and prefixes too short to mean anything are ignored. Returns how
	// many values were taken.
	std::size_t ImportOlderSettings(CommandRegistry& registry, const std::filesystem::path& file, std::span<const std::string> prefixes);

} // namespace Swim::Commands
