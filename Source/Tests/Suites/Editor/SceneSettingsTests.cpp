#include "Tests/Framework/Test.h"

#include "Editor/Core/EditOperations.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

#include <algorithm>

using namespace Engine;
using namespace SwimEditor;

namespace
{

	struct Course
	{
		int Laps = 3;
	};

	struct CourseLook
	{
		float Rain = 0.0f;
	};

} // namespace

SWIM_TEST("EditOperations", "SettingsThatCount")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	types.Component<Course>("Course", { .Replaces = { "Sky" } });
	types.Setting<CourseLook>("Course Look", { .OnlyWith = "Course" });
	const auto has = [&](const SceneDocument& document, std::string_view name)
	{
		const auto useful = GetUsefulSettings(types, document);
		return std::any_of(useful.begin(), useful.end(),
			[&](const TypeDesc* type)
			{
				return type->Name == name;
			});
	};
	SceneDocument document;
	SWIM_CHECK(has(document, "Sky") && has(document, "Look") && !has(document, "Course Look"));
	EntityRecord road = MakeEntity("Road");
	road.Id = 1;
	road.Components.push_back(MakeComponent(*types.Find("Course")));
	document.Insert(std::move(road));
	SWIM_CHECK(!has(document, "Sky") && has(document, "Look") && has(document, "Course Look"));
}
