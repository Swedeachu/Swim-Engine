#include "Engine/Systems/Audio/SceneAudio.h"

#include <cmath>
#include <utility>

namespace Engine
{

	void SceneAudio::Start(AudioSystem* system, std::string name, std::span<const Group> groups)
	{
		audio = system;
		folder = std::move(name);
		loops.clear();
		paused = false;

		if (!audio)
		{
			return;
		}

		for (const Group& group : groups)
		{
			const std::string full = folder + "." + group.Name;

			if (!audio->HasGroup(full))
			{
				SoundGroupDesc desc;
				desc.Sounds = { "Audio/" + folder + "/" + group.Files };
				desc.VolumeMin = group.Volume * 0.88f;
				desc.VolumeMax = group.Volume;
				desc.PitchMin = 1.0f - group.PitchSpread;
				desc.PitchMax = 1.0f + group.PitchSpread;
				desc.MaxInstances = group.MaxInstances;
				desc.CooldownSeconds = group.Cooldown;
				desc.Priority = 5;
				desc.Load = SoundLoad::Decoded;
				desc.Attenuation.MinDistance = group.Near;
				desc.Attenuation.MaxDistance = group.Far;
				audio->RegisterGroup(full, desc);
			}
		}
	}

	void SceneAudio::Stop()
	{
		if (audio)
		{
			for (const Loop& loop : loops)
			{
				audio->SetPaused(loop.Voice, false); // A held voice would never finish its fade.
				audio->Stop(loop.Voice, 0.35f);
			}
		}

		loops.clear();
		audio = nullptr;
	}

	void SceneAudio::SetPaused(bool value)
	{
		if (audio && paused != value)
		{
			paused = value;

			for (const Loop& loop : loops)
			{
				audio->SetPaused(loop.Voice, value);
			}
		}
	}

	void SceneAudio::Play(std::string_view name, float volume, float pitch) const
	{
		if (audio)
		{
			SoundEventParams params;
			params.Volume = volume;
			params.Pitch = pitch;
			audio->PlayGroup(folder + "." + std::string(name), params);
		}
	}

	void SceneAudio::PlayAt(std::string_view name, const glm::vec3& position, float volume, float pitch) const
	{
		if (audio)
		{
			SoundEventParams params;
			params.Position = position;
			params.Volume = volume;
			params.Pitch = pitch;
			audio->PlayGroup(folder + "." + std::string(name), params);
		}
	}

	SceneAudio::LoopId SceneAudio::AddLoop(
		std::string_view name, BusHandle bus, float volume, std::optional<glm::vec3> position, float range)
	{
		Loop loop;
		loop.Volume = volume;

		if (audio)
		{
			PlayParams params;
			params.Bus = bus;
			params.Volume = volume;
			params.Loop = true;
			params.FadeInSeconds = 1.0f;
			params.Position = position;
			params.Attenuation.MinDistance = 1.5f;
			params.Attenuation.MaxDistance = range;
			params.Priority = 20;
			loop.Voice = audio->Play("Audio/" + folder + "/" + std::string(name) + ".wav", params);
		}

		loops.push_back(loop);
		return loops.size() - 1;
	}

	void SceneAudio::SetLoop(LoopId id, float volume, float pitch)
	{
		if (!audio || id >= loops.size())
		{
			return;
		}

		Loop& loop = loops[id];

		// All the way down to silence, but no request for changes nobody hears.
		if (std::abs(loop.Volume - volume) > 0.01f || (volume <= 0.0f && loop.Volume > 0.0f))
		{
			loop.Volume = volume;
			audio->SetVolume(loop.Voice, volume, 0.06f);
		}

		if (std::abs(loop.Pitch - pitch) > 0.005f)
		{
			loop.Pitch = pitch;
			audio->SetPitch(loop.Voice, pitch);
		}
	}

	void SceneAudio::MoveLoop(LoopId id, const glm::vec3& position)
	{
		if (audio && id < loops.size())
		{
			audio->SetPosition(loops[id].Voice, position);
		}
	}

} // namespace Engine
