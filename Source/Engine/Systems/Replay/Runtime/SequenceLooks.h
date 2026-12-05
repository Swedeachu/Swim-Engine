#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Replay/ReplayLooks.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <cstdint>
#include <map>
#include <vector>

namespace Engine
{

	// Puts a sequence's editing looks (EffectState::Look) into the frame's render settings:
	// RenderSettings::Looks (glow, halation, film bloom, god rays, pixel sort, datamosh, lens,
	// curves) and, while the look's Fog is on, the screen-space fog (RenderSettings::ScreenSpace.Fog)
	// as a smooth depth fog. ApplySequenceEffects calls it; the trails are SequenceTrails' job.
	void ApplySequenceLooks(const Swim::Replay::LookState& look, RenderSettings& settings);

	// Glowing trails along recorded nodes (EffectState::Look.Trails): the world positions of
	// every node whose recorded render mask layer ("mask" property, from RenderMaskLayer tags)
	// is in Look.TrailMask, sampled back over TrailSeconds. Samples sit on a fixed grid of the
	// player's timeline time (60 per second) and are cached, so playing forward peeks about one
	// new scene state per frame. Call each frame after ApplySequenceEffects, with the player that
	// shows the clip and its timeline time.
	class SequenceTrails
	{

	  public:

		void Apply(const Swim::Replay::LookState& look, Swim::Replay::ReplayPlayer& player, double timelineTime, RenderSettings& settings);

		void Clear() { cache.clear(); }

	  private:

		struct Sample
		{
			std::vector<std::pair<Swim::Replay::NodeId, std::array<float, 3>>> Nodes; // Sorted by id.
		};

		const Sample& At(Swim::Replay::ReplayPlayer& player, std::int64_t step, std::uint32_t mask);

		std::map<std::int64_t, Sample> cache; // By timeline step.
		std::uint32_t cachedMask = 0;
		const Swim::Replay::ReplayPlayer* cachedPlayer = nullptr;

	};

} // namespace Engine
