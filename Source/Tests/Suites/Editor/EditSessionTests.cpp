#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Editor/Core/Recovery.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <filesystem>
#include <random>

using namespace Engine;
using namespace SwimEditor;

namespace
{

	std::uint64_t Add(EditSession& session, const char* name, std::uint64_t parent = 0, glm::vec3 position = {})
	{
		Placement placement;
		placement.Position = position;
		return AddEntity(session, MakeEntity(name, placement), parent);
	}

	// Ids that were handed out stay used up, whatever is undone.
	bool SameContent(SceneDocument a, SceneDocument b)
	{
		const auto next = std::max(a.GetNextId(), b.GetNextId());
		a.SetNextId(next);
		b.SetNextId(next);
		return a == b;
	}

} // namespace

SWIM_TEST("EditSession", "UndoAndRedoGiveBackEveryState")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	EditSession session;
	session.Open({});
	std::mt19937 random(7);
	std::vector<SceneDocument> states{ session.GetDocument() };

	for (int step = 0; step < 400; ++step)
	{
		EntityIds all;

		for (const EntityRecord& entity : session.GetDocument().GetEntities())
		{
			all.push_back(entity.Id);
		}

		const auto pick = [&]() -> std::uint64_t
		{
			return all.empty() ? 0 : all[random() % all.size()];
		};
		const std::size_t before = session.GetPosition();

		switch (random() % 9)
		{
		case 0:
		case 1:
			Add(session, "New", pick(), { static_cast<float>(random() % 10), 0, 0 });
			break;
		case 2:
			if (all.size() > 4)
			{
				DeleteEntities(session, std::array{ pick(), pick() });
			}

			break;
		case 3:
			if (all.size() < 60)
			{
				DuplicateEntities(session, std::array{ pick(), pick() });
			}

			break;
		case 4:
			ReparentEntities(session, std::array{ pick() }, pick(), 0);
			break;
		case 5:
			if (!all.empty())
			{
				ReparentEntities(session, std::array{ pick(), pick() }, 0, pick());
			}

			break;
		case 6:
			AddComponent(session, types, std::array{ pick() }, random() % 2 ? "Light" : "Rotator");
			break;
		case 7:
			SetComponentField(session, types, std::array{ pick(), std::uint64_t{ 0 } }, "Light", "Intensity", Value::MakeFloat(random() % 100), false);
			break;
		default:
			RemoveComponent(session, std::array{ pick() }, "Light");
			break;
		}

		SWIM_REQUIRE(session.GetPosition() <= before + 1);

		if (session.GetPosition() == before + 1)
		{
			states.push_back(session.GetDocument());
		}
	}

	SWIM_CHECK(states.size() > 200);

	for (std::size_t i = states.size(); i-- > 0;)
	{
		SWIM_REQUIRE(SameContent(session.GetDocument(), states[i]));
		SWIM_REQUIRE((session.Undo() != nullptr) == (i > 0));
	}

	SWIM_CHECK(!session.IsDirty());

	for (std::size_t i = 1; i < states.size(); ++i)
	{
		SWIM_REQUIRE(session.Redo() != nullptr);
		SWIM_REQUIRE(SameContent(session.GetDocument(), states[i]));
	}

	session.GoTo(states.size() / 2);
	SWIM_CHECK(SameContent(session.GetDocument(), states[states.size() / 2]));
}

SWIM_TEST("EditSession", "DragsAreOneStepAndSavedStatesStay")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	EditSession session;
	session.Open({});
	const std::uint64_t id = Add(session, "Lamp");
	AddComponent(session, types, std::array{ id }, "Light");
	session.MarkSaved();
	SWIM_CHECK(!session.IsDirty());
	const auto drag = [&](double value)
	{
		SetComponentField(session, types, std::array{ id }, "Light", "Intensity", Value::MakeFloat(value), true);
	};
	drag(1.5);
	drag(2.5);
	drag(3.5);
	SWIM_CHECK(session.GetHistory().size() == 3);
	session.Seal();
	drag(4.5);
	SWIM_CHECK(session.GetHistory().size() == 4);
	session.Undo();
	SWIM_CHECK(FindField(session.GetDocument().Find(id)->Find("Light")->Fields, "Intensity")->AsNumber() == 3.5);
	session.Undo();
	SWIM_CHECK(!session.IsDirty());

	// Escape during a drag: as before it, and nothing to redo.
	drag(9.0);
	drag(9.5);
	const std::string key = session.GetHistory().back().MergeKey;
	session.Abandon(key);
	SWIM_CHECK(!session.CanRedo());
	SWIM_CHECK(!session.IsDirty());

	// No change, no step.
	const double same = FindField(session.GetDocument().Find(id)->Find("Light")->Fields, "Intensity")->AsNumber();
	const std::size_t steps = session.GetHistory().size();
	SetComponentField(session, types, std::array{ id }, "Light", "Intensity", Value::MakeFloat(same), false);
	SWIM_CHECK(session.GetHistory().size() == steps);

	// A saved state that is undone and then left behind can never be reached again.
	drag(5.0);
	session.MarkSaved();
	session.Undo();
	SWIM_CHECK(session.IsDirty());
	drag(6.0);
	session.Undo();
	SWIM_CHECK(session.IsDirty());

	// Cancel puts back what an open transaction did.
	const SceneDocument before = session.GetDocument();
	session.Begin("Half");
	session.Remove(id);
	session.Cancel();
	SWIM_CHECK(SameContent(session.GetDocument(), before));
}

