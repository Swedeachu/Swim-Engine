#include "Editor/App/Editor.h"

#include "Editor/Core/ToolValues.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <map>

// Data assets (docs/DataAssets.md): what type a file is of, making them, the fields that are made of
// others, and the tools agents have for them.
namespace SwimEditor
{

	using Engine::FieldDesc;
	using Engine::TypeCategory;
	using Engine::TypeDesc;
	using Engine::Value;
	using Engine::ValueKind;
	using Engine::ValueList;
	using Engine::ValueObject;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Json;
	using Swim::Tooling::ToolError;

	namespace
	{

		// Everything the type has: what the value says, over the defaults.
		ValueObject Complete(const TypeDesc& type, const ValueObject& given)
		{
			ValueObject fields = type.GetDefaults();

			for (const Engine::ValueField& field : given)
			{
				SetField(fields, field.Name, field.Item);
			}

			return fields;
		}

		// What one of a list is called: its first text, or its first choice.
		std::string TitleOf(const TypeDesc& type, const ValueObject& fields, std::size_t index)
		{
			for (const FieldDesc& field : type.Fields)
			{
				const Value* item = FindField(fields, field.Name);
				const ValueKind kind = item ? item->GetKind() : ValueKind::Bool;

				if ((kind == ValueKind::String || kind == ValueKind::Enum || kind == ValueKind::Asset) && !item->AsString().empty())
				{
					const std::string text = item->AsString();
					return kind == ValueKind::Asset ? text.substr(text.rfind('/') + 1) : text;
				}
			}

			return "Item " + std::to_string(index + 1);
		}

		std::string UnderAssets(const Json& path)
		{
			const std::string given = path.AsString();
			return given.starts_with("Assets/") ? given.substr(7) : given;
		}

	} // namespace

	// --- Types ------------------------------------------------------------------------

	std::string Editor::GetDataTypeName(const std::string& path) const
	{
		if (!project || !path.starts_with("Assets/") || !path.ends_with(Engine::DataExtension))
		{
			return {};
		}

		const auto nameIn = [](const ValueObject& fields)
		{
			const Value* name = FindField(fields, Engine::DataTypeField);
			return name ? name->AsString() : std::string();
		};

		if (const ValueObject* edited = session.FindAsset(path.substr(7)))
		{
			return nameIn(*edited);
		}

		KnownData& known = knownData[path];

		if (known.Looked != dataLooks + 1)
		{
			std::error_code code;
			const std::int64_t time = std::filesystem::last_write_time(project->Resolve(path), code).time_since_epoch().count();
			known.Looked = dataLooks + 1;

			if (known.Time != time)
			{
				known.Time = time;
				const auto text = Swim::Platform::ReadWholeTextFile(project->Resolve(path));
				const auto fields = text ? Engine::ParseFields(*text) : std::nullopt;
				known.Type = fields ? nameIn(*fields) : std::string();
			}
		}

		return known.Type;
	}

	const TypeDesc* Editor::GetAssetType(const std::string& path) const
	{
		if (!path.ends_with(Engine::DataExtension))
		{
			return types.FindAsset(path);
		}

		const TypeDesc* type = types.Find(GetDataTypeName(path));
		return type && type->Kind == TypeCategory::Data ? type : nullptr;
	}

	Color Editor::GetDataColor(const TypeDesc* type) const
	{
		if (!type)
		{
			return Style::TextFaint;
		}

		if (type->Options.Tint != 0)
		{
			return Hex(type->Options.Tint);
		}

		// Always the same one for a type, and another for most others.
		constexpr std::uint32_t tints[] = { 0x5fb3f2, 0xf2a65f, 0x7fd18b, 0xe07fa8, 0xb79cf0, 0xe6d06a, 0x67cfc7, 0xe8816f };
		std::uint32_t sum = 0;

		for (const char c : type->Name)
		{
			sum = sum * 31 + static_cast<unsigned char>(c);
		}

		return Hex(tints[sum % std::size(tints)]);
	}

