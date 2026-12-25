#include "Editor/Core/ToolValues.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace SwimEditor
{

	using Engine::FieldDesc;
	using Engine::Value;
	using Engine::ValueKind;
	using Swim::Tooling::Json;

	namespace
	{

		// Floats as people write them: 0.1, not 0.10000000149.
		double Tidy(double value)
		{
			const double rounded = std::round(value * 1.0e6) / 1.0e6;
			return static_cast<float>(rounded) == static_cast<float>(value) ? rounded : value;
		}

		std::string Join(const std::vector<std::string>& words)
		{
			std::string text;

			for (const std::string& word : words)
			{
				text += (text.empty() ? "" : ", ") + word;
			}

			return text;
		}

		Value Convert(const FieldDesc& field, ValueKind kind, const Json& json, const ToolNames& names)
		{
			const auto fail = [&](const std::string& wanted)
			{
				throw std::invalid_argument(field.Name + " wants " + wanted + ", not " + json.Dump().substr(0, 80) + ".");
			};
			const auto number = [&]
			{
				if (!json.IsNumber() || !std::isfinite(json.AsNumber()))
				{
					fail("a number");
				}

				const double value = json.AsNumber();

				if (value < field.Options.Min || value > field.Options.Max)
				{
					const auto text = [](double limit)
					{
						return std::isfinite(limit) ? Json(limit).Dump() : std::string("any");
					};
					fail("a number from " + text(field.Options.Min) + " to " + text(field.Options.Max));
				}

				return value;
			};

			switch (kind)
			{
			case ValueKind::Bool:
				if (!json.IsBool())
				{
					fail("true or false");
				}

				return Value::MakeBool(json.AsBool());
			case ValueKind::Int:
				if (const double value = number(); value == std::floor(value) && std::abs(value) <= 9.007e15)
				{
					return Value::MakeInt(static_cast<std::int64_t>(value));
				}

				fail("a whole number");
				break;
			case ValueKind::Float:
				return Value::MakeFloat(number());
			case ValueKind::Vec2:
			{
				const auto v = ReadNumbers(json, 2, 2, field.Name);
				return Value::MakeVec2(v[0], v[1]);
			}
			case ValueKind::Vec3:
			{
				const auto v = ReadNumbers(json, 3, 3, field.Name);
				return Value::MakeVec3(v[0], v[1], v[2]);
			}
			case ValueKind::Vec4:
			{
				const auto v = ReadNumbers(json, 4, 4, field.Name);
				return Value::MakeVec4(v[0], v[1], v[2], v[3]);
			}
			case ValueKind::Color:
			{
				const auto v = ReadNumbers(json, 3, 4, field.Name);
				return Value::MakeColor(v[0], v[1], v[2], json.Size() == 4 ? v[3] : 1.0f);
			}
			case ValueKind::String:
				if (!json.IsString())
				{
					fail("text");
				}

				return Value::MakeString(json.AsString());
			case ValueKind::Enum:
				if (std::find(field.Options.Choices.begin(), field.Options.Choices.end(), json.AsString()) == field.Options.Choices.end())
				{
					fail("one of " + Join(field.Options.Choices));
				}

				return Value::MakeEnum(json.AsString());
			case ValueKind::Entity:
			{
				if (json.IsNull())
				{
					return Value::MakeEntity(0);
				}

				if (json.IsNumber() && json.AsNumber() >= 0)
				{
					return Value::MakeEntity(static_cast<std::uint64_t>(json.AsInt()));
				}

				const std::uint64_t id = json.IsString() && names.FindEntity ? names.FindEntity(json.AsString()) : 0;

				if (id == 0)
				{
					fail("the id of an entity, or a name that only one has");
				}

				return Value::MakeEntity(id);
			}
			case ValueKind::Asset:
			{
				if (!json.IsString() && !json.IsNull())
				{
					fail("a path under Assets");
				}

				std::string path = json.AsString();
				path = path.starts_with("Assets/") ? path.substr(7) : path;

				if (!path.empty() && names.HasAsset && !names.HasAsset(path))
				{
					fail("a file that exists under Assets (asset_list shows them)");
				}

				if (const std::string wanted = !path.empty() && names.FindWrongType ? names.FindWrongType(field, path) : std::string(); !wanted.empty())
				{
					fail("a data asset of the type " + wanted + " (data_list shows them)");
				}

				return Value::MakeAsset(std::move(path));
			}
			case ValueKind::List:
			{
				if (!json.IsArray())
				{
					fail("a list");
				}

				Engine::ValueList items;

				for (const Json& item : json.GetArray())
				{
					items.push_back(Convert(field, field.Element, item, names));
				}

				return Value::MakeList(std::move(items));
			}
			case ValueKind::Object:
				if (field.Struct && json.IsObject())
				{
					Engine::ValueObject fields = field.Struct->GetDefaults();
					ApplyPlainJson(*field.Struct, fields, json, names);
					return Value::MakeObject(std::move(fields));
				}

				fail("an object with its fields");
				break;
			default:
				fail("nothing a tool can give");
			}

			return {};
		}

	} // namespace

	std::array<float, 4> ReadNumbers(const Json& json, std::size_t low, std::size_t high, const std::string& what)
	{
		std::array<float, 4> numbers{ 0, 0, 0, 0 };
		const auto& items = json.GetArray();
		bool good = json.IsArray() && items.size() >= low && items.size() <= high;

		for (std::size_t i = 0; good && i < items.size(); ++i)
		{
			good = items[i].IsNumber() && std::isfinite(items[i].AsFloat());
			numbers[i] = items[i].AsFloat();
		}

		if (!good)
		{
			throw std::invalid_argument(what + " wants a list of " + std::to_string(low) + (high > low ? " or " + std::to_string(high) : std::string()) + " numbers, not " +
				json.Dump().substr(0, 80) + ".");
		}

		return numbers;
	}

	Json ToPlainJson(const Value& value)
	{
		switch (value.GetKind())
		{
		case ValueKind::Bool:
			return Json(value.AsBool());
		case ValueKind::Int:
			return Json(value.AsInt());
		case ValueKind::Float:
			return Json(Tidy(value.AsNumber()));
		case ValueKind::Vec2:
		case ValueKind::Vec3:
		case ValueKind::Vec4:
		case ValueKind::Color:
		{
			Json list = Json::MakeArray();
			const auto parts = value.AsVector();

			for (int i = 0; i < value.GetComponentCount(); ++i)
			{
				list.Push(Json(Tidy(static_cast<double>(parts[static_cast<std::size_t>(i)]))));
			}

			return list;
		}
		case ValueKind::Entity:
			return Json(value.AsEntity());
		case ValueKind::List:
		{
			Json list = Json::MakeArray();

			for (const Value& item : value.GetList())
			{
				list.Push(ToPlainJson(item));
			}

			return list;
		}
		case ValueKind::Object:
			return ToPlainJson(value.GetFields());
		case ValueKind::None:
		case ValueKind::Opaque:
			return Json();
		default:
			return Json(value.AsString());
		}
	}

	Json ToPlainJson(const Engine::ValueObject& fields)
	{
		Json object = Json::MakeObject();

		for (const Engine::ValueField& field : fields)
		{
			if (!field.Name.starts_with('$')) // A data asset's type and version.
			{
				object[field.Name] = ToPlainJson(field.Item);
			}
		}

		return object;
	}

	Value FromPlainJson(const FieldDesc& field, const Json& json, const ToolNames& names)
	{
		return Convert(field, field.Kind, json, names);
	}

	void ApplyPlainJson(const Engine::TypeDesc& type, Engine::ValueObject& fields, const Json& json, const ToolNames& names)
	{
		if (!json.IsObject())
		{
			throw std::invalid_argument(type.Name + " wants an object with its fields.");
		}

		for (const auto& [name, value] : json.GetObject())
		{
			const FieldDesc* field = type.FindField(name);

			if (!field)
			{
				std::vector<std::string> known;

				for (const FieldDesc& each : type.Fields)
				{
					known.push_back(each.Name);
				}

				throw std::invalid_argument(type.Name + " has no field " + name + ". It has: " + Join(known) + ".");
			}

			if (HasFlag(field->Options.Flags, Engine::FieldFlags::ReadOnly))
			{
				throw std::invalid_argument(type.Name + "." + name + " can only be read.");
			}

			try
			{
				const Value* now = field->Struct && field->Kind == ValueKind::Object ? FindField(fields, name) : nullptr;

				if (now && value.IsObject())
				{
					Engine::ValueObject inner = now->GetFields(); // What is not given stays.
					ApplyPlainJson(*field->Struct, inner, value, names);
					SetField(fields, name, Value::MakeObject(std::move(inner)));
					continue;
				}

				SetField(fields, name, FromPlainJson(*field, value, names));
			}
			catch (const std::invalid_argument& error)
			{
				throw std::invalid_argument(type.Name + "." + error.what());
			}
		}
	}

	Json DescribeType(const Engine::TypeDesc& type, bool withFields)
	{
		constexpr const char* kinds[] = { "component", "behaviour", "scene setting", "asset", "data asset", "part of others" };
		Json json = Json::MakeObject();
		json["name"] = type.Name;
		json["kind"] = kinds[static_cast<std::size_t>(type.Kind)];
		json["category"] = type.Options.Category;

		if (!type.Options.Tooltip.empty())
		{
			json["about"] = type.Options.Tooltip;
		}

		if (!type.Module.empty())
		{
			json["module"] = type.Module; // The game's own code.
		}

		if (!withFields)
		{
			return json;
		}

		Json fields = Json::MakeArray();
		const Engine::ValueObject& defaults = type.GetDefaults();

		for (const FieldDesc& field : type.Fields)
		{
			Json entry = Json::MakeObject();
			entry["name"] = field.Name;
			entry["kind"] = std::string(ToString(field.Kind)) + (field.Kind == ValueKind::List ? " of " + std::string(ToString(field.Element)) : std::string());

			if (field.Struct)
			{
				entry["of"] = field.Struct->Name; // types_list knows it.
			}

			if (const Value* value = FindField(defaults, field.Name))
			{
				entry["default"] = ToPlainJson(*value);
			}

			if (!field.Options.Tooltip.empty())
			{
				entry["about"] = field.Options.Tooltip;
			}

			if (std::isfinite(field.Options.Min))
			{
				entry["min"] = field.Options.Min;
			}

			if (std::isfinite(field.Options.Max))
			{
				entry["max"] = field.Options.Max;
			}

			if (!field.Options.Choices.empty())
			{
				Json choices = Json::MakeArray();

				for (const std::string& choice : field.Options.Choices)
				{
					choices.Push(Json(choice));
				}

				entry["choices"] = std::move(choices);
			}

			if (!field.Options.Extensions.empty())
			{
				entry["files"] = field.Options.Extensions;
			}

			if (!field.Options.OnlyWhen.empty())
			{
				entry["onlyWhen"] = field.Options.OnlyWhen + " is " + Join(field.Options.OnlyValues);
			}

			fields.Push(std::move(entry));
		}

		json["fields"] = std::move(fields);
		return json;
	}

} // namespace SwimEditor
