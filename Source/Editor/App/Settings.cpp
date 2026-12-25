#include "Editor/App/Settings.h"

#include "Engine/Platform/AtomicFile.h"

#include <chrono>

namespace SwimEditor
{

	using Swim::Tooling::Json;

	namespace
	{

		template <typename Self, typename Visitor> void VisitNumbers(Self& settings, const Visitor& visit)
		{
			visit("InterfaceScale", settings.InterfaceScale, 0.0, 3.0);
			visit("AutosaveSeconds", settings.AutosaveSeconds, 10.0, 3600.0);
			visit("FlySpeed", settings.CameraSpeed, MinCameraSpeed, MaxCameraSpeed);
			visit("MouseSensitivity", settings.MouseSensitivity, 0.01, 2.0);
			visit("SnapMove", settings.SnapMove, 0.001, 1000.0);
			visit("SnapAngle", settings.SnapAngle, 0.1, 180.0);
			visit("SnapScale", settings.SnapScale, 0.001, 10.0);
		}

		template <typename Self, typename Visitor> void VisitFlags(Self& settings, const Visitor& visit)
		{
			visit("SnapOn", settings.SnapOn);
			visit("SnapGround", settings.SnapGround);
			visit("ShowGrid", settings.ShowGrid);
			visit("ShowIcons", settings.ShowIcons);
			visit("ShowUi", settings.ShowUi);
			visit("ReopenLast", settings.ReopenLast);
			visit("AgentAccess", settings.AgentAccess);
		}

	} // namespace

	void EditorSettings::Load(const std::filesystem::path& file)
	{
		const auto text = Swim::Platform::ReadWholeTextFile(file);
		const auto json = text ? Json::TryParse(*text) : std::nullopt;

		if (!json)
		{
			return;
		}

		VisitNumbers(*this,
			[&](const char* name, double& value, double low, double high)
			{
				const double read = (*json)[name].AsNumber(value);
				value = read >= low && read <= high ? read : value;
			});
		VisitFlags(*this,
			[&](const char* name, bool& value)
			{
				value = (*json)[name].AsBool(value);
			});
		LastFolder = (*json)["LastFolder"].AsString();
		CodeEditor = (*json)["CodeEditor"].AsString();
		PlayView = ReadViewMode((*json)["PlayView"].AsString()).value_or(PlayView);
		std::vector<std::string> panels{ "Entities", "Scene", "Inspector", "Assets", "Console", "History", "Plugins", "Animation" };

		for (const Json& item : (*json)["PluginPanels"].GetArray())
		{
			PluginPanels.push_back(item.AsString());
			panels.push_back(item.AsString());
		}

		DockLayout::FromJson((*json)["Layout"], panels, Layout);

		for (const auto& [name, on] : (*json)["PluginSwitches"].GetObject())
		{
			PluginSwitches[name] = on.AsBool();
		}

		for (const Json& item : (*json)["Recent"].GetArray())
		{
			Recent.push_back({ item["File"].AsString(), item["Name"].AsString(), item["Opened"].AsInt() });
		}

		for (const Json& item : (*json)["TrustedFolders"].GetArray())
		{
			TrustedFolders.push_back(item.AsString());
		}

		// From before there was the question: what this user has opened so far ran its code then.
		if (!json->Contains("TrustedFolders"))
		{
			for (const RecentProject& project : Recent)
			{
				TrustedFolders.push_back(Swim::Platform::PathToUtf8(Swim::Platform::PathFromUtf8(project.File).parent_path()));
			}
		}
	}

	bool EditorSettings::Save(const std::filesystem::path& file) const
	{
		Json json = Json::MakeObject();
		VisitNumbers(*this,
			[&](const char* name, const double& value, double, double)
			{
				json[name] = Json(value);
			});
		VisitFlags(*this,
			[&](const char* name, const bool& value)
			{
				json[name] = Json(value);
			});
		json["LastFolder"] = Json(LastFolder);
		json["CodeEditor"] = Json(CodeEditor);
		json["PlayView"] = Json(std::string(ToString(PlayView)));
		json["Layout"] = Layout.ToJson();
		Json recent = Json::MakeArray();

		for (const RecentProject& project : Recent)
		{
			Json item = Json::MakeObject();
			item["File"] = Json(project.File);
			item["Name"] = Json(project.Name);
			item["Opened"] = Json(project.Opened);
			recent.Push(std::move(item));
		}

		json["Recent"] = std::move(recent);
		const auto list = [](const std::vector<std::string>& texts)
		{
			Json array = Json::MakeArray();

			for (const std::string& text : texts)
			{
				array.Push(Json(text));
			}

			return array;
		};
		json["TrustedFolders"] = list(TrustedFolders);
		json["PluginPanels"] = list(PluginPanels);
		json["PluginSwitches"] = Json::MakeObject();

		for (const auto& [name, on] : PluginSwitches)
		{
			json["PluginSwitches"][name] = Json(on);
		}

		return Swim::Platform::WriteFileAtomic(file, json.Dump(2) + "\n");
	}

	void EditorSettings::Forget(const std::string& projectFile)
	{
		std::erase_if(Recent,
			[&](const RecentProject& project)
			{
				return project.File == projectFile;
			});
	}

	void EditorSettings::Remember(const std::string& projectFile, const std::string& name)
	{
		Forget(projectFile);
		const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		Recent.insert(Recent.begin(), { projectFile, name, now });

		if (Recent.size() > 30)
		{
			Recent.resize(30);
		}
	}

} // namespace SwimEditor
