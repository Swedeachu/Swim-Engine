#include "Engine/Systems/Project/ProjectCheck.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <algorithm>

namespace Engine
{

	namespace
	{

		class Checker
		{

		  public:

			Checker(const Project& project, const TypeRegistry& types, std::vector<std::string>& problems)
				: project(project), types(types), problems(problems)
			{
			}

			void Fields(const std::string& where, const TypeDesc& type, const ValueObject& fields)
			{
				CheckFields(type, fields, where, true, problems);
				Assets(where, type, fields);
			}

			void Scene(const std::filesystem::path& file)
			{
				const std::string path = project.MakeRelative(file);
				std::string error;
				const auto document = LoadSceneFile(file, &error);

				if (!document)
				{
					problems.push_back(path + " cannot be read: " + error);
					return;
				}

				Record(path + " settings", document->Settings);

				for (const EntityRecord& entity : document->GetEntities())
				{
					Record(path + " " + entity.Name, entity);
				}
			}

		  private:

			void Assets(const std::string& where, const TypeDesc& type, const ValueObject& fields)
			{
				for (const ValueField& field : fields)
				{
					if (const FieldDesc* desc = type.FindField(field.Name))
					{
						Asset(where, *desc, field.Item);
					}
				}
			}

			void Asset(const std::string& where, const FieldDesc& field, const Value& value)
			{
				for (const Value& item : value.GetList())
				{
					Asset(where, field, item);
				}

				if (value.GetKind() == ValueKind::Object && field.Struct)
				{
					Assets(where, *field.Struct, value.GetFields());
				}

				if (value.GetKind() != ValueKind::Asset || value.AsString().empty())
				{
					return;
				}

				const auto file = project.GetAssetsFolder() / Swim::Platform::PathFromUtf8(value.AsString());

				if (!std::filesystem::exists(file))
				{
					problems.push_back(where + ": there is no " + value.AsString());
				}
				else if (const TypeDesc* target = types.GetTarget(field))
				{
					const auto text = Swim::Platform::ReadWholeTextFile(file);
					const auto data = text ? ParseFields(*text) : std::nullopt;

					if (data && types.FindAsset(value.AsString(), *data) != target)
					{
						problems.push_back(where + ": " + field.Name + " wants a " + target->Name + ", which " + value.AsString() + " is not");
					}
				}
			}

			void Record(const std::string& where, const EntityRecord& record)
			{
				for (const ComponentRecord& component : record.Components)
				{
					if (component.Type == PrefabLinkType)
					{
						continue;
					}

					const TypeDesc* type = types.Find(component.Type);

					if (!type)
					{
						problems.push_back(where + ": no type is called " + component.Type);
						continue;
					}

					ComponentRecord upgraded = component;
					UpgradeComponent(types, upgraded);
					Fields(where, *type, upgraded.Fields);
				}
			}

			const Project& project;
			const TypeRegistry& types;
			std::vector<std::string>& problems;

		};

	} // namespace

	std::vector<std::string> FindProjectProblems(const std::filesystem::path& folder, const TypeRegistry& types)
	{
		std::vector<std::string> problems;
		std::string error;
		const auto project = Project::Load(folder, &error);

		if (!project)
		{
			return { error };
		}

		std::error_code code;

		if (!std::filesystem::is_regular_file(project->Resolve(project->StartupScene), code))
		{
			problems.push_back("The project starts with " + project->StartupScene + ", which is not there");
		}

		Checker checker(*project, types, problems);

		for (std::filesystem::recursive_directory_iterator it(project->GetScenesFolder(), code), end; !code && it != end; it.increment(code))
		{
			if (it->path().extension() == SceneExtension)
			{
				checker.Scene(it->path());
			}
		}

		SceneContent content(types);
		content.SetRoot(project->GetAssetsFolder(), {});

		for (std::filesystem::recursive_directory_iterator it(project->GetAssetsFolder(), code), end; !code && it != end; it.increment(code))
		{
			std::string path = project->MakeRelative(it->path());
			path.erase(0, std::string_view("Assets/").size());
			const bool isData = path.ends_with(DataExtension);

			if (!isData && !types.FindAsset(path))
			{
				continue;
			}

			auto fields = content.LoadFields(path, &error);
			const TypeDesc* type = fields ? types.FindAsset(path, *fields) : nullptr;

			if (!fields)
			{
				problems.push_back(path + ": " + error);
			}
			else if (!type)
			{
				const Value* name = FindField(*fields, DataTypeField);
				problems.push_back(path + ": " + (name ? "no data asset type is called " + name->AsString() : "it does not say its type"));
			}
			else
			{
				if (isData)
				{
					UpgradeData(*type, *fields);
				}

				checker.Fields(path, *type, *fields);
			}
		}

		return problems;
	}

} // namespace Engine
