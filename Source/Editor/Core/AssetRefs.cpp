#include "Editor/Core/AssetRefs.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <system_error>

namespace SwimEditor
{

	using Engine::Value;
	using Engine::ValueKind;
	using Engine::ValueObject;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		std::size_t Move(Value& value, std::string_view from, std::string_view to)
		{
			std::size_t count = 0;

			if (value.GetKind() == ValueKind::Asset)
			{
				if (auto path = MovedPath(value.AsString(), from, to); !path.empty())
				{
					value = Value::MakeAsset(std::move(path));
					return 1;
				}
			}
			else if (value.GetKind() == ValueKind::List)
			{
				auto items = value.GetList();

				for (Value& item : items)
				{
					count += Move(item, from, to);
				}

				if (count > 0)
				{
					value = Value::MakeList(std::move(items));
				}
			}
			else if (value.GetKind() == ValueKind::Object)
			{
				auto fields = value.GetFields();
				count = MoveAssetPaths(fields, from, to);

				if (count > 0)
				{
					value = Value::MakeObject(std::move(fields));
				}
			}

			return count;
		}

		bool SetError(std::string* error, std::string text)
		{
			if (error)
			{
				*error = std::move(text);
			}

			return false;
		}

	} // namespace

	void CollectAssetPaths(const Value& value, std::set<std::string>& paths)
	{
		if (value.GetKind() == ValueKind::Asset && !value.AsString().empty())
		{
			paths.insert(value.AsString());
		}

		for (const Value& item : value.GetList())
		{
			CollectAssetPaths(item, paths);
		}

		CollectAssetPaths(value.GetFields(), paths);
	}

	void CollectAssetPaths(const ValueObject& fields, std::set<std::string>& paths)
	{
		for (const auto& field : fields)
		{
			CollectAssetPaths(field.Item, paths);
		}
	}

	void CollectAssetPaths(const Engine::SceneDocument& document, std::set<std::string>& paths)
	{
		const auto collect = [&paths](const Engine::EntityRecord& record)
		{
			for (const auto& component : record.Components)
			{
				CollectAssetPaths(component.Fields, paths);
			}
		};
		collect(document.Settings);

		for (const auto& record : document.GetEntities())
		{
			collect(record);
		}
	}

	std::string MovedPath(std::string_view path, std::string_view from, std::string_view to)
	{
		if (path == from)
		{
			return std::string(to);
		}

		return path.size() > from.size() && path.starts_with(from) && path[from.size()] == '/' ? std::string(to) + std::string(path.substr(from.size()))
																							   : std::string();
	}

	std::size_t MoveAssetPaths(ValueObject& fields, std::string_view from, std::string_view to)
	{
		std::size_t count = 0;

		for (auto& field : fields)
		{
			count += Move(field.Item, from, to);
		}

		return count;
	}

	std::size_t MoveAssetPaths(Engine::EntityRecord& record, std::string_view from, std::string_view to)
	{
		std::size_t count = 0;

		for (auto& component : record.Components)
		{
			count += MoveAssetPaths(component.Fields, from, to);
		}

		return count;
	}

	namespace
	{

		void FindUses(const ValueObject& fields, const std::string& name, const std::string& before, const std::string& file, std::vector<AssetUse>& uses)
		{
			for (const auto& field : fields)
			{
				std::set<std::string> paths;
				CollectAssetPaths(field.Item, paths);

				for (const std::string& path : paths)
				{
					if (!MovedPath(path, name, "x").empty())
					{
						uses.push_back({ file, before + field.Name });
						break;
					}
				}
			}
		}

	} // namespace

	std::vector<AssetUse> FindAssetUses(const Engine::Project& project, const std::string& path)
	{
		std::vector<AssetUse> uses;
		const std::string name = path.starts_with("Assets/") ? path.substr(7) : path;

		if (path == project.StartupScene)
		{
			uses.push_back({ "The project", "the default scene" });
		}

		std::error_code code;

		for (const char* folder : { "Scenes", "Assets", "Source" })
		{
			for (std::filesystem::recursive_directory_iterator it(project.GetFolder() / folder, code), end; !code && it != end; it.increment(code))
			{
				const std::string extension = PathToUtf8(it->path().extension());
				const std::string file = project.MakeRelative(it->path());

				if (file == "Assets/Cooked" && it->is_directory())
				{
					it.disable_recursion_pending();
				}
				else if (extension == Engine::SceneExtension || extension == Engine::PrefabExtension)
				{
					if (const auto document = Engine::LoadSceneFile(it->path()))
					{
						const auto record = [&](const Engine::EntityRecord& entity, const std::string& called)
						{
							for (const auto& component : entity.Components)
							{
								FindUses(component.Fields, name, called + ", " + component.Type + ".", file, uses);
							}
						};
						record(document->Settings, "its settings");

						for (const auto& entity : document->GetEntities())
						{
							record(entity, entity.Name);
						}
					}
				}
				else if (extension.starts_with(".swim"))
				{
					const auto text = Swim::Platform::ReadWholeTextFile(it->path());

					if (const auto fields = text ? Engine::ParseFields(*text) : std::nullopt)
					{
						FindUses(*fields, name, {}, file, uses);
					}
				}
				else if (extension == ".cpp" || extension == ".h")
				{
					const auto text = Swim::Platform::ReadWholeTextFile(it->path()).value_or("");

					if (const std::size_t at = text.find("\"" + name); at != std::string::npos)
					{
						uses.push_back({ file, "line " + std::to_string(1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')) });
					}
				}
			}
		}

		return uses;
	}

	bool MoveAsset(const Engine::Project& project, const std::string& from, const std::string& to, AssetMove& result, std::string* error)
	{
		const auto source = project.Resolve(from);
		const auto target = project.Resolve(to);
		std::error_code code;

		const bool isScene = from.starts_with("Scenes/") && to.starts_with("Scenes/");

		if ((!isScene && (!from.starts_with("Assets/") || !to.starts_with("Assets/"))) || source.empty() || target.empty())
		{
			return SetError(error, "Files under Assets stay under Assets, and scenes under Scenes.");
		}

		if (!std::filesystem::exists(source, code))
		{
			return SetError(error, from + " does not exist.");
		}

		if (!MovedPath(to, from, "x").empty())
		{
			return SetError(error, from == to ? "That is its name already." : "A folder cannot go into itself.");
		}

		// "cube.png" to "Cube.png" is one file on Windows.
		if (std::filesystem::exists(target, code) && !std::filesystem::equivalent(source, target, code))
		{
			return SetError(error, to + " exists already.");
		}

		std::filesystem::create_directories(target.parent_path(), code);
		std::filesystem::rename(source, target, code);

		if (code)
		{
			return SetError(error, from + " could not be moved: " + std::generic_category().message(code.value()));
		}

		if (isScene)
		{
			return true; // Only the project file and game code name scenes.
		}

		const std::string_view oldPath = std::string_view(from).substr(7);
		const std::string_view newPath = std::string_view(to).substr(7);

		for (const char* folder : { "Scenes", "Assets" })
		{
			for (std::filesystem::recursive_directory_iterator it(project.GetFolder() / folder, code), end; !code && it != end; it.increment(code))
			{
				const std::string extension = PathToUtf8(it->path().extension());
				const std::string name = project.MakeRelative(it->path());
				std::string problem;

				if (name == "Assets/Cooked" && it->is_directory())
				{
					it.disable_recursion_pending();
					continue;
				}

				if (extension == Engine::SceneExtension || extension == Engine::PrefabExtension)
				{
					auto document = Engine::LoadSceneFile(it->path(), &problem);

					if (!document)
					{
						result.Problems.push_back(name + ": " + problem);
						continue;
					}

					std::size_t count = MoveAssetPaths(document->Settings, oldPath, newPath);

					for (const auto& record : document->GetEntities())
					{
						count += MoveAssetPaths(*document->Find(record.Id), oldPath, newPath);
					}

					if (count > 0)
					{
						(Engine::SaveSceneFile(it->path(), *document, &problem) ? result.Files : result.Problems).push_back(name);
					}
				}
				else if (extension.starts_with(".swim")) // Materials, data assets, and what the game's code has files for.
				{
					const auto text = Swim::Platform::ReadWholeTextFile(it->path());
					auto fields = text ? Engine::ParseFields(*text, &problem) : std::nullopt;

					if (!fields)
					{
						result.Problems.push_back(name + ": " + problem);
					}
					else if (MoveAssetPaths(*fields, oldPath, newPath) > 0)
					{
						(Swim::Platform::WriteFileAtomic(it->path(), Engine::DumpFields(*fields), &problem) ? result.Files : result.Problems).push_back(name);
					}
				}
			}
		}

		return true;
	}

} // namespace SwimEditor