	std::vector<Gui::MenuItem> Editor::MakeDataMenu(const std::string& folder)
	{
		std::vector<Gui::MenuItem> menu;

		for (const auto& type : types.GetTypes())
		{
			if (type->Kind != TypeCategory::Data || type->Options.Hidden)
			{
				continue;
			}

			// "Race/Garage": a menu in a menu.
			std::vector<Gui::MenuItem>* place = &menu;
			std::string_view rest = type->Options.Category;

			while (!rest.empty())
			{
				const std::size_t slash = std::min(rest.find('/'), rest.size());
				const std::string part(rest.substr(0, slash));
				rest.remove_prefix(std::min(slash + 1, rest.size()));

				if (part.empty())
				{
					continue;
				}

				auto found = std::find_if(place->begin(), place->end(), [&](const Gui::MenuItem& item) { return item.Label == part && !item.Items.empty(); });

				if (found == place->end())
				{
					place->push_back({ .Label = part, .Symbol = Icon::Folder });
					found = place->end() - 1;
				}

				place = &found->Items;
			}

			place->push_back({ .Label = type->GetLabel(), .Symbol = Icon::Data,
				.Action = [this, folder, name = type->Name]
				{
					Defer(
						[this, folder, name]
						{
							assetFolder = folder;
							CreateAsset(name);
						});
				},
				.Tint = GetDataColor(type.get()) });
		}

		return menu;
	}

	// --- Fields made of others --------------------------------------------------------

	Editor::FieldEdit Editor::StructControl(Rect& area, Rect row, const FieldDesc& field, const Value& shown)
	{
		FieldEdit edit;
		edit.New = shown;
		const TypeDesc& type = *field.Struct;

		// Its fields, a little to the right, with a line that shows how far it goes.
		const auto inside = [&](const Value& value) -> std::optional<Value>
		{
			const ValueObject fields = Complete(type, value.GetFields());
			Rect inner = area;
			inner.CutLeft(10);
			const float top = inner.Y;
			const auto changed = Fields(inner, type, std::span(&fields, 1));
			gui.Fill({ area.X + 3, top, 1, inner.Y - top }, Style::Border);
			area.CutTop(inner.Y - top);

			if (!changed)
			{
				return std::nullopt;
			}

			ValueObject next = value.GetFields();
			SetField(next, changed->Field, changed->New);
			edit.Result = changed->Result;
			return Value::MakeObject(std::move(next));
		};

		if (field.Kind == ValueKind::Object)
		{
			float& closed = gui.State("Closed", 0.0f);

			if (gui.IconButton("Fold", closed > 0.0f ? Icon::ChevronRight : Icon::ChevronDown, row.CutLeft(20), closed > 0.0f ? "Show" : "Hide"))
			{
				closed = closed > 0.0f ? 0.0f : 1.0f;
			}

			gui.Text(type.GetLabel(), row, Style::TextFaint);

			if (closed <= 0.0f)
			{
				if (auto next = inside(shown))
				{
					edit.New = std::move(*next);
				}
			}

			return edit;
		}

		ValueList items = shown.GetList();
		const auto change = [&](auto&& action)
		{
			action();
			edit.New = Value::MakeList(items);
			edit.Result = { true, true };
		};
		const bool add = gui.IconButton("Add", Icon::Plus, row.CutRight(22), "Add one");
		gui.Text(std::to_string(items.size()) + (items.size() == 1 ? " item" : " items"), row, Style::TextDim);

		for (std::size_t i = 0; i < items.size() && !edit.Result.Changed; ++i)
		{
			gui.PushId(static_cast<std::uint64_t>(i));
			float& open = gui.State("Open", 0.0f);
			Rect line = area.CutTop(22);
			line.CutLeft(4);
			const bool remove = gui.IconButton("Remove", Icon::Close, line.CutRight(20), "Take it out");
			const bool up = gui.IconButton("Up", Icon::ChevronUp, line.CutRight(20), i > 0 ? "Before the one above" : std::string_view()) && i > 0;

			if (gui.Interact("Item", line).Clicked)
			{
				open = open > 0.0f ? 0.0f : 1.0f;
			}

			gui.DrawIcon(open > 0.0f ? Icon::ChevronDown : Icon::ChevronRight, line.CutLeft(16), Style::TextDim, 14.0f);
			line.CutLeft(4);
			gui.Text(TitleOf(type, Complete(type, items[i].GetFields()), i), line, gui.IsHovered(line) ? Style::TextStrong : Style::Text);

			if (remove)
			{
				change([&] { items.erase(items.begin() + static_cast<std::ptrdiff_t>(i)); });
			}
			else if (up)
			{
				change([&] { std::swap(items[i], items[i - 1]); });
			}
			else if (open > 0.0f)
			{
				if (auto next = inside(items[i]))
				{
					items[i] = std::move(*next);
					edit.New = Value::MakeList(items);
				}
			}

			gui.PopId();
		}

		if (add)
		{
			change([&] { items.push_back(items.empty() ? Value::MakeObject(type.GetDefaults()) : items.back()); });
		}

		return edit;
	}

