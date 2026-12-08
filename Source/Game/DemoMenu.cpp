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

		Swim::Commands::ConsoleVariable* FindGroup(Engine::Scene& scene, VolumeGroup group)
		{
			auto* commands = scene.GetServices().Commands;

			if (!commands)
			{
				return nullptr;
			}

			constexpr const char* Names[] = { "demo_volume_music", "demo_volume_effects", "demo_volume_ambience", "demo_volume_ui" };
			const char* name = Names[static_cast<int>(group)];
			auto* found = commands->FindVariable(name);
			return found ? found : &commands->AddFloat(name, 1.0, 0.0, 1.0, "Volume of a group of sounds in the demos", "Audio", Swim::Commands::VariableFlags::Saved);
		}

		void ApplyGroup(Engine::Scene& scene, VolumeGroup group, float volume)
		{
			auto* audio = scene.GetAudio();

			if (!audio)
			{
				return;
			}

			switch (group)
			{
			case VolumeGroup::Music:
				audio->SetBusVolume(Engine::AudioBus::Music, volume);
				break;
			case VolumeGroup::Effects:
				audio->SetBusVolume(Engine::AudioBus::World, volume);
				audio->SetBusVolume(Engine::AudioBus::Players, volume);
				break;
			case VolumeGroup::Ambience:
				audio->SetBusVolume(Engine::AudioBus::Ambient, volume);
				break;
			case VolumeGroup::Interface:
				audio->SetBusVolume(Engine::AudioBus::Ui, volume);
				break;
			}
		}

	} // namespace

	void ApplyVolume(Engine::Scene& scene)
	{
		const auto* volume = FindVolume(scene);

		if (auto* audio = scene.GetAudio())
		{
			audio->SetBusVolume(Engine::AudioBus::Master, volume ? volume->GetFloat() : 0.5f);
		}

		for (const VolumeGroup group : { VolumeGroup::Music, VolumeGroup::Effects, VolumeGroup::Ambience, VolumeGroup::Interface })
		{
			ApplyGroup(scene, group, GetGroupVolume(scene, group));
		}
	}

	float GetGroupVolume(Engine::Scene& scene, VolumeGroup group)
	{
		const auto* variable = FindGroup(scene, group);
		return variable ? variable->GetFloat() : 1.0f;
	}

	void SetGroupVolume(Engine::Scene& scene, VolumeGroup group, float volume)
	{
		if (auto* variable = FindGroup(scene, group))
		{
			variable->SetFloat(volume);
		}

		ApplyGroup(scene, group, volume);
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
