#pragma once

#include "Engine/Systems/Animation/ChannelRig.h"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

// What the Animation panel does to the keys and events of a clip. Nothing here needs a window.
namespace SwimEditor
{

	struct KeyRef
	{
		std::string Channel;
		float At = 0.0f;

		auto operator<=>(const KeyRef&) const = default;
	};

	using KeySet = std::set<KeyRef>;

	// Keys with their channels; the first of them is at 0.
	using CopiedKeys = std::vector<std::pair<std::string, Swim::Animation::ChannelKey>>;

	using CopiedPose = std::map<std::string, float>; // By channel.

	struct ClipChange
	{
		Swim::Animation::ChannelClip Clip;
		KeySet Chosen;	 // The keys it made or moved.
		int LeftOut = 0; // So many had no place.
	};

	float TidyTime(float at); // Four places.

	// A value that was read off between keys, as somebody would write it.
	float TidyValue(const Swim::Animation::RigChannel& channel, float value);

	// The latest time a key may have.
	float GetLastTime(const Swim::Animation::ChannelClip& clip, const Swim::Animation::ChannelRig& rig);

	KeySet FindKeys(const Swim::Animation::ChannelClip& clip, const KeySet& keys); // Those that are there.

	ClipChange DeleteKeys(const Swim::Animation::ChannelClip& clip, const KeySet& keys);

	// All go equally far, and none past an end. Others in their new places go.
	ClipChange MoveKeys(const Swim::Animation::ChannelClip& clip, const Swim::Animation::ChannelRig& rig, const KeySet& keys, float by);

	CopiedKeys CopyKeys(const Swim::Animation::ChannelClip& clip, const KeySet& keys);

	// The first of them comes to `at`. Keys of one channel can go `into` another one.
	ClipChange PasteKeys(const Swim::Animation::ChannelClip& clip, const Swim::Animation::ChannelRig& rig, const CopiedKeys& keys, float at, const std::string& into = {});

	CopiedPose CopyPose(const Swim::Animation::ChannelClip& clip, const Swim::Animation::ChannelRig& rig, float at);

	// Keys at `at`, only where the clip is not so already.
	Swim::Animation::ChannelClip PastePose(const Swim::Animation::ChannelClip& clip, const Swim::Animation::ChannelRig& rig, const CopiedPose& pose, float at, bool mirrored);

	// Events are kept by time, so one that changes may get another place: `rows` (row: place) follows it.
	void ChangeEvent(Swim::Animation::ChannelClip& clip, std::vector<std::size_t>& rows, std::size_t row, Swim::Animation::ClipEvent event);

} // namespace SwimEditor
