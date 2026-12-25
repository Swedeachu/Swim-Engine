#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace SwimEditor
{

	// <Name>.swimplugin in a plugin's folder.
	struct PluginManifest
	{
		std::string Name;  // In C++: SWIM_PLUGIN(Name), and its CMake target.
		std::string Label; // For people.
		std::string Description;
		std::string Version = "1.0";
		std::string NeedsGame; // The project code (Module) that is built into it; "": none.
		std::filesystem::path Folder;
	};

	// The one in a folder; nothing with an `error` when there is none or it is not right.
	std::optional<PluginManifest> ReadPluginManifest(const std::filesystem::path& folder, std::string* error = nullptr);

	// A plugin with a panel, a menu entry with a shortcut and an agent tool: manifest, CMakeLists.txt
	// and source. Refuses a folder that exists.
	bool WriteStarterPlugin(const std::filesystem::path& folder, const std::string& name, std::string* error);

} // namespace SwimEditor
