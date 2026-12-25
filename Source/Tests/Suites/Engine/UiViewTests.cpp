#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <array>
#include <filesystem>
#include <stdexcept>

using namespace Engine;
using namespace SwimEditor;

namespace
{

	// A project with one prefab: a screen with a panel (100, 50, 400 by 200) that has a bar, a button
	// with a mark and a row in it.
	struct Fixture
	{
		Swim::Tests::TemporaryFolder Folder;
		TypeRegistry Types;
		EditSession Session;
		UiLibrary Library;
		std::shared_ptr<Swim::UI::UiDocument> Document = std::make_shared<Swim::UI::UiDocument>();
		std::uint64_t Panel = 0;

		Fixture()
		{
			RegisterEngineTypes(Types);
			Session.Open({});
			const std::uint64_t screen = Add("Page", 0, { { "AnchorMax", Value::MakeVec2(1, 1) } }, "UI Screen");
			Panel = Add("Panel", screen, Box(100, 50, 400, 200));
			const std::uint64_t bar = Add("Bar", Panel, Box(0, 0, 200, 10), "UI Button");
			Set(bar, "UI Button", "Kind", Value::MakeEnum("Bar"));
			Add("Fill", bar, Box(0, 0, 200, 10));
			Add("Go", Panel, Box(0, 20, 100, 30), "UI Button");
			const std::uint64_t list = Add("List", Panel, Box(0, 60, 400, 100));
			Set(list, "UI Element", "Flow", Value::MakeEnum("Column"));
			const std::uint64_t row = Add("Row", list, Box(0, 0, 300, 20));
			Set(row, "UI Element", "Placement", Value::MakeEnum("InLine"));
			Add("Dot", row, Box(5, 5, 10, 10));
			Save();
			Library.SetProject(ProjectFiles::FromFolder(Folder.Get()), &Types, nullptr);
			Swim::UI::UiStyle all;
			all.Width = Swim::UI::UiLength::Percent(1.0f);
			all.Height = Swim::UI::UiLength::Percent(1.0f);
			Document->SetStyle(Document->GetRoot(), all);
		}

		static ValueObject Box(float x, float y, float width, float height)
		{
			return { { "Offset", Value::MakeVec2(x, y) }, { "WidthFit", Value::MakeEnum("Pixels") }, { "HeightFit", Value::MakeEnum("Pixels") },
				{ "Width", Value::MakeFloat(width) }, { "Height", Value::MakeFloat(height) } };
		}

		std::uint64_t Add(const char* name, std::uint64_t parent, ValueObject fields, const char* also = nullptr)
		{
			EntityRecord record = MakeEntity(name, {});
			record.Components.push_back(MakeComponent(*Types.Find("UI Element")));
			record.Components.back().Fields = std::move(fields);

			if (also)
			{
				record.Components.push_back(MakeComponent(*Types.Find(also)));
			}

			return AddEntity(Session, std::move(record), parent);
		}

		void Set(std::uint64_t id, const char* type, const char* field, Value value)
		{
			SetComponentField(Session, Types, std::array{ id }, type, field, std::move(value), false);
		}

		void Save()
		{
			std::filesystem::create_directories(Folder.Get() / "Assets");
			SaveSceneFile(Folder.Get() / "Assets" / "Page.swimprefab", Session.GetDocument());
		}

		Swim::UI::UiRect Bounds(const UiView& view, const char* name)
		{
			Document->Layout({ 1000, 600 });
			const auto node = view.Find(name);
			return node ? Document->GetBounds(node) : Swim::UI::UiRect{ -1, -1, -1, -1 };
		}
	};

} // namespace

