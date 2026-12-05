#pragma once

#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Replay/ReplayTrack.h"
#include "Engine/Systems/Tooling/Json.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	struct EditClip;
	struct TransformState;

	// One parameter of a clip effect or a transition, as an effects browser and Effect Controls
	// list it: numbers have a range, colours are linear RGB.
	enum class EffectParamKind : std::uint8_t
	{
		Number,
		Angle, // Degrees.
		Color,
		Toggle, // 0 or 1.
	};

	const char* ToString(EffectParamKind kind);

	struct EffectParamSpec
	{
		std::string Id;
		std::string Name;
		EffectParamKind Kind = EffectParamKind::Number;
		float Default = 0.0f;
		float Min = 0.0f;
		float Max = 1.0f;
		Vec3 DefaultColor{ 1.0f, 1.0f, 1.0f };
		std::string Unit; // "px", "%", "stops"... for display.
	};

	Tooling::Json ToJson(const EffectParamSpec& param);

	// Parameter values at one time (keyed, else the defaults).
	struct EffectParamValues
	{
		std::map<std::string, float> Numbers;
		std::map<std::string, Vec3> Colors;

		float Get(std::string_view id, float fallback = 0.0f) const;

		Vec3 Color(std::string_view id, Vec3 fallback = { 1.0f, 1.0f, 1.0f }) const;
	};

	// A video effect for clips and adjustment clips: what a browser shows (folder, name, a
	// thumbnail hint the UI maps to an icon or preview) and how its parameters drive the screen
	// effects and grade (EffectState).
	struct EffectSpec
	{
		std::string Id; // Stable: saved in projects.
		std::string Name;
		std::string Category; // Browser folder under "Video Effects".
		std::string Description;
		std::string Thumbnail; // Hint: "blur", "color", "vignette", "grain", "split", "bars", "flash"...
		std::vector<EffectParamSpec> Params;
		std::function<void(const EffectParamValues& values, EffectState& state)> Apply;
		// Effects that move the frame (beat hits): applied over the clip's transform at a source time.
		std::function<void(const EffectParamValues& values, double source, TransformState& transform)> Move;
		// Effects that change over time on their own (flicker, pulses): applied after Apply at a source time.
		std::function<void(const EffectParamValues& values, double source, EffectState& state)> Animate;

		const EffectParamSpec* FindParam(std::string_view id) const;
	};

	// Beat hits ("Beat Hits" folder): short keyed bursts that land on beats. Each has a "hit"
	// envelope (0..1, keyed by ApplyBeatHits: up over Attack seconds to 1 on the beat, down
	// over Decay) and an "intensity" scale.
	struct BeatHitPreset
	{
		std::string Effect;
		double Attack = 0.03; // Timeline seconds before the beat.
		double Decay = 0.25;  // After it.
	};

	// The Beat Hits' default "intensity": a hit on every beat at full strength is far too much.
	inline constexpr float DefaultBeatHitIntensity = 0.4f;

	const std::vector<BeatHitPreset>& BeatHitPresets();

	const BeatHitPreset* FindBeatHit(std::string_view effect);

	// Every clip effect, in browser order.
	const std::vector<EffectSpec>& EffectLibrary();

	const EffectSpec* FindEffect(std::string_view id);

	Tooling::Json ToJson(const EffectSpec& effect);

	// An effect on a clip: parameters keyed in the clip's source seconds (unkeyed ones keep
	// their defaults). The stack applies in order, before the adjustment clips above.
	struct ClipEffect
	{
		std::string Id;		// Unique in the clip ("fx1"...).
		std::string Effect; // EffectSpec::Id.
		bool Enabled = true;
		std::map<std::string, Track<float>> Numbers;
		std::map<std::string, Track<Vec3>> Colors;

		EffectParamValues Evaluate(const EffectSpec& spec, double source) const;
	};

	// The clip's own effects at a source time (unknown or disabled effects are skipped).
	EffectState EvaluateEffectStack(const std::vector<ClipEffect>& stack, double source, EffectState state = {});

	// A clip's frame as placed on screen (Premiere's Motion and Opacity). Positions are
	// fractions of the frame from its centre (+x right, +y down); the anchor is the point of the
	// frame that sits at the position and that scale and rotation turn about (0.5, 0.5: the
	// centre). Crops are fractions of each side. Uncovered screen is black.
	struct TransformState
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Scale = 1.0f;
		float ScaleX = 1.0f; // Times Scale (non-uniform).
		float ScaleY = 1.0f;
		float Rotation = 0.0f; // Degrees, clockwise.
		float AnchorX = 0.5f;
		float AnchorY = 0.5f;
		float Opacity = 1.0f; // Over black.
		float CropLeft = 0.0f;
		float CropTop = 0.0f;
		float CropRight = 0.0f;
		float CropBottom = 0.0f;

		bool IsIdentity() const;

		bool operator==(const TransformState&) const = default;
	};

	// Keyed transform channels: position_x, position_y, scale, scale_x, scale_y, rotation,
	// anchor_x, anchor_y, opacity, crop_left, crop_top, crop_right, crop_bottom.
	struct ClipTransform
	{
		std::map<std::string, Track<float>> Channels;

		static const std::vector<EffectParamSpec>& ChannelSpecs();

		static const EffectParamSpec* FindChannel(std::string_view name);

		TransformState Evaluate(double source) const;

		bool Empty() const { return Channels.empty(); }
	};

	// The clip's transform at a source time with the stack's moving effects (beat hits) over it.
	TransformState EvaluateClipTransform(const ClipTransform& transform, const std::vector<ClipEffect>& stack, double source);

	// Effect Controls operations on one clip (wrap them in ApplyEdit for undo). Values are
	// clamped to the parameter's range; EditError-style failures throw std::invalid_argument.
	ClipEffect& AddClipEffect(EditClip& clip, std::string_view effect, std::optional<std::size_t> index = std::nullopt);

	ClipEffect& FindClipEffect(EditClip& clip, std::string_view instance);

	void RemoveClipEffect(EditClip& clip, std::string_view instance);

	void MoveClipEffect(EditClip& clip, std::string_view instance, std::size_t index);

	// Keys a parameter at a source time (constant: the track becomes that one value).
	void KeyClipEffect(EditClip& clip, std::string_view instance, std::string_view param, double source, const Tooling::Json& value,
		EaseSpec ease = Ease::Linear, bool constant = false);

	void KeyClipTransform(
		EditClip& clip, std::string_view channel, double source, float value, EaseSpec ease = Ease::Linear, bool constant = false);

	// Saved forms.
	Tooling::Json ToJson(const ClipEffect& effect);

	ClipEffect ClipEffectFromJson(const Tooling::Json& json);

	Tooling::Json ToJson(const ClipTransform& transform);

	ClipTransform ClipTransformFromJson(const Tooling::Json& json);

	Tooling::Json ToJson(const TransformState& state);

} // namespace Swim::Replay
