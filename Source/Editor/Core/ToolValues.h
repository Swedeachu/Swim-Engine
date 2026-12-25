#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <functional>
#include <string>

// Reflected values as the plain JSON that tools speak: numbers, "text", [x, y, z]. Scene files
// have their own text form, which loses nothing; this one is for writing by hand.
namespace SwimEditor
{

	Swim::Tooling::Json ToPlainJson(const Engine::Value& value);

	Swim::Tooling::Json ToPlainJson(const Engine::ValueObject& fields);

	struct ToolNames
	{
		// The id for an entity given by its name; 0 when there is none or more than one.
		std::function<std::uint64_t(const std::string& name)> FindEntity;
		// Whether an asset path (without "Assets/") leads to a file.
		std::function<bool(const std::string& path)> HasAsset;
		// The type a field that names a data asset wants, when the file is not one; "" when it is.
		std::function<std::string(const Engine::FieldDesc& field, const std::string& path)> FindWrongType;
	};

	// Strict, unlike the reading of files: what does not fit throws std::invalid_argument with
	// what would.
	Engine::Value FromPlainJson(const Engine::FieldDesc& field, const Swim::Tooling::Json& json, const ToolNames& names);

	// Puts the fields of a JSON object into a component's.
	void ApplyPlainJson(const Engine::TypeDesc& type, Engine::ValueObject& fields, const Swim::Tooling::Json& json, const ToolNames& names);

	// A component as { "name", "category", "fields": [ { "name", "kind", "default", "min", ... } ] }.
	Swim::Tooling::Json DescribeType(const Engine::TypeDesc& type, bool withFields);

	// Every number there is in a JSON array of `count`; throws otherwise.
	std::array<float, 4> ReadNumbers(const Swim::Tooling::Json& json, std::size_t low, std::size_t high, const std::string& what);

} // namespace SwimEditor
