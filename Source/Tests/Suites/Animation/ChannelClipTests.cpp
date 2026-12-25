#include "Engine/Systems/Animation/ChannelClip.h"
#include "Engine/Systems/Animation/ChannelRig.h"
#include "Tests/Framework/Test.h"

#include <array>
#include <cmath>
#include <string>

using namespace Swim::Animation;

namespace
{

	ChannelClip MakeClip()
	{
		ChannelClip clip;
		clip.Loop = 1.25f;
		clip.Blend = 0.1f;
		clip.Settings["Lies"] = true;
		clip.Settings["Gaze"] = 0.35f;
		clip.Settings["With"] = std::string("Foot \"left\"");
		clip.Events = { { 0.5f, "Step" }, { 0.75f, "Sound", 2.0f } };
		clip.Turning = { "Yaw" };
		clip.Channels = { { "Knee", { { 0.0f, 0.1f }, { 0.3f, 98.7654f, KeyEase::Linear }, { 0.6f, -1.0f / 3.0f, KeyEase::Hold } } }, { "Still", { { 0.0f, 4.0f } } },
			{ "Yaw", { { 0.0f, 0.0f }, { 0.5f, 180.0f }, { 0.9f, 360.0f } } } };
		return clip;
	}

} // namespace

SWIM_TEST("Animation.Channels", "TextAndCookedBytesHoldTheSameClip")
{
	const ChannelClip clip = MakeClip();
	const std::string text = WriteChannelClip(clip);
	std::string error;
	const auto read = ParseChannelClip(text, &error);
	SWIM_REQUIRE(read.has_value());
	SWIM_CHECK(*read == clip);
	SWIM_CHECK_EQUAL(WriteChannelClip(*read), text);
	const auto bytes = CookChannelClip(clip);
	const auto cooked = ReadChannelClip(bytes, &error);
	SWIM_REQUIRE(cooked.has_value());
	SWIM_CHECK(*cooked == clip);

	// Cut off anywhere it is refused, never half read.
	for (std::size_t size = 0; size < bytes.size(); ++size)
	{
		SWIM_CHECK(!ReadChannelClip(std::span(bytes).first(size)).has_value());
	}
}

SWIM_TEST("Animation.Channels", "WhatIsWrongInAFileIsSaid")
{
	for (const char* text : { "", "{}", "{ \"Format\": \"swim.animation\", \"Version\": 9 }", "{ \"Format\": \"swim.animation\", \"Channels\": { \"A\": [ [0] ] } }",
			 "{ \"Format\": \"swim.animation\", \"Channels\": { \"A\": [ [0, 1, \"Bouncy\"] ] } }", "{ \"Format\": \"swim.animation\", \"Events\": [ [\"Step\"] ] }" })
	{
		std::string error;
		SWIM_CHECK(!ParseChannelClip(text, &error).has_value());
		SWIM_CHECK(!error.empty());
	}
}

SWIM_TEST("Animation.Channels", "KeysAreMetAndNeverPassed")
{
	const ClipChannel channel{ "A", { { 0.0f, 0.0f }, { 1.0f, 10.0f }, { 1.5f, 10.0f }, { 2.0f, -4.0f } } };

	for (const ChannelKey& key : channel.Keys)
	{
		SWIM_CHECK_NEAR(SampleChannel(channel, key.At, false), key.Value, 1e-5f);
	}

	for (float at = -1.0f; at < 3.0f; at += 0.01f)
	{
		const float value = SampleChannel(channel, at, false);
		SWIM_CHECK(value >= -4.001f && value <= 10.001f);
	}

	const ClipChannel steps{ "B", { { 0.0f, 1.0f, KeyEase::Hold }, { 1.0f, 3.0f, KeyEase::Linear }, { 2.0f, 5.0f } } };
	SWIM_CHECK_NEAR(SampleChannel(steps, 0.99f, false), 1.0f, 1e-6f);
	SWIM_CHECK_NEAR(SampleChannel(steps, 1.25f, false), 3.5f, 1e-5f);
}