	// --- For agents -------------------------------------------------------------------

	void Editor::RegisterDataTools()
	{
		namespace Schema = Swim::Tooling::Schema;
		const auto add = [this](const char* name, const char* description, Json schema, std::function<Json(const Json&)> handler)
		{
			agentServer->Register({ name, description, std::move(schema), std::move(handler), {} });
		};
		const auto anything = [](const char* text)
		{
			Json schema = Json::MakeObject();
			schema["description"] = text;
			return schema;
		};
		const auto answer = [this](const std::string& path, const TypeDesc& type, const ValueObject& fields)
		{
			Json json = Json::MakeObject();
			json["path"] = "Assets/" + path;
			json["type"] = type.Name;
			json["fields"] = ToPlainJson(Complete(type, fields));
			std::vector<std::string> problems;
			CheckFields(type, fields, path, false, problems);

			for (const std::string& problem : problems)
			{
				json["problems"].Push(Json(problem));
			}

			return json;
		};
		// Its type, and its fields as they are in the editor now.
		const auto read = [this](const std::string& path) -> std::pair<const TypeDesc*, ValueObject>
		{
			std::string error;
			const ValueObject* edited = session.FindAsset(path);
			auto fields = edited ? std::optional(*edited) : content.LoadFields(path, &error);

			if (!fields || !path.ends_with(Engine::DataExtension))
			{
				throw ToolError(path + " cannot be read: " + (error.empty() ? std::string("it is no data asset") : error));
			}

			const TypeDesc* type = types.FindAsset(path, *fields);

			if (!type)
			{
				const Value* name = FindField(*fields, Engine::DataTypeField);
				throw ToolError(path + " is of the type " + (name ? name->AsString() : std::string("?")) + ", which this build does not have. data_types lists those there are; the game's own come with a build.");
			}

			UpgradeData(*type, *fields);
			return { type, std::move(*fields) };
		};
		const ToolNames names{ {},
			[this](const std::string& asset)
			{
				std::error_code ignored;
				const auto found = project->Resolve("Assets/" + asset);
				return !found.empty() && std::filesystem::exists(found, ignored);
			},
			[this](const Engine::FieldDesc& field, const std::string& path)
			{
				const Engine::TypeDesc* target = types.GetTarget(field);
				return target && GetAssetType("Assets/" + path) != target ? target->Name : std::string();
			} };

		add("data_types", "Types of data assets the project's code has (docs/DataAssets.md), each with its fields, defaults and limits.", Schema::Object({}),
			[this](const Json&)
			{
				ToolNeeds(false);
				Json json = Json::MakeObject();
				json["types"] = Json::MakeArray();

				for (const auto& type : types.GetTypes())
				{
					if (type->Kind == TypeCategory::Data)
					{
						json["types"].Push(DescribeType(*type, true));
					}
				}

				return json;
			});
		add("data_list", "Data assets (.swimdata files) of the project with their types.",
			Schema::Object({ { "type", Schema::String("Only of this type.") }, { "folder", Schema::String("Only in here, such as Assets/Cars.") } }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				ScanAssets();
				std::vector<std::string> paths;
				CollectAssets(Engine::DataExtension, paths);
				Json json = Json::MakeObject();
				json["files"] = Json::MakeArray();

				for (const std::string& path : paths)
				{
					const std::string type = GetDataTypeName(path);

					if ((!a.Contains("type") || a["type"].AsString() == type) && (!a.Contains("folder") || path.starts_with(a["folder"].AsString() + "/")))
					{
						Json file = Json::MakeObject();
						file["path"] = path;
						file["type"] = type;
						json["files"].Push(std::move(file));
					}
				}

				return json;
			});
		add("data_get", "The fields of a data asset, those that were never set at their defaults.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Cars/Coupe.swimdata.") } }, { "path" }),
			[this, read, answer](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = UnderAssets(a["path"]);
				const auto [type, fields] = read(path);
				return answer(path, *type, fields);
			});
		add("data_create", "Makes a data asset. The file is written at once; undo does not take it away.",
			Schema::Object({ { "type", Schema::String("One of data_types.") }, { "path", Schema::String("Such as Assets/Cars/Coupe.swimdata.") },
							   { "fields", anything("Those that are not as by default.") } },
				{ "type", "path" }),
			[this, names, answer](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = UnderAssets(a["path"]);
				const TypeDesc* type = types.Find(a["type"].AsString());
				const auto file = project->Resolve("Assets/" + path);
				std::error_code code;

				if (!type || type->Kind != TypeCategory::Data)
				{
					throw ToolError("There is no type of data asset " + a["type"].AsString() + ". data_types shows them.");
				}

				if (file.empty() || !path.ends_with(Engine::DataExtension) || !Engine::IsUsableName(PathToUtf8(PathFromUtf8(path).stem())))
				{
					throw ToolError("The path has to be under Assets and end with .swimdata.");
				}

				if (std::filesystem::exists(file, code))
				{
					throw ToolError("Assets/" + path + " exists. data_set changes it.");
				}

				ValueObject fields = MakeData(*type);

				if (a.Contains("fields"))
				{
					ApplyPlainJson(*type, fields, a["fields"], names);
				}

				std::string error;

				if (!Swim::Platform::WriteFileAtomic(file, Engine::DumpFields(fields), &error))
				{
					throw ToolError("The file could not be written: " + error);
				}

				ScanAssets();
				return answer(path, *type, fields);
			});
		add("data_set", "Changes fields of a data asset, also while the game plays: what uses it follows at once. One undo step; scene_save writes the file.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Cars/Coupe.swimdata.") },
							   { "fields", anything("Only what is to change. Of a part with fields of its own also only those; lists are given whole.") } },
				{ "path", "fields" }),
			[this, names, read, answer](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = UnderAssets(a["path"]);
				const auto [type, now] = read(path);
				ValueObject next = Complete(*type, now);
				ApplyPlainJson(*type, next, a["fields"], names);
				session.Seal();

				{
					const EditScope scope(session, "Agent: Change " + PathToUtf8(PathFromUtf8(path).stem()));
					session.PutAsset(path, now, next);
				}

				session.Seal();
				return answer(path, *type, next);
			});
		add("asset_duplicate", "Copies a file or folder of the project beside itself, under a free name. Answers with its path.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Cars/Coupe.swimdata.") } }, { "path" }),
			[this](const Json& a)
			{
				ToolNeeds(true);
				ScanAssets();
				Json json = Json::MakeObject();
				json["path"] = DuplicateAsset(a["path"].AsString());

				if (json["path"].AsString().empty())
				{
					throw ToolError(status);
				}

				return json;
			});
		add("asset_uses", "What names a file or folder: scenes, prefabs, materials, data assets, and C++ that has its path as text. As the files are saved.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Paints/Red.swimdata.") } }, { "path" }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				Json json = Json::MakeObject();
				json["uses"] = Json::MakeArray();

				for (const AssetUse& use : FindAssetUses(*project, a["path"].AsString()))
				{
					Json entry = Json::MakeObject();
					entry["file"] = use.File;
					entry["where"] = use.Where;
					json["uses"].Push(std::move(entry));
				}

				return json;
			});
	}

} // namespace SwimEditor
