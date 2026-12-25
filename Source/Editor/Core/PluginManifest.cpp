#include "Editor/Core/PluginManifest.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/Tooling/Json.h"

#include <utility>

namespace SwimEditor
{

	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Json;

	std::optional<PluginManifest> ReadPluginManifest(const std::filesystem::path& folder, std::string* error)
	{
		const std::string name = PathToUtf8(folder.filename());
		const auto file = folder / PathFromUtf8(name + ".swimplugin");
		const auto fail = [&](const std::string& what) -> std::optional<PluginManifest>
		{
			if (error)
			{
				*error = PathToUtf8(file) + " " + what;
			}

			return std::nullopt;
		};
		const auto text = Swim::Platform::ReadWholeTextFile(file);

		if (!text)
		{
			return fail("does not exist.");
		}

		const auto json = Json::TryParse(*text);

		if (!json || (*json)["Format"].AsString() != "swim.plugin")
		{
			return fail("is not a plugin's description (\"Format\": \"swim.plugin\").");
		}

		if ((*json)["FormatVersion"].AsInt(1) > 1)
		{
			return fail("was made by a newer editor.");
		}

		PluginManifest manifest;
		manifest.Name = (*json)["Name"].AsString();
		manifest.Label = (*json)["Label"].AsString();
		manifest.Description = (*json)["Description"].AsString();
		manifest.Version = (*json)["Version"].AsString();
		manifest.NeedsGame = (*json)["NeedsGame"].AsString();
		manifest.Folder = folder;

		if (manifest.Name != name || !Engine::IsCodeName(name))
		{
			return fail("must have the name of its folder, which is also its name in C++ (letters, digits and _).");
		}

		if (!manifest.NeedsGame.empty() && !Engine::IsCodeName(manifest.NeedsGame))
		{
			return fail("names a game that cannot be one (NeedsGame).");
		}

		if (manifest.Label.empty())
		{
			manifest.Label = name;
		}

		return manifest;
	}

	bool WriteStarterPlugin(const std::filesystem::path& folder, const std::string& name, std::string* error)
	{
		std::error_code code;

		if (std::filesystem::exists(folder, code))
		{
			if (error)
			{
				*error = PathToUtf8(folder) + " exists already.";
			}

			return false;
		}

		std::string manifest = R"({
  "Format": "swim.plugin",
  "FormatVersion": 1,
  "Name": "@",
  "Label": "@",
  "Description": "Counts the entities of the scene.",
  "Version": "1.0",
  "NeedsGame": ""
}
)";
		std::string lists = R"(cmake_minimum_required(VERSION 3.25)
project(@ LANGUAGES CXX)

if(NOT COMMAND swim_add_plugin) # Not built together with the project's code.
	include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
	find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}")
endif()

file(GLOB_RECURSE PLUGIN_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
swim_add_plugin(@ SOURCES ${PLUGIN_SOURCES})
)";
		std::string source = R"(#include "Editor/Plugin/EditorPlugin.h"

#include <string>

// What the editor gets from this plugin. Everything here goes away with it when it is switched
// off or loaded anew: Window > Plugins, Reload builds what was changed and takes it over.
SWIM_PLUGIN(@)
{
	using namespace SwimEditor;

	editor.AddPanel({ .Name = "@",
		.Draw =
			[&editor](Gui& gui, Rect area)
		{
			area = area.Inset(10, 8);
			const std::size_t count = editor.GetSession().GetDocument().GetCount();
			gui.Text(std::to_string(count) + " entities in the scene", area.CutTop(24), Style::Text);

			if (gui.Button("Select All", area.CutTop(26).CutLeft(110), count > 0))
			{
				std::vector<std::uint64_t> ids;

				for (const auto& entity : editor.GetSession().GetDocument().GetEntities())
				{
					ids.push_back(entity.Id);
				}

				editor.Select(std::move(ids));
			}
		} });

	editor.AddMenuItem({ .Menu = "Tools",
		.Label = "Show @",
		.Action =
			[&editor]
		{
			editor.ShowPanel("@");
		} });

	editor.AddAgentTool({ "@_count", "How many entities the open scene has.", {},
		[&editor](const Swim::Tooling::Json&)
		{
			Swim::Tooling::Json json = Swim::Tooling::Json::MakeObject();
			json["entities"] = Swim::Tooling::Json(static_cast<std::uint64_t>(editor.GetSession().GetDocument().GetCount()));
			return json;
		},
		{} });
}
)";

		const std::pair<std::filesystem::path, std::string*> files[] = { { folder / PathFromUtf8(name + ".swimplugin"), &manifest },
			{ folder / "CMakeLists.txt", &lists }, { folder / "Source" / PathFromUtf8(name + ".cpp"), &source } };

		for (const auto& [file, text] : files)
		{
			for (std::size_t at = text->find('@'); at != std::string::npos; at = text->find('@', at + name.size()))
			{
				text->replace(at, 1, name);
			}

			std::filesystem::create_directories(file.parent_path(), code);

			if (!Swim::Platform::WriteFileAtomic(file, *text, error))
			{
				return false;
			}
		}

		return true;
	}

} // namespace SwimEditor
