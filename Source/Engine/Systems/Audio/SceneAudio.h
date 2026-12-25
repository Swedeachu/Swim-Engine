#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	// One scene's sounds, from one folder of Assets/Audio: one-shots by name with their variations, and loops
	// whose volume follows the scene. Without audio every call does nothing.
	class SceneAudio
	{

	  public:

		using LoopId = std::size_t;

		struct Group
		{
			const char* Name;
			const char* Files; // May use ? and *.
			float Volume = 1.0f;
			float PitchSpread = 0.0f;
			std::uint32_t MaxInstances = 4;
			float Cooldown = 0.0f;
			float Near = 2.5f; // Full volume inside, no quieter past Far.
			float Far = 50.0f;
		};

		void Start(AudioSystem* system, std::string folder, std::span<const Group> groups);

		// Fades everything out.
		void Stop();

		// Holds the loops (the pause screen).
		void SetPaused(bool value);

		// At the listener.
		void Play(std::string_view name, float volume = 1.0f, float pitch = 1.0f) const;

		void PlayAt(std::string_view name, const glm::vec3& position, float volume = 1.0f, float pitch = 1.0f) const;

		// `range`: how far it carries. Starts silent when `volume` is 0.
		LoopId AddLoop(std::string_view name, BusHandle bus, float volume, std::optional<glm::vec3> position = std::nullopt,
			float range = 20.0f);

		void SetLoop(LoopId loop, float volume, float pitch = 1.0f);

		void MoveLoop(LoopId loop, const glm::vec3& position);

	  private:

		struct Loop
		{
			VoiceHandle Voice;
			float Volume = 0.0f;
			float Pitch = 1.0f;
		};

		AudioSystem* audio = nullptr;
		std::string folder; // Under Audio, such as "Menu".
		std::vector<Loop> loops;
		bool paused = false;

	};

} // namespace Engine
