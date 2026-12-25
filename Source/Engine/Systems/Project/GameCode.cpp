#include "Engine/Systems/Project/GameCode.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Scene/SceneSystem.h"

#include <algorithm>
#include <iterator>

namespace Engine
{

	void GameCode::Publish(const TypeRegistry& typesValue, SceneSystem& scenesValue, Swim::Commands::CommandRegistry& commandsValue, LoadingScreen* loadingValue)
	{
		Withdraw();
		types = &typesValue;
		scenes = &scenesValue;
		commands = &commandsValue;
		loading = loadingValue;
		const std::vector<std::string> before = commands->GetNames();

		// What is new since, also when one of them threw half way.
		const auto collect = [&]
		{
			const std::vector<std::string> after = commands->GetNames(); // Both are sorted.
			std::set_difference(after.begin(), after.end(), before.begin(), before.end(), std::back_inserter(entries));
		};

		try
		{
			for (const TypeRegistry::GameScene& scene : types->GetGameScenes())
			{
				scenes->RegisterSceneType(scene.Name, scene.Make);
				names.push_back(scene.Name);

				if (scene.Cover)
				{
					LoadingScreen::AddCoveredScene(scene.Name, scene.Cover);
				}
			}

			for (const TypeRegistry::GameHook& hook : types->GetHooks())
			{
				if (hook.Register)
				{
					hook.Register(*commands);
				}
			}
		}
		catch (...)
		{
			collect();
			Withdraw();
			throw;
		}

		collect();
	}

	void GameCode::End(bool forGood)
	{
		if (!types)
		{
			return;
		}

		for (const TypeRegistry::GameHook& hook : types->GetHooks())
		{
			if (hook.End)
			{
				hook.End(forGood);
			}
		}
	}

	void GameCode::Withdraw()
	{
		if (!types)
		{
			return;
		}

		End(true);

		if (loading && !names.empty())
		{
			loading->Cancel(); // Its cover may be the game's.
		}

		for (const std::string& name : names)
		{
			LoadingScreen::RemoveCoveredScene(name);
			scenes->RemoveSceneType(name);
		}

		for (const std::string& name : entries)
		{
			std::string line;

			if (const auto* variable = commands->FindVariable(name);
				variable && !variable->IsDefault() && Swim::Commands::HasFlag(variable->GetDesc().Flags, Swim::Commands::VariableFlags::Saved))
			{
				line = name + " \"" + variable->ToString() + "\"";
			}

			commands->Unregister(name);

			if (!line.empty())
			{
				commands->ExecuteConfigLine(line); // Of a name nobody has: it waits for the next one who does.
			}
		}

		names.clear();
		entries.clear();
		types = nullptr;
	}

} // namespace Engine
