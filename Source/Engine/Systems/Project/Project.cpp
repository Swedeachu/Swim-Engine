#include "Engine/Systems/Project/Project.h"

#include "Engine/Platform/AtomicFile.h"

#include <algorithm>

namespace Engine
{

	namespace
	{

		using Swim::Platform::PathFromUtf8;
		using Swim::Platform::PathToUtf8;
		using Swim::Tooling::Json;

		void SetError(std::string* error, std::string text)
		{
			if (error)
			{
				*error = std::move(text);
			}
		}

		std::filesystem::path FindProjectFile(const std::filesystem::path& folder, std::string& problem)
		{
			std::error_code error;
			std::filesystem::path found;

			for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
			{
				if (it->path().extension() == ProjectExtension && it->is_regular_file(error))
				{
					if (!found.empty())
					{
						problem = PathToUtf8(folder) + " holds more than one project file.";
						return {};
					}

					found = it->path();
				}
			}

			if (found.empty())
			{
				problem = "There is no " + std::string(ProjectExtension) + " file in " + PathToUtf8(folder);
			}

			return found;
		}

	} // namespace

	bool IsUsableName(std::string_view name)
	{
		const auto usable = [](char c)
		{
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
		};
		return !name.empty() && name.size() <= 64 && name.front() != ' ' && name.back() != ' ' && std::all_of(name.begin(), name.end(), usable);
	}

	std::optional<Project> Project::Load(const std::filesystem::path& path, std::string* error)
	{
		std::error_code code;
		std::string problem;
		std::filesystem::path file = std::filesystem::absolute(path, code);

		if (std::filesystem::is_directory(file, code))
		{
			file = FindProjectFile(file, problem);

			if (file.empty())
			{
				SetError(error, problem);
				return std::nullopt;
			}
		}

		const auto text = Swim::Platform::ReadWholeTextFile(file);

		if (!text)
		{
			SetError(error, "Cannot read " + PathToUtf8(file));
			return std::nullopt;
		}

		auto json = Json::TryParse(*text, &problem);

		if (!json || (*json)["Format"].AsString() != "swim.project")
		{
			SetError(error, PathToUtf8(file.filename()) + " is not a project file" + (problem.empty() ? "." : ": " + problem));
			return std::nullopt;
		}

		if ((*json)["Version"].AsInt(1) > ProjectVersion)
		{
			SetError(error, PathToUtf8(file.filename()) + " was made by a newer engine.");
			return std::nullopt;
		}

		Project project;
		project.file = file.lexically_normal();
		project.folder = project.file.parent_path();
		project.Name = (*json)["Name"].AsString();
		project.StartupScene = (*json)["StartupScene"].AsString();
		project.Module = (*json)["Module"].AsString();
		project.Company = (*json)["Company"].AsString();

		for (const Json& path : (*json)["AlwaysExport"].GetArray())
		{
			project.AlwaysExport.push_back(path.AsString());
		}

		for (const Json& path : (*json)["EngineAssets"].GetArray())
		{
			project.EngineAssets.push_back(path.AsString());
		}

		project.ExportUpscaling = (*json)["ExportUpscaling"].AsBool();
		project.StartupFilm = (*json)["StartupFilm"].AsString(project.StartupFilm);

		if (const Json* older = json->Find("OlderSettings"))
		{
			project.OlderSettingsFolder = (*older)["Folder"].AsString();

			for (const Json& prefix : (*older)["Variables"].GetArray())
			{
				project.OlderSettingsVariables.push_back(prefix.AsString());
			}
		}

		project.document = std::move(*json);

		if (project.Name.empty())
		{
			project.Name = PathToUtf8(project.file.stem());
		}

		return project;
	}

