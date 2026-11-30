#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Replay/ReplaySequence.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace Engine
{

	// Puts a sequence's evaluated screen effects (SequenceView::Effects: effect tracks plus
	// transitions) into the frame's render settings. Call each frame on the settings the
	// frame is rendered with, starting from the host's own: the effects and the grade replace
	// RenderSettings::Effects and Grade, and the blur strength is the larger of the two. lut
	// is the sequence's LUT (SequenceLut), mixed in by the grade's LutBlend.
	void ApplySequenceEffects(const Swim::Replay::EffectState& e, RenderSettings& settings, std::shared_ptr<const ColorLut> lut = nullptr);

	// Puts a sequence's live screen-space effects (SequenceView::Fx) into the frame's render
	// settings: shockwaves and spark bursts replace RenderSettings::Fx, and the impact flash and
	// chromatic pop add to Effects (call after ApplySequenceEffects). The camera parts (shake,
	// field-of-view punch) go on the replay camera instead: Swim::Replay::ApplyCameraFx.
	void ApplySequenceFx(const Swim::Replay::FxState& fx, RenderSettings& settings);

	// Loads the sequence's LUT file once per path (ReplaySequence::Lut).
	class SequenceLut
	{
	  public:
		// Maps the sequence's path to a file (relative to the sequence...). Unset: as given.
		explicit SequenceLut(std::function<std::filesystem::path(const std::string&)> resolve = {});

		// The table for the path (null when empty or unreadable; the error is kept).
		std::shared_ptr<const ColorLut> Get(const std::string& path);

		const std::string& GetError() const { return error; }

	  private:
		std::function<std::filesystem::path(const std::string&)> resolve;
		std::string loadedPath;
		std::shared_ptr<const ColorLut> lut;
		std::string error;
	};

} // namespace Engine
