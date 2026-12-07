#include "Game/DemoMenu.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Scene/Scene.h"

#include <utility>

namespace Game
{

	namespace
	{

		// Null without commands.
		Swim::Commands::ConsoleVariable* FindVolume(Engine::Scene& scene)
		{
			auto* commands = scene.GetServices().Commands;

			if (!commands)
			{
				return nullptr;
			}

			constexpr const char* Name = "demo_volume";
			auto* found = commands->FindVariable(Name);
			return found ? found
						 : &commands->AddFloat(Name, 0.5, 0.0, 1.0, "Volume of the demos", "Audio", Swim::Commands::VariableFlags::Saved);
		}

	} // namespace

	void ApplyVolume(Engine::Scene& scene)
	{
		const auto* volume = FindVolume(scene);

		if (auto* audio = scene.GetAudio())
		{
			audio->SetBusVolume(Engine::AudioBus::Master, volume ? volume->GetFloat() : 0.5f);
		}
	}

	void SetDemoVolume(Engine::Scene& scene, float volume)
	{
		if (auto* variable = FindVolume(scene))
		{
			variable->SetFloat(volume);
		}

		if (auto* audio = scene.GetAudio())
		{
			audio->SetBusVolume(Engine::AudioBus::Master, volume);
		}
	}

	void BuildPauseMenu(Engine::PauseMenu& menu, Engine::Scene& scene, std::string title, std::vector<std::string> controls, std::string menuScene,
		std::string menuTitle)
	{
		ApplyVolume(scene);
		Engine::PauseMenu::Desc desc;
		desc.Title = std::move(title);
		desc.Lines = std::move(controls);
		desc.MenuScene = std::move(menuScene);
		desc.MenuTitle = std::move(menuTitle);
		desc.Volume = FindVolume(scene);
		menu.Build(scene, std::move(desc));
	}

} // namespace Game
