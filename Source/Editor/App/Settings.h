#pragma once

#include "Editor/Core/DockLayout.h"
#include "Editor/Core/ViewMode.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace SwimEditor
{

	// Metres a second, without Shift or Ctrl.
	inline constexpr double MinCameraSpeed = 0.5;
	inline constexpr double MaxCameraSpeed = 60.0;

	struct RecentProject
	{
		std::string File; // The project file, UTF-8.
		std::string Name;
		std::int64_t Opened = 0; // Seconds since 1970.
	};

	// What the editor remembers for this user, over all projects.
	struct EditorSettings
	{
		std::vector<RecentProject> Recent; // The last one opened first.
		DockLayout Layout = DockLayout::MakeDefault();
		std::string LastFolder; // Where new projects go.
		std::string CodeEditor; // A command with {file} and {line}; "": found by itself.
		double InterfaceScale = 0.0; // 0: as the display says.
		double AutosaveSeconds = 60.0;
		double CameraSpeed = 8.0;
		double MouseSensitivity = 0.16;
		double SnapMove = 0.5;
		double SnapAngle = 15.0;
		double SnapScale = 0.1;
		bool SnapOn = false;
		bool SnapGround = false; // Points of splines stay on what is under them.
		bool ShowGrid = true;
		bool ShowIcons = true;
		bool ShowUi = true; // Interfaces of a scene while it is edited.
		bool ReopenLast = false;
		ViewMode PlayView = ViewMode::Normal; // When Play starts. Normal: as it is.
		bool AgentAccess = false; // On at every start.
		std::vector<std::string> TrustedFolders; // Projects whose code may run (docs/Editor.md, "Trust").
		std::map<std::string, bool> PluginSwitches; // On or off, where the user chose.
		std::vector<std::string> PluginPanels;		// Their names, for the layout.

		void Load(const std::filesystem::path& file); // Keeps the defaults for what it lacks.

		bool Save(const std::filesystem::path& file) const;

		void Remember(const std::string& projectFile, const std::string& name);

		void Forget(const std::string& projectFile);
	};

} // namespace SwimEditor
