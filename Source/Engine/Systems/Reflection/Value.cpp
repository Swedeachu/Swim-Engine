#include "Engine/Systems/Reflection/Value.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Engine
{

	namespace
	{

		struct KindName
		{
			ValueKind Kind;
			std::string_view Name;
		};

		constexpr KindName KindNames[] = {
			{ ValueKind::None, "None" },
			{ ValueKind::Bool, "Bool" },
			{ ValueKind::Int, "Int" },
			{ ValueKind::Float, "Float" },
			{ ValueKind::Vec2, "Vec2" },
			{ ValueKind::Vec3, "Vec3" },
			{ ValueKind::Vec4, "Vec4" },
			{ ValueKind::Color, "Color" },
			{ ValueKind::String, "String" },
			{ ValueKind::Enum, "Enum" },
			{ ValueKind::Entity, "Entity" },
			{ ValueKind::Asset, "Asset" },
			{ ValueKind::List, "List" },
			{ ValueKind::Object, "Object" },
			{ ValueKind::Opaque, "Opaque" },
		};

		auto LowerBound(const ValueObject& object, std::string_view name)
		{
			return std::lower_bound(object.begin(), object.end(), name,
				[](const ValueField& field, std::string_view text)
				{
					return field.Name < text;
				});
		}

	} // namespace

	std::string_view ToString(ValueKind kind)
	{
		for (const auto& entry : KindNames)
		{
			if (entry.Kind == kind)
			{
				return entry.Name;
			}
		}

		return "Unknown";
	}

	bool ParseValueKind(std::string_view text, ValueKind& kind)
	{
		for (const auto& entry : KindNames)
		{
			if (entry.Name == text)
			{
				kind = entry.Kind;
				return true;
			}
		}

		return false;
	}

	Value Value::MakeBool(bool value)
	{
		Value result;
		result.kind = ValueKind::Bool;
		result.data = value;
		return result;
	}

	Value Value::MakeInt(std::int64_t value)
	{
		Value result;
		result.kind = ValueKind::Int;
		result.data = value;
		return result;
	}

	Value Value::MakeFloat(double value)
	{
		Value result;
		result.kind = ValueKind::Float;
		result.data = value;
		return result;
	}

	Value Value::MakeVec2(float x, float y)
	{
		Value result;
		result.kind = ValueKind::Vec2;
		result.data = std::array<float, 4>{ x, y, 0.0f, 0.0f };
		return result;
	}

	Value Value::MakeVec3(float x, float y, float z)
	{
		Value result;
		result.kind = ValueKind::Vec3;
		result.data = std::array<float, 4>{ x, y, z, 0.0f };
		return result;
	}

	Value Value::MakeVec4(float x, float y, float z, float w)
	{
		Value result;
		result.kind = ValueKind::Vec4;
		result.data = std::array<float, 4>{ x, y, z, w };
		return result;
	}

	Value Value::MakeColor(float r, float g, float b, float a)
	{
		Value result;
		result.kind = ValueKind::Color;
		result.data = std::array<float, 4>{ r, g, b, a };
		return result;
	}

	Value Value::MakeString(std::string text)
	{
		Value result;
		result.kind = ValueKind::String;
		result.data = std::move(text);
		return result;
	}

	Value Value::MakeEnum(std::string choice)
	{
		Value result;
		result.kind = ValueKind::Enum;
		result.data = std::move(choice);
		return result;
	}

	Value Value::MakeEntity(std::uint64_t id)
	{
		Value result;
		result.kind = ValueKind::Entity;
		result.data = static_cast<std::int64_t>(id);
		return result;
	}

	Value Value::MakeAsset(std::string path)
	{
		Value result;
		result.kind = ValueKind::Asset;
		result.data = std::move(path);
		return result;
	}

	Value Value::MakeList(ValueList items)
	{
		Value result;
		result.kind = ValueKind::List;
		result.data = std::move(items);
		return result;
	}

	Value Value::MakeObject(ValueObject fields)
	{
		Value result;
		result.kind = ValueKind::Object;
		std::stable_sort(fields.begin(), fields.end(),
			[](const ValueField& a, const ValueField& b)
			{
				return a.Name < b.Name;
			});
		result.data = std::move(fields);
		return result;
	}

	Value Value::MakeOpaque(std::uint8_t kind, std::string bytes)
	{
		Value result;
		result.kind = ValueKind::Opaque;
		result.opaqueKind = kind;
		result.data = std::move(bytes);
		return result;
	}

	bool Value::AsBool(bool fallback) const
	{
		switch (kind)
		{
		case ValueKind::Bool:
			return std::get<bool>(data);
		case ValueKind::Int:
			return std::get<std::int64_t>(data) != 0;
		case ValueKind::Float:
			return std::get<double>(data) != 0.0;
		default:
			return fallback;
		}
	}

	std::int64_t Value::AsInt(std::int64_t fallback) const
	{
		switch (kind)
		{
		case ValueKind::Bool:
			return std::get<bool>(data) ? 1 : 0;
		case ValueKind::Int:
			return std::get<std::int64_t>(data);
		case ValueKind::Float:
		{
			const double number = std::get<double>(data);
			// Outside this range the conversion is undefined.
			return std::isfinite(number) && std::abs(number) < 9.0e18 ? static_cast<std::int64_t>(std::llround(number)) : fallback;
		}
		default:
			return fallback;
		}
	}

	double Value::AsNumber(double fallback) const
	{
		switch (kind)
		{
		case ValueKind::Bool:
			return std::get<bool>(data) ? 1.0 : 0.0;
		case ValueKind::Int:
			return static_cast<double>(std::get<std::int64_t>(data));
		case ValueKind::Float:
			return std::get<double>(data);
		default:
			return fallback;
		}
	}

	std::uint64_t Value::AsEntity() const
	{
		return kind == ValueKind::Entity || kind == ValueKind::Int ? static_cast<std::uint64_t>(std::get<std::int64_t>(data)) : 0;
	}

	int Value::GetComponentCount() const
	{
		switch (kind)
		{
		case ValueKind::Vec2:
			return 2;
		case ValueKind::Vec3:
			return 3;
		case ValueKind::Vec4:
		case ValueKind::Color:
			return 4;
		default:
			return 0;
		}
	}

	std::array<float, 4> Value::AsVector(const std::array<float, 4>& fallback) const
	{
		std::array<float, 4> result = fallback;
		const int count = GetComponentCount();

		if (count > 0)
		{
			const auto& source = std::get<std::array<float, 4>>(data);
			std::copy_n(source.begin(), count, result.begin());
		}

		return result;
	}

	const std::string& Value::AsString() const
	{
		static const std::string empty;
		const auto* text = std::get_if<std::string>(&data);
		return text ? *text : empty;
	}

	const ValueList& Value::GetList() const
	{
		static const ValueList empty;
		const auto* list = std::get_if<ValueList>(&data);
		return list ? *list : empty;
	}

	const ValueObject& Value::GetFields() const
	{
		static const ValueObject empty;
		const auto* object = std::get_if<ValueObject>(&data);
		return object ? *object : empty;
	}

	bool Value::operator==(const Value& other) const
	{
		return kind == other.kind && opaqueKind == other.opaqueKind && data == other.data;
	}

	const Value* FindField(const ValueObject& object, std::string_view name)
	{
		const auto found = LowerBound(object, name);
		return found != object.end() && found->Name == name ? &found->Item : nullptr;
	}

	void SetField(ValueObject& object, std::string_view name, Value value)
	{
		const auto index = LowerBound(object, name) - object.begin();

		if (index < static_cast<std::ptrdiff_t>(object.size()) && object[static_cast<std::size_t>(index)].Name == name)
		{
			object[static_cast<std::size_t>(index)].Item = std::move(value);
			return;
		}

		object.insert(object.begin() + index, ValueField{ std::string(name), std::move(value) });
	}

	bool RemoveField(ValueObject& object, std::string_view name)
	{
		const auto index = LowerBound(object, name) - object.begin();

		if (index >= static_cast<std::ptrdiff_t>(object.size()) || object[static_cast<std::size_t>(index)].Name != name)
		{
			return false;
		}

		object.erase(object.begin() + index);
		return true;
	}

	bool RenameField(ValueObject& object, std::string_view from, std::string_view to)
	{
		const Value* found = FindField(object, from);

		if (!found)
		{
			return false;
		}

		Value moved = *found;
		RemoveField(object, from);
		SetField(object, to, std::move(moved));
		return true;
	}

} // namespace Engine
