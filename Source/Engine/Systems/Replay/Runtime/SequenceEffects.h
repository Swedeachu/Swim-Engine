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

	// Everything an edit puts into a frame's render settings, applied and taken back out as one
	// layer over the host's own settings. Use it instead of the free functions when the settings
	// persist between frames (they are not rebuilt from the host's each frame): the free functions
	// leave a sequence's blur and fog behind once its effects end. Apply each frame the edit
	// shows (the edit's view at the playhead, so an effect out of range or seeked away is gone);
	// Clear when it stops showing (its project closes, the host leaves for a menu): effects,
	// grade, looks, FX, motion blur and the particle clock reset, and the blur strength and fog
	// go back to the host's.
	class SequenceEffectsLayer
	{
	  public:
		void Apply(const Swim::Replay::EffectState& effects, const Swim::Replay::FxState& fx, RenderSettings& settings,
			std::shared_ptr<const ColorLut> lut = nullptr);

		// Takes the layer out of settings (nothing when it is not applied).
		void Clear(RenderSettings& settings);

		bool IsApplied() const { return applied; }

	  private:
		bool applied = false;
		float hostBlur = 0.0f;	 // The host's blur strength under the layer.
		float writtenBlur = 0.0f; // What the layer last wrote (another value: the host changed it).
		Swim::Render::FogSettings hostFog{};
	};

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