SWIM_TEST("UiView", "ElementsLieWhereThePrefabHasThemAndFollowIt")
{
	Fixture test;
	UiView view(test.Document, test.Document->GetRoot(), test.Library);
	SWIM_REQUIRE(view.Load("Assets/Page.swimprefab"));
	SWIM_CHECK(view.Has("Panel") && view.Has("Panel/Go") && view.Has("List/Dot") && !view.Has("Go/Dot"));
	SWIM_CHECK(!view.Has("Nothing"));
	auto panel = test.Bounds(view, "Panel");
	SWIM_CHECK_NEAR(panel.X, 100.0f, 0.01f);
	SWIM_CHECK_NEAR(panel.Width, 400.0f, 0.01f);
	SWIM_CHECK_NEAR(test.Bounds(view, "Go").Y, 70.0f, 0.01f);

	// What the game said stays when the file is another one; the node does too.
	view.SetOffset("Panel", { 10, 0 });
	view.SetVisible("Go", false);
	view.SetText("Nothing", "nobody hears this");
	const auto node = view.Find("Panel");
	test.Set(test.Panel, "UI Element", "Offset", Value::MakeVec2(200, 50));
	test.Save();
	test.Library.Reload("Assets/Page.swimprefab");
	view.Update(0.016f);
	SWIM_CHECK(view.Find("Panel") == node);
	SWIM_CHECK_NEAR(test.Bounds(view, "Panel").X, 210.0f, 0.01f);
	SWIM_CHECK(!test.Document->GetStyle(view.Find("Go")).Visible);
	SWIM_CHECK(!view.Load("Assets/Missing.swimprefab"));
	SWIM_CHECK(!view.Has("Panel"));
}

SWIM_TEST("UiView", "BarsShowTheirValueAndRowsRepeat")
{
	Fixture test;
	UiView view(test.Document, test.Document->GetRoot(), test.Library);
	SWIM_REQUIRE(view.Load("Assets/Page.swimprefab"));
	view.SetValue("Bar", 0.25f);
	view.Update(0.016f);
	SWIM_CHECK_NEAR(test.Bounds(view, "Fill").Width, 50.0f, 0.5f);

	view.Repeat("Row", 3);
	view.GetRow("Row", 2).SetVisible("Dot", false);
	test.Document->Layout({ 1000, 600 });
	const auto first = test.Document->GetBounds(view.GetRow("Row", 0).Find(""));
	const auto third = test.Document->GetBounds(view.GetRow("Row", 2).Find(""));
	SWIM_CHECK_NEAR(first.Width, 300.0f, 0.01f);
	SWIM_CHECK_NEAR(third.Y - first.Y, 40.0f, 0.01f);
	SWIM_CHECK(!test.Document->GetStyle(view.GetRow("Row", 2).Find("Dot")).Visible);
	SWIM_CHECK(test.Document->GetStyle(view.GetRow("Row", 1).Find("Dot")).Visible);
	view.Repeat("Row", 1);
	SWIM_CHECK_THROWS(view.GetRow("Row", 1), std::out_of_range);
	view.Repeat("Gone", 2); // Not in the prefab: the game goes on without it.
	view.GetRow("Gone", 1).SetVisible("Dot", false);
	view.GetRow("Gone", 1).SetText("", "Nothing");
	view.Play("Hit");
	view.Update(0.1f);
}

SWIM_TEST("UiView", "MovementsStartAwayEndAtHomeAndTellWhenTheyAreOver")
{
	Fixture test;
	auto record = *test.Session.GetDocument().Find(test.Panel);

	for (const char* type : { "UI Enter", "UI Exit" })
	{
		record.Components.push_back(MakeComponent(*test.Types.Find(type)));
		record.Components.back().Fields = { { "Opacity", Value::MakeFloat(0.0) }, { "Seconds", Value::MakeFloat(0.5) } };
	}

	{
		const EditScope scope(test.Session, "Movements");
		test.Session.Put(std::move(record));
	}
	test.Save();
	test.Library.Reload("");
	UiView view(test.Document, test.Document->GetRoot(), test.Library);
	SWIM_REQUIRE(view.Load("Assets/Page.swimprefab"));
	view.Show();
	bool gone = false;
	const auto run = [&](float seconds)
	{
		for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f)
		{
			test.Document->Update(1.0f / 60.0f);
			view.Update(1.0f / 60.0f);
		}
	};
	run(1.0f);
	view.Hide([&] { gone = true; });
	SWIM_CHECK(!gone);
	run(0.25f);
	SWIM_CHECK(!gone && view.IsMoving());
	run(0.5f);
	SWIM_CHECK(gone);
}
