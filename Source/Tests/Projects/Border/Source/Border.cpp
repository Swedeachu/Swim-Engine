// A game that does nothing but look at the border between a program and a module: whether types,
// casts, exceptions, memory and streams mean the same on both sides (docs/Editor.md, "Game
// code"). Open the project in the editor and build it; the console says what was found.
#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Logging/Log.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{

	struct Marker
	{
		std::vector<std::string> Words{ "a", "a text that is too long to lie inside of the string itself" };
	};

	struct Thrower
	{
		int Field = 0;

		Thrower() { throw std::runtime_error("from the module"); }
	};

	class Walker : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		float Speed = 2.0f;

		void Update(double dt) override
		{
			if (auto* transform = GetScene().GetRegistry().try_get<Engine::Transform>(GetEntity()))
			{
				transform->SetPosition(transform->GetPosition() + glm::vec3(Speed * static_cast<float>(dt), 0, 0));
			}
		}

	};

	int wrong = 0;

	void Check(bool right, const char* what)
	{
		wrong += right ? 0 : 1;
		(right ? std::cout : std::cerr) << "[Border] " << (right ? "ok     " : "WRONG  ") << what << '\n';
	}

	template <typename Error, typename Action> bool Throws(Action action)
	{
		try
		{
			action();
		}
		catch (const Error&)
		{
			return true;
		}

		return false;
	}

} // namespace

SWIM_GAME(Border)
{
	using namespace Engine;
	types.Component<Marker>("Marker").Field("Words", &Marker::Words);
	types.Behavior<Walker>("Walker").Field("Speed", &Walker::Speed);

	{
		Scene scene("Border");
		const auto entity = scene.CreateEntity("Named by the module");
		const TypeDesc* light = types.Find("Light");
		light->Add(scene, entity); // The program's code fills the pool,
		auto* mine = scene.GetRegistry().try_get<Light>(entity); // the module's finds it there.
		Check(mine != nullptr, "a component the program added is found by the module");
		scene.GetRegistry().remove<Light>(entity);
		scene.GetRegistry().emplace<Light>(entity).Intensity = 77.0f;
		auto* theirs = static_cast<Light*>(light->Find(scene, entity));
		Check(theirs && theirs->Intensity == 77.0f, "a component the module added is found by the program");
		Check(scene.GetEntityName(entity) == "Named by the module", "the scene's own components are the same type on both sides");
		scene.EmplaceBehavior<Walker>(entity);
		Check(types.Find("Walker")->Find(scene, entity) != nullptr, "a behaviour of the module in a scene");
	}

	const auto made = types.Find("Rotator")->Make();
	Behavior* base = static_cast<Rotator*>(made.get());
	Check(dynamic_cast<Rotator*>(base) != nullptr, "dynamic_cast to the type the program made");
	Check(dynamic_cast<Oscillator*>(base) == nullptr, "dynamic_cast to another type is refused");
	Check(typeid(*base) == typeid(Rotator), "typeid");

	Check(Throws<std::invalid_argument>([&] { types.Component<Marker>("Transform"); }), "an exception of the program caught by the module");
	types.Component<Thrower>("Thrower", { .Hidden = true });
	Check(Throws<std::runtime_error>([&] { types.Find("Thrower")->GetDefaults(); }), "an exception of the module through the program");

	std::string label = MakeLabel("ALabelThatIsLongEnoughToBeAllocatedByTheProgram");
	label += " and grown by the module";
	std::vector<std::string> many;

	for (int i = 0; i < 2000; ++i)
	{
		many.push_back(MakeLabel("AnotherRatherLongName" + std::to_string(i)) + "!");
	}

	Check(types.Find("Marker")->GetDefaults().size() == 1 && many.back().ends_with("!"), "memory changes hands");
	std::cout << "[Border] " << (wrong == 0 ? "all of the border holds" : std::to_string(wrong) + " things are wrong") << '\n';
}