SWIM_TEST("EditSession", "ReparentingAndPastingKeepPlaces")
{
	EditSession session;
	session.Open({});
	const std::uint64_t parent = Add(session, "Parent", 0, { 5, 0, 0 });
	EntityRecord turned = *session.GetDocument().Find(parent);
	SetPlacement(turned, { { 5, 1, 0 }, { 0, 90, 0 }, { 2, 2, 2 } });
	session.Begin("Turn");
	session.Put(turned);
	session.Commit();
	const std::uint64_t child = Add(session, "Child", 0, { 1, 2, 3 });
	SWIM_CHECK(ReparentEntities(session, std::array{ child }, parent));
	SWIM_CHECK(!ReparentEntities(session, std::array{ parent }, child));
	const glm::vec3 place = GetWorldMatrix(session.GetDocument(), child)[3];
	SWIM_CHECK(glm::length(place - glm::vec3(1, 2, 3)) < 1.0e-4f);

	const std::string text = CopyEntities(session.GetDocument(), std::array{ child });
	const auto pasted = PasteEntities(session, text, 0);
	SWIM_REQUIRE(pasted.size() == 1);
	SWIM_CHECK(glm::length(glm::vec3(GetWorldMatrix(session.GetDocument(), pasted.front())[3]) - glm::vec3(1, 2, 3)) < 1.0e-4f);
	SWIM_CHECK(session.GetDocument().Find(pasted.front())->Name == "Child 2");
	SWIM_CHECK(PasteEntities(session, "just text", 0).empty());

	// Links inside a copy lead to the copy.
	EntityRecord linked = *session.GetDocument().Find(parent);
	linked.Components.push_back({ "Follow", 1, { { "Inside", Value::MakeEntity(child) }, { "Outside", Value::MakeEntity(pasted.front()) } } });
	session.Begin("Link");
	session.Put(linked);
	session.Commit();
	const auto copy = DuplicateEntities(session, std::array{ parent });
	const auto& fields = session.GetDocument().Find(copy.front())->Find("Follow")->Fields;
	SWIM_CHECK(FindField(fields, "Inside")->AsEntity() == session.GetDocument().GetChildren(copy.front()).front());
	SWIM_CHECK(FindField(fields, "Outside")->AsEntity() == pasted.front());
}

SWIM_TEST("Project", "CreateSaveRecoverAndLoad")
{
	const Swim::Tests::TemporaryFolder temporary;
	const auto folder = temporary.Get() / "My Game";
	std::string error;
	auto project = Project::Create(folder, "My Game", &error);
	SWIM_REQUIRE(project.has_value());
	SWIM_CHECK(!Project::Create(folder, "My Game", &error).has_value()); // Never over another one.
	SWIM_CHECK(!Project::Create(folder / "x", "a/b", &error).has_value());
	SWIM_CHECK(project->Resolve("../outside").empty());
	SWIM_CHECK(project->Resolve("C:/x").empty());
	SWIM_CHECK(project->MakeRelative(folder / "Scenes" / "A.swimscene") == "Scenes/A.swimscene");
	project->StartupScene = "Scenes/Main.swimscene";
	SWIM_REQUIRE(project->Save(&error));

	// Entries of a later build survive.
	auto text = *Swim::Platform::ReadWholeTextFile(project->GetFile());
	text.insert(text.find('{') + 1, "\"Later\": [1, 2],");
	SWIM_REQUIRE(Swim::Platform::WriteFileAtomic(project->GetFile(), text));
	auto loaded = Project::Load(folder, &error);
	SWIM_REQUIRE(loaded.has_value());
	SWIM_CHECK(loaded->Name == "My Game");
	SWIM_CHECK(loaded->StartupScene == "Scenes/Main.swimscene");
	SWIM_REQUIRE(loaded->Save());
	SWIM_CHECK(Swim::Platform::ReadWholeTextFile(project->GetFile())->find("Later") != std::string::npos);
	SWIM_CHECK(!Project::Load(folder / "Assets", &error).has_value());

	EditSession session;
	session.Open({});
	Add(session, "One");
	session.Begin("Material");
	session.PutAsset("Red.swimmat", {}, { { "Metallic", Value::MakeFloat(1.0) } });
	session.Commit();
	const auto recovery = GetRecoveryFolder(*loaded);
	SWIM_CHECK(!ReadRecovery(recovery).has_value());
	SWIM_REQUIRE(WriteRecovery(recovery, { "Scenes/Main.swimscene", session.GetDocument(), session.GetAssets() }, &error));
	const auto recovered = ReadRecovery(recovery);
	SWIM_REQUIRE(recovered.has_value());
	SWIM_CHECK(recovered->Document == session.GetDocument());
	SWIM_CHECK(recovered->Assets == session.GetAssets());
	SWIM_CHECK(recovered->Scene == "Scenes/Main.swimscene");
	ClearRecovery(recovery);
	SWIM_CHECK(!ReadRecovery(recovery).has_value());

	SWIM_REQUIRE(SaveAll(*loaded, "Scenes/Main.swimscene", session, &error));
	SWIM_CHECK(!session.IsDirty());
	SWIM_CHECK(*LoadSceneFile(folder / "Scenes" / "Main.swimscene") == session.GetDocument());
	SWIM_CHECK(Swim::Platform::ReadWholeTextFile(folder / "Assets" / "Red.swimmat")->find("Metallic") != std::string::npos);
	SWIM_CHECK(!SaveAll(*loaded, "../x.swimscene", session, &error));
}
