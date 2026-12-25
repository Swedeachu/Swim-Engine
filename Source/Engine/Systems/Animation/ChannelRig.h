#pragma once

#include "Engine/Systems/Animation/ChannelClip.h"

#include <string>
#include <string_view>
#include <vector>

// What the channels of a kind of clip are: for whoever edits them. A game describes its own; without
// that GuessRig makes do with what a clip holds.
namespace Swim::Animation
{

	struct RigChannel
	{
		std::string Name;		   // As in the clips: "Right Leg Knee".
		std::string Group;		   // "Right Leg".
		std::string Label;		   // "Knee".
		std::string Tooltip;
		float Least = -180.0f;	   // Of a slider; numbers past it can still be typed.
		float Most = 180.0f;
		float Step = 1.0f;
		float Rest = 0.0f;		   // What it is where a clip has no channel for it.
		std::string Mirror;		   // The one on the other side. Empty: itself.
		bool Flips = false;		   // Mirrored, its sign changes.
	};

	struct RigSetting
	{
		std::string Name;
		ClipSetting Rest;			   // Its kind, and what it is when a clip does not say.
		std::vector<std::string> Choices; // Of a text.
		std::string Tooltip;
	};

	// Times that mean something to the player of a clip: 1 is where the foot meets the ball.
	struct RigMark
	{
		float At = 0.0f;
		std::string Name;
	};

	struct ChannelRig
	{
		std::vector<RigChannel> Channels; // Those of a group together.
		std::vector<RigSetting> Settings;
		std::vector<RigMark> Marks;		  // Of clips that are played once.
		float Length = 0.0f;			  // The time at which such a clip ends; 0: with its last key.

		const RigChannel* Find(std::string_view channel) const;
		std::vector<std::string> GetGroups() const; // In their order.
	};

	ChannelRig GuessRig(const ChannelClip& clip);

	// A value of the channel at a time; its Rest without keys.
	float SampleRig(const ChannelClip& clip, const RigChannel& channel, float at);

	// The key of a channel at this time, made anew or changed. A channel that had none, or one number for
	// all the time, stays as it was at the times of the clip's other keys.
	void SetChannelKey(ChannelClip& clip, const ChannelRig& rig, std::string_view channel, float at, float value);

	// Left for right, in every key.
	ChannelClip MirrorClip(const ChannelClip& clip, const ChannelRig& rig);

} // namespace Swim::Animation