SWIM_TEST("Animation.Channels", "LoopsCloseAndGoOnTurning")
{
	const ChannelClip clip = MakeClip();
	const ClipChannel& yaw = *clip.Find("Yaw");
	// Past the last key it goes on to 360, which is where the next round begins.
	SWIM_CHECK_NEAR(SampleChannel(yaw, 0.95f, true, true), 360.0f, 1.0f);
	SWIM_CHECK(SampleChannel(yaw, 0.95f, true, false) < 200.0f);
	// A first key later than 0 is come to from the last one of the round before.
	const ClipChannel late{ "C", { { 0.25f, 0.0f, KeyEase::Linear }, { 0.75f, 1.0f, KeyEase::Linear } } };
	SWIM_CHECK_NEAR(SampleChannel(late, 0.0f, true), 0.5f, 1e-5f);
	SWIM_CHECK_NEAR(SampleChannel(late, 1.0f - 1e-4f, true), 0.5f, 1e-3f);
}

SWIM_TEST("Animation.Channels", "ABindingFillsTheRowOfItsPlayer")
{
	const ChannelClip clip = MakeClip();
	constexpr std::array<std::string_view, 3> names{ "Elbow", "Still", "Knee" };
	std::vector<std::string> unknown;
	const ChannelBinding binding(clip, names, &unknown);
	SWIM_CHECK(unknown == std::vector<std::string>{ "Yaw" });
	std::array<float, 3> row{ 7.0f, 7.0f, 7.0f };
	binding.Sample(clip, 0.0f, row);
	SWIM_CHECK_NEAR(row[0], 7.0f, 0.0f);
	SWIM_CHECK_NEAR(row[1], 4.0f, 0.0f);
	SWIM_CHECK_NEAR(row[2], 0.1f, 1e-6f);
}

SWIM_TEST("Animation.Channels", "SettingAKeyLeavesTheOthersAlone")
{
	ChannelClip clip;
	clip.Channels = { { "Knee", { { 0.0f, 10.0f }, { 1.0f, 20.0f }, { 2.0f, 5.0f } } }, { "Hip", { { 0.0f, 3.0f } } } };
	ChannelRig rig = GuessRig(clip);
	rig.Channels.push_back({ .Name = "Lids", .Rest = 0.5f });
	SetChannelKey(clip, rig, "Hip", 1.0f, 9.0f);
	SetChannelKey(clip, rig, "Lids", 2.0f, 1.0f);
	SetChannelKey(clip, rig, "Knee", 1.0f, 25.0f);
	SetChannelKey(clip, rig, "Knee", 1.5f, 7.0f);
	SWIM_CHECK_NEAR(SampleChannel(*clip.Find("Hip"), 0.0f, false), 3.0f, 0.0f);
	SWIM_CHECK_NEAR(SampleChannel(*clip.Find("Hip"), 1.0f, false), 9.0f, 0.0f);
	SWIM_CHECK_NEAR(SampleChannel(*clip.Find("Hip"), 2.0f, false), 3.0f, 0.0f);
	SWIM_CHECK_NEAR(SampleChannel(*clip.Find("Lids"), 1.0f, false), 0.5f, 0.0f);
	SWIM_CHECK_EQUAL(clip.Find("Knee")->Keys.size(), std::size_t{ 4 });
	SWIM_CHECK(clip == *ParseChannelClip(WriteChannelClip(clip)));
}

SWIM_TEST("Animation.Channels", "MirroredTwiceIsTheSame")
{
	ChannelClip clip;
	clip.Channels = { { "Left Knee", { { 0.0f, 10.0f }, { 1.0f, 20.0f } } }, { "Right Knee", { { 0.0f, -3.0f } } }, { "Twist", { { 0.0f, 0.0f }, { 1.0f, 30.0f } } } };
	ChannelRig rig = GuessRig(clip);

	for (RigChannel& channel : rig.Channels)
	{
		channel.Flips = channel.Name == "Twist";
	}

	const ChannelClip other = MirrorClip(clip, rig);
	SWIM_CHECK_NEAR(SampleChannel(*other.Find("Right Knee"), 1.0f, false), 20.0f, 0.0f);
	SWIM_CHECK_NEAR(SampleChannel(*other.Find("Twist"), 1.0f, false), -30.0f, 0.0f);
	SWIM_CHECK(MirrorClip(other, rig) == clip);
}
