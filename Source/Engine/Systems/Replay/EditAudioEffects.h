#pragma once

#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Replay/EditEffects.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Tooling/Json.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Audio effects in edit projects ("Audio Effects" in the browser, Engine::AudioEffectLibrary).
	// An audio clip's chain is its Stack, keyed in file (source) seconds; an audio track's
	// chain is EditTrack::Effects, keyed in sequence seconds, over the mix of its clips (the
	// mixer's track effects). Both use ClipEffect with number parameters only.

	Tooling::Json ToJson(const Engine::AudioEffectSpec& spec);

	ClipEffect& AddAudioEffect(std::vector<ClipEffect>& stack, std::string_view effect, std::optional<std::size_t> index = std::nullopt);

	ClipEffect& FindAudioEffectInstance(std::vector<ClipEffect>& stack, std::string_view instance);

	void RemoveAudioEffect(std::vector<ClipEffect>& stack, std::string_view instance);

	// Keys a parameter at a time (clip: source seconds, track: sequence seconds), or sets one
	// value for the whole chain (constant clears its keys).
	void KeyAudioEffect(std::vector<ClipEffect>& stack, std::string_view instance, std::string_view param, double time, float value,
		EaseSpec ease = {}, bool constant = false);

	// The chain as TimelineAudio and MixTimelineAudio take it (unknown effects are dropped).
	std::vector<AudioEffectKeys> AudioEffectKeysOf(const std::vector<ClipEffect>& stack);

	// The audio tracks with effects, by track id (TimelineAudio::SetBusEffects).
	std::map<std::string, std::vector<AudioEffectKeys>> SequenceAudioBuses(const EditSequence& sequence);

} // namespace Swim::Replay