	std::optional<Project> Project::Create(const std::filesystem::path& folder, std::string_view name, std::string* error)
	{
		if (!IsUsableName(name))
		{
			SetError(error, "A project name is letters, digits, spaces, - and _.");
			return std::nullopt;
		}

		std::error_code code;
		std::string problem;
		Project project;
		project.folder = std::filesystem::absolute(folder, code).lexically_normal();

		if (std::filesystem::exists(project.folder, code) && !std::filesystem::is_empty(project.folder, code))
		{
			SetError(error, PathToUtf8(project.folder) + " is there already and not empty.");
			return std::nullopt;
		}

		std::string fileName(name);
		std::erase(fileName, ' ');
		project.file = project.folder / PathFromUtf8(fileName + std::string(ProjectExtension));
		project.Name = std::string(name);
		std::filesystem::create_directories(project.GetAssetsFolder(), code);

		if (!code)
		{
			std::filesystem::create_directories(project.GetScenesFolder(), code);
		}

		if (code)
		{
			SetError(error, "Cannot make " + PathToUtf8(project.folder) + ": " + code.message());
			return std::nullopt;
		}

		if (!project.Save(error))
		{
			return std::nullopt;
		}

		return project;
	}

	bool Project::Save(std::string* error)
	{
		if (!document.IsObject())
		{
			document = Json::MakeObject();
		}

		document["Format"] = Json("swim.project");
		document["Version"] = Json(ProjectVersion);
		document["Name"] = Json(Name);
		document["StartupScene"] = Json(StartupScene);
		document["Module"] = Json(Module);

		// Only in files that have something to say with them.
		if (!Company.empty() || document.Contains("Company"))
		{
			document["Company"] = Json(Company);
		}

		if (!AlwaysExport.empty() || document.Contains("AlwaysExport"))
		{
			document["AlwaysExport"] = Json::MakeArray();

			for (const std::string& path : AlwaysExport)
			{
				document["AlwaysExport"].Push(Json(path));
			}
		}

		if (!EngineAssets.empty() || document.Contains("EngineAssets"))
		{
			document["EngineAssets"] = Json::MakeArray();

			for (const std::string& path : EngineAssets)
			{
				document["EngineAssets"].Push(Json(path));
			}
		}

		if (StartupFilm != Project().StartupFilm || document.Contains("StartupFilm"))
		{
			document["StartupFilm"] = Json(StartupFilm);
		}

		if (ExportUpscaling || document.Contains("ExportUpscaling"))
		{
			document["ExportUpscaling"] = Json(ExportUpscaling);
		}

		if (!OlderSettingsFolder.empty() || document.Contains("OlderSettings"))
		{
			Json older = Json::MakeObject();
			older["Folder"] = Json(OlderSettingsFolder);
			older["Variables"] = Json::MakeArray();

			for (const std::string& prefix : OlderSettingsVariables)
			{
				older["Variables"].Push(Json(prefix));
			}

			document["OlderSettings"] = std::move(older);
		}

		return Swim::Platform::WriteFileAtomic(file, document.Dump(2) + "\n", error);
	}

	std::filesystem::path Project::Resolve(std::string_view relative) const
	{
		const auto path = PathFromUtf8(relative).lexically_normal();

		if (relative.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory() || path.empty() || *path.begin() == "..")
		{
			return {};
		}

		return folder / path;
	}

	std::string Project::MakeRelative(const std::filesystem::path& path) const
	{
		const auto relative = path.lexically_normal().lexically_relative(folder);

		if (relative.empty() || *relative.begin() == "..")
		{
			return {};
		}

		std::string text = PathToUtf8(relative);
		std::replace(text.begin(), text.end(), '\\', '/');
		return text;
	}

	bool IsCodeName(std::string_view name)
	{
		return !name.empty() && !(name[0] >= '0' && name[0] <= '9') &&
			std::all_of(name.begin(), name.end(),
				[](char c)
				{
					return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
				});
	}

	std::string MakeCodeName(std::string_view name)
	{
		std::string result;

		for (const char c : name)
		{
			if (IsCodeName("_" + std::string(1, c)))
			{
				result += c;
			}
		}

		return IsCodeName(result) ? result : "Game" + result;
	}

} // namespace Engine
