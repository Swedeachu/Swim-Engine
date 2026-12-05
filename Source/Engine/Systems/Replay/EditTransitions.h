#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Tooling/Json.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// A shader transition for the Effects browser's Transitions folder and the screen
	// compositor (Engine::ScreenTransition). Its picture is the runtime program Program
	// (Shaders/Slang/Transitions/<Name>.slang compiles as Transition<Name>); its parameters
	// reach the shader in this order, packed into 16 slots (a colour takes three).
	//
	// Adding one: write Transitions/<Name>.slang (include TransitionCommon.slang and define
	// float3 Transition(float2 uv, float p)), then add an entry to TransitionLibrary in
	// EditTransitions.cpp with Program "Transition<Name>" and its parameters.
	struct TransitionSpec
	{
		std::string Id; // Stable: saved in projects.
		std::string Name;
		std::string Category; // Browser folder under "Transitions".
		std::string Description;
		std::string Thumbnail; // Hint: "dissolve", "dip_black", "whip", "zoom", "glitch", "leak", "luma", "spin"...
		std::string Program;
		std::vector<EffectParamSpec> Params;
		double DefaultDuration = 1.0;
		TransitionAlign DefaultAlign = TransitionAlign::Center;
		EaseSpec DefaultEase = Ease::Linear;

		const EffectParamSpec* FindParam(std::string_view id) const;
	};

	inline constexpr std::size_t TransitionParamSlots = 16;

	// Every transition, in browser order.
	const std::vector<TransitionSpec>& TransitionLibrary();

	const TransitionSpec* FindTransition(std::string_view id);

	Tooling::Json ToJson(const TransitionSpec& transition);

	// A transition's parameter values (set ones, else the defaults) and their shader slots.
	EffectParamValues TransitionValues(const TransitionSpec& spec, const Transition& transition);

	std::array<float, TransitionParamSlots> PackTransitionParams(const TransitionSpec& spec, const Transition& transition);

	// The time range a transition into a clip starting at cut covers.
	struct TransitionWindow
	{
		double Start = 0.0;
		double End = 0.0;
	};

	TransitionWindow TransitionWindowAt(const Transition& transition, double cut);

	// Puts a registered transition on the join at a clip's start (from what shows before: the
	// clip before it on its track, else what is below). duration <= 0 and unset options keep
	// the transition's defaults; params is an object {param: number or [r, g, b]} (clamped to
	// the ranges). Throws std::invalid_argument.
	void ApplyTransition(EditSequence& sequence, ClipId clip, std::string_view id, double duration = 0.0,
		std::optional<TransitionAlign> align = std::nullopt, const Tooling::Json& params = {}, std::optional<EaseSpec> ease = std::nullopt);

	// The clip starting nearest a time on a track (within tolerance seconds): the right-hand
	// side of the join there. NoClip when none.
	ClipId FindJoin(const EditSequence& sequence, std::string_view track, double time, double tolerance = 0.25);

	// Saved form of a transition's registry part (name, align, ease, params).
	void TransitionRegistryToJson(const Transition& transition, Tooling::Json& json);

	void TransitionRegistryFromJson(const Tooling::Json& json, Transition& transition);

	// A shader transition showing at one time, as a host drives the compositor with it.
	// Before the cut the timeline shows From (FromLive), after it To; the other picture is
	// the clip at its own source time past its edit point (its handles: the outgoing clip
	// played on, the incoming one from before its in-point).
	struct EditTransitionView
	{
		bool Active = false;
		std::string Name;			 // TransitionSpec::Id.
		std::string Program;		 // Runtime shader program.
		float Progress = 0.0f;		 // Eased.
		float LinearProgress = 0.0f; // In time.
		float Seconds = 0.0f;		 // Since the window began.
		std::array<float, TransitionParamSlots> Params{};
		TransitionAlign Align = TransitionAlign::Center;
		double Cut = 0.0; // Sequence seconds of the join.
		double Start = 0.0;
		double End = 0.0;
		ClipId FromClip = NoClip; // NoClip: nothing there (black) or below the track.
		ClipId ToClip = NoClip;
		double FromSource = 0.0; // Each side's clip source seconds now.
		double ToSource = 0.0;
		bool FromLive = true;
	};

} // namespace Swim::Replay
