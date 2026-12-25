#include "Tests/Framework/Test.h"

#include "Editor/Core/DockLayout.h"

#include <algorithm>
#include <random>

using namespace SwimEditor;

namespace
{

	const std::vector<std::string> Panels{ "Entities", "Scene", "Inspector", "Assets", "Console", "History" };

	// Every open panel once, no empty stacks, the active tab one of the stack's.
	bool IsSound(DockLayout& layout)
	{
		std::vector<std::string> seen;
		bool sound = true;
		const auto visit = [&](const auto& self, const DockNode& node) -> void
		{
			if (node.IsSplit())
			{
				sound = sound && node.Second && node.Tabs.empty() && node.Share > 0.0f && node.Share < 1.0f;
				self(self, *node.First);
				self(self, *node.Second);
				return;
			}

			sound = sound && !node.Tabs.empty() && std::find(node.Tabs.begin(), node.Tabs.end(), node.Active) != node.Tabs.end();
			seen.insert(seen.end(), node.Tabs.begin(), node.Tabs.end());
		};
		visit(visit, layout.GetRoot());

		for (const auto& floating : layout.GetFloats())
		{
			visit(visit, floating->Node);
		}

		std::sort(seen.begin(), seen.end());
		return sound && std::adjacent_find(seen.begin(), seen.end()) == seen.end();
	}

} // namespace

SWIM_TEST("DockLayout", "AnyDraggingLeavesASoundLayoutThatSaves")
{
	DockLayout layout = DockLayout::MakeDefault();
	std::mt19937 random(3);

	for (int i = 0; i < 3000; ++i)
	{
		const std::string& panel = Panels[random() % Panels.size()];
		const std::string& other = Panels[random() % Panels.size()];

		switch (random() % 5)
		{
		case 0:

			if (panel != "Scene")
			{
				layout.Close(panel);
			}

			break;
		case 1:
			layout.Show(panel);
			SWIM_REQUIRE(layout.IsOpen(panel));
			break;
		case 2:

			if (panel != "Scene")
			{
				layout.Float(panel, 10, 20, 300, 200);
			}

			break;
		case 3:
			layout.DockRoot(panel, static_cast<DockSide>(1 + random() % 4));
			break;
		default:
			layout.Dock(panel, other, static_cast<DockSide>(random() % 5), static_cast<int>(random() % 4) - 1);
			break;
		}

		SWIM_REQUIRE(layout.IsOpen("Scene"));
		SWIM_REQUIRE(IsSound(layout));
		DockLayout copy;

		SWIM_REQUIRE(DockLayout::FromJson(Swim::Tooling::Json::Parse(layout.ToJson().Dump()), Panels, copy));
		SWIM_REQUIRE(copy.ToJson() == layout.ToJson());
	}
}

SWIM_TEST("DockLayout", "BadFilesAreRefusedOrMended")
{
	using Swim::Tooling::Json;
	DockLayout layout = DockLayout::MakeDefault();
	SWIM_CHECK(!DockLayout::FromJson(Json(), Panels, layout));
	SWIM_CHECK(!DockLayout::FromJson(Json::Parse(R"({"Root":{"Tabs":["Console"]}})"), Panels, layout));
	SWIM_CHECK(layout.IsOpen("Inspector")); // Untouched.
	SWIM_CHECK(DockLayout::FromJson(
		Json::Parse(R"({"Root":{"Split":"Rows","Share":7,"First":{"Tabs":["Scene","Scene","Gone"]},"Second":{"Tabs":["Gone"]}}})"), Panels, layout));
	SWIM_CHECK(!layout.GetRoot().IsSplit());
	SWIM_CHECK(layout.GetRoot().Tabs.size() == 1);
}
