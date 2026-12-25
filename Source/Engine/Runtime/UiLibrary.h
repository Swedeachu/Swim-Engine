#pragma once

#include "Engine/Runtime/UiParts.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace Swim::Text
{
	class FontCollection;
}

namespace Engine
{

	class ProjectFiles;
	class SceneContent;
	struct RenderServices;

	// What interfaces are made of, for the project that is open or played: its prefab files, its
	// fonts and its pictures, both files and those the game's code makes. The engine has one
	// (UiRuntime::GetLibrary). Main thread only.
	class UiLibrary
	{

	  public:

		void SetRender(const RenderServices* value) { render = value; }

		// Runs a line for the console: UiButton::Command.
		void SetRunner(std::function<void(const std::string&)> value) { runner = std::move(value); }

		// Another project or nothing. `content` gives picture files.
		void SetProject(std::shared_ptr<const ProjectFiles> files, const TypeRegistry* types, SceneContent* content);

		// That of the project; null without one.
		SceneContent* GetContent() const { return content; }

		// Forgets what the game's code made (its fonts), before that code goes, and all files.
		void Clear();

		// The interface in a prefab, "Assets/Ui/Pause.swimprefab". Null when it cannot be read,
		// which is said once.
		std::shared_ptr<const UiParts> Get(std::string_view path);

		// The file was written, or is shown as it is being edited. "": all of them.
		void Reload(std::string_view path);

		// Changes when a prefab may be another one now.
		std::uint64_t GetRevision() const { return revision; }

		// One the game registered, or the engine's: "" and "Regular", "Bold", "Mono".
		std::shared_ptr<const Swim::Text::FontCollection> GetFont(std::string_view name);

		// None: it is not there yet, or there is none. Ask again.
		std::optional<Swim::UI::UiImage> GetImage(const UiPicture& picture);

		// Another one when fonts and pictures have to be asked for again (UiRuntime::GetSerial, the game's code).
		std::uint64_t GetLookSerial() const;

		void Run(const std::string& command) const;

	  private:

		const RenderServices* render = nullptr;
		std::function<void(const std::string&)> runner;
		std::shared_ptr<const ProjectFiles> files;
		const TypeRegistry* types = nullptr;
		SceneContent* content = nullptr;
		std::map<std::string, std::shared_ptr<const UiParts>, std::less<>> prefabs;
		std::map<std::string, std::shared_ptr<const Swim::Text::FontCollection>, std::less<>> fonts;
		std::uint64_t fontSerial = 0;
		std::uint64_t revision = 1;

	};

} // namespace Engine
