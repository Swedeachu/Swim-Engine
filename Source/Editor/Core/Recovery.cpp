#include "Editor/Core/Recovery.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/Tooling/Json.h"

namespace SwimEditor
{

	using Swim::Tooling::Json;

	namespace
	{

		constexpr const char* SceneName = "Recovery.swimscene";
		constexpr const char* IndexName = "Recovery.json"; // Written last: without it there is nothing to recover.

	} // namespace

	std::filesystem::path GetRecoveryFolder(const Engine::Project& project)
	{
		return project.GetPrivateFolder() / "Recovery";
	}

	bool WriteRecovery(const std::filesystem::path& folder, const RecoveryData& data, std::string* error)
	{
		std::error_code code;
		std::filesystem::create_directories(folder, code);

		if (!Engine::SaveSceneFile(folder / SceneName, data.Document, error))
		{
			return false;
		}

		Json index = Json::MakeObject();
		index["Scene"] = Json(data.Scene);
		Json assets = Json::MakeObject();

		for (const auto& [path, fields] : data.Assets)
		{
			assets[path] = Json(Engine::DumpFields(fields));
		}

		index["Assets"] = std::move(assets);
		return Swim::Platform::WriteFileAtomic(folder / IndexName, index.Dump(2) + "\n", error);
	}

	std::optional<RecoveryData> ReadRecovery(const std::filesystem::path& folder)
	{
		const auto text = Swim::Platform::ReadWholeTextFile(folder / IndexName);
		const auto index = text ? Json::TryParse(*text) : std::nullopt;

		if (!index)
		{
			return std::nullopt;
		}

		auto document = Engine::LoadSceneFile(folder / SceneName);

		if (!document)
		{
			return std::nullopt;
		}

		RecoveryData data;
		data.Scene = (*index)["Scene"].AsString();
		data.Document = std::move(*document);

		for (const auto& [path, fields] : (*index)["Assets"].GetObject())
		{
			if (auto parsed = Engine::ParseFields(fields.AsString()))
			{
				data.Assets.emplace(path, std::move(*parsed));
			}
		}

		return data;
	}

	void ClearRecovery(const std::filesystem::path& folder)
	{
		std::error_code code;
		std::filesystem::remove(folder / IndexName, code);
		std::filesystem::remove(folder / SceneName, code);
	}

	bool SaveAll(const Engine::Project& project, const std::string& scenePath, EditSession& session, std::string* error, PrefabLibrary* prefabs)
	{
		const auto file = project.Resolve(scenePath);

		if (file.empty())
		{
			if (error)
			{
				*error = "Scenes are saved inside the project.";
			}

			return false;
		}

		const auto refuse = [error](const char* text)
		{
			if (error)
			{
				*error = text;
			}

			return false;
		};
		const bool isPrefab = scenePath.ends_with(Engine::PrefabExtension);

		if (isPrefab && session.GetDocument().GetChildren(0).size() != 1)
		{
			return refuse("A prefab has exactly one entity at the top. Put the others under it.");
		}

		std::error_code code;
		std::filesystem::create_directories(file.parent_path(), code);

		for (const auto& [path, fields] : session.GetAssets())
		{
			const auto target = project.Resolve("Assets/" + path);

			if (target.empty() || !Swim::Platform::WriteFileAtomic(target, Engine::DumpFields(fields), error))
			{
				return false;
			}
		}

		Engine::SceneDocument document = session.GetDocument();

		if (prefabs)
		{
			prefabs->StoreOverrides(document);
		}

		if (!Engine::SaveSceneFile(file, document, error))
		{
			return false;
		}

		session.MarkSaved();
		return true;
	}

} // namespace SwimEditor
