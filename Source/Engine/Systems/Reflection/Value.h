#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Engine
{

	// What a reflected field holds. The numbers are part of the scene file format: add at the
	// end, never renumber.
	enum class ValueKind : std::uint8_t
	{
		None = 0,
		Bool = 1,
		Int = 2,
		Float = 3,
		Vec2 = 4,
		Vec3 = 5,
		Vec4 = 6,
		Color = 7,	// Linear RGBA.
		String = 8,
		Enum = 9,	// The choice's name, so that reordering the C++ enum breaks no file.
		Entity = 10, // A persistent entity id (0: none).
		Asset = 11, // A path under the project's Assets folder, with forward slashes ("" for none).
		List = 12,
		Object = 13,
		Opaque = 255, // A kind this build does not know, kept byte for byte.
	};

	std::string_view ToString(ValueKind kind);

	bool ParseValueKind(std::string_view text, ValueKind& kind);

	class Value;
	struct ValueField;

	using ValueList = std::vector<Value>;
	using ValueObject = std::vector<ValueField>; // Sorted by name (SetField keeps it so).

	// A self-describing value: the common currency of the inspector, scene files, undo and
	// tools. Plain data with no link to a scene, so it can be copied to any thread.
	class Value
	{

	  public:

		Value() = default;

		static Value MakeBool(bool value);

		static Value MakeInt(std::int64_t value);

		static Value MakeFloat(double value);

		static Value MakeVec2(float x, float y);

		static Value MakeVec3(float x, float y, float z);

		static Value MakeVec4(float x, float y, float z, float w);

		static Value MakeColor(float r, float g, float b, float a = 1.0f);

		static Value MakeString(std::string text);

		static Value MakeEnum(std::string choice);

		static Value MakeEntity(std::uint64_t id);

		static Value MakeAsset(std::string path);

		static Value MakeList(ValueList items);

		static Value MakeObject(ValueObject fields);

		static Value MakeOpaque(std::uint8_t kind, std::string bytes);

		ValueKind GetKind() const { return kind; }

		bool IsNone() const { return kind == ValueKind::None; }

		// Reads convert between the number kinds, and between vectors and colours; anything
		// else gives the fallback. So a field whose C++ type changed still loads.
		bool AsBool(bool fallback = false) const;

		std::int64_t AsInt(std::int64_t fallback = 0) const;

		double AsNumber(double fallback = 0.0) const;

		std::uint64_t AsEntity() const;

		// Missing components are taken from the fallback.
		std::array<float, 4> AsVector(const std::array<float, 4>& fallback = { 0, 0, 0, 0 }) const;

		// Strings, enum choices, asset paths and opaque bytes; empty otherwise.
		const std::string& AsString() const;

		const ValueList& GetList() const; // Empty when not a list.

		const ValueObject& GetFields() const; // Empty when not an object.

		std::uint8_t GetOpaqueKind() const { return opaqueKind; }

		// Components of a vector kind (2, 3 or 4), else 0.
		int GetComponentCount() const;

		bool operator==(const Value& other) const;

	  private:

		ValueKind kind = ValueKind::None;
		std::uint8_t opaqueKind = 0;
		std::variant<std::monostate, bool, std::int64_t, double, std::array<float, 4>, std::string, ValueList, ValueObject> data;

	};

	struct ValueField
	{
		std::string Name;
		Value Item;

		bool operator==(const ValueField& other) const { return Name == other.Name && Item == other.Item; }
	};

	const Value* FindField(const ValueObject& object, std::string_view name);

	void SetField(ValueObject& object, std::string_view name, Value value);

	bool RemoveField(ValueObject& object, std::string_view name);

	// Moves a value to another name (type upgrades); false when there is none.
	bool RenameField(ValueObject& object, std::string_view from, std::string_view to);

} // namespace Engine
