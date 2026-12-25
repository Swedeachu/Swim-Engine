#include "Editor/App/ClipEdit.h"
#include "Tests/Framework/Test.h"

#include <cmath>
#include <string>

using namespace Swim::Animation;
using namespace SwimEditor;

namespace
{

	ChannelRig MakeRig()
	{
		ChannelRig rig;
		rig.Channels = { { .Name = "Turn", .Flips = true }, { .Name = "Left Knee", .Mirror = "Right Knee" }, { .Name = "Right Knee", .Mirror = "Left Knee" },
			{ .Name = "Left Side", .Rest = 5.0f, .Mirror = "Right Side", .Flips = true }, { .Name = "Right Side", .Rest = -5.0f, .Mirror = "Left Side", .Flips = true } };
		rig.Length = 2.0f;
		return rig;
	}

	ChannelClip MakeClip()
	{
		ChannelClip clip;
		clip.Events = { { 0.2f, "Step", 1.0f }, { 0.6f, "Impact" }, { 1.0f, "End" } };
		clip.Channels = { { "Left Knee", { { 0.0f, 10.0f }, { 0.5f, 90.0f, KeyEase::Hold }, { 1.0f, 20.0f, KeyEase::Linear }, { 2.0f, 0.0f } } },
			{ "Turn", { { 0.0f, 0.0f }, { 1.0f, 30.0f } } } };
		TidyChannelClip(clip);
		return clip;
	}

	std::string Write(const ChannelClip& clip, std::string_view channel)
	{
		std::string text;

		if (const ClipChannel* found = clip.Find(channel))
		{
			for (const ChannelKey& key : found->Keys)
			{
				char one[48];
				std::snprintf(one, sizeof(one), "%g:%g%s ", static_cast<double>(key.At), static_cast<double>(key.Value), key.Ease == KeyEase::Smooth ? "" : key.Ease == KeyEase::Linear ? "L" : "H");
				text += one;
			}
		}

		return text;
	}

} // namespace

SWIM_TEST("Editor.ClipEdit", "KeysGoToAnotherTimeAndComeBack")
{
	const ChannelClip clip = MakeClip();
	const ChannelRig rig = MakeRig();
	const KeySet two{ { "Left Knee", 0.5f }, { "Left Knee", 1.0f }, { "Nobody", 3.0f } };
	const CopiedKeys copied = CopyKeys(clip, two);
	SWIM_REQUIRE(copied.size() == 2);
	SWIM_CHECK_EQUAL(copied[0].second.At, 0.0f);

	const ClipChange pasted = PasteKeys(clip, rig, copied, 1.2f);
	SWIM_CHECK_EQUAL(Write(pasted.Clip, "Left Knee"), std::string("0:10 0.5:90H 1:20L 1.2:90H 1.7:20L 2:0 "));
	SWIM_CHECK_EQUAL(pasted.Chosen.size(), std::size_t{ 2 });
	SWIM_CHECK_EQUAL(pasted.LeftOut, 0);
	SWIM_CHECK(DeleteKeys(pasted.Clip, pasted.Chosen).Clip == clip);

	// What does not fit before the end is said.
	const ClipChange late = PasteKeys(clip, rig, copied, 1.8f);
	SWIM_CHECK_EQUAL(late.LeftOut, 1);
	SWIM_CHECK_EQUAL(Write(late.Clip, "Left Knee"), std::string("0:10 0.5:90H 1:20L 1.8:90H 2:0 "));

	// Beside a key that is not on a round time it is that key.
	ChannelClip odd;
	odd.Channels = { { "Left Knee", { { 0.0f, 1.0f }, { 0.07148f, 2.0f }, { 0.5f, 3.0f } } } };
	SWIM_CHECK_EQUAL(Write(PasteKeys(odd, rig, copied, 0.07148f).Clip, "Left Knee"), std::string("0:1 0.07148:90H 0.5:3 0.5715:20L "));

	const ClipChange cut = DeleteKeys(clip, two);
	SWIM_CHECK_EQUAL(Write(cut.Clip, "Left Knee"), std::string("0:10 2:0 "));
	SWIM_CHECK(PasteKeys(cut.Clip, rig, copied, 0.5f).Clip == clip);
	SWIM_CHECK(DeleteKeys(clip, { { "Turn", 0.0f }, { "Turn", 1.0f } }).Clip.Find("Turn") == nullptr);
}

SWIM_TEST("Editor.ClipEdit", "KeysGoIntoAnotherChannelAndAnotherClip")
{
	const ChannelRig rig = MakeRig();
	const ChannelClip clip = MakeClip();
	const CopiedKeys copied = CopyKeys(clip, { { "Left Knee", 0.0f }, { "Left Knee", 0.5f }, { "Left Knee", 2.0f } });

	// It had none: before and after it rests, and between them is only what was copied.
	SWIM_CHECK_EQUAL(Write(PasteKeys(clip, rig, copied, 0.0f, "Right Knee").Clip, "Right Knee"), std::string("0:10 0.5:90H 2:0 "));
	const CopiedKeys part = CopyKeys(clip, { { "Left Knee", 0.5f }, { "Left Knee", 1.0f } });
	SWIM_CHECK_EQUAL(Write(PasteKeys(clip, rig, part, 0.8f, "Right Side").Clip, "Right Side"), std::string("0:-5 0.5:-5 0.8:90H 1.3:20L 2:-5 "));

	// One that has keys keeps the others.
	SWIM_CHECK_EQUAL(Write(PasteKeys(clip, rig, part, 0.2f, "Turn").Clip, "Turn"), std::string("0:0 0.2:90H 0.7:20L 1:30 "));

	// Keys of several channels stay in theirs, in a new clip too.
	const CopiedKeys both = CopyKeys(clip, { { "Left Knee", 0.5f }, { "Turn", 1.0f } });
	ChannelClip fresh;
	fresh.Loop = 1.0f;
	const ClipChange into = PasteKeys(fresh, rig, both, 0.25f, "Right Knee");
	SWIM_CHECK_EQUAL(Write(into.Clip, "Left Knee"), std::string("0.25:90H "));
	SWIM_CHECK_EQUAL(Write(into.Clip, "Turn"), std::string("0.25:0 0.75:30 "));
	SWIM_CHECK(!into.Clip.Find("Right Knee"));
}

SWIM_TEST("Editor.ClipEdit", "MovedKeysStopAtTheEnds")
{
	const ChannelClip clip = MakeClip();
	const ChannelRig rig = MakeRig();
	const KeySet keys{ { "Left Knee", 0.5f }, { "Turn", 1.0f } };
	const ClipChange moved = MoveKeys(clip, rig, keys, 0.25f);
	SWIM_CHECK_EQUAL(Write(moved.Clip, "Left Knee"), std::string("0:10 0.75:90H 1:20L 2:0 "));
	SWIM_CHECK(MoveKeys(moved.Clip, rig, moved.Chosen, -0.25f).Clip == clip);
	SWIM_CHECK_EQUAL(Write(MoveKeys(clip, rig, keys, 9.0f).Clip, "Turn"), std::string("0:0 2:30 "));
	SWIM_CHECK_EQUAL(Write(MoveKeys(clip, rig, keys, -9.0f).Clip, "Left Knee"), std::string("0:90H 1:20L 2:0 "));
}

SWIM_TEST("Editor.ClipEdit", "APoseIsPastedAsItWasAndMirrored")
{
	const ChannelClip clip = MakeClip();
	const ChannelRig rig = MakeRig();
	const CopiedPose pose = CopyPose(clip, rig, 0.5f);
	SWIM_CHECK_EQUAL(pose.at("Left Side"), 5.0f);
	const ChannelClip pasted = PastePose(clip, rig, pose, 1.5f, false);

	for (const RigChannel& channel : rig.Channels)
	{
		SWIM_CHECK(std::abs(SampleRig(pasted, channel, 1.5f) - pose.at(channel.Name)) < 0.06f);
		SWIM_CHECK_EQUAL(SampleRig(pasted, channel, 0.0f), SampleRig(clip, channel, 0.0f));
	}

	// What is so already gets no key.
	SWIM_CHECK(!pasted.Find("Right Knee"));
	SWIM_CHECK(PastePose(clip, rig, pose, 0.5f, false) == clip);

	const ChannelClip mirrored = PastePose(clip, rig, pose, 1.5f, true);
	SWIM_CHECK_EQUAL(SampleRig(mirrored, *rig.Find("Right Knee"), 1.5f), 90.0f);
	SWIM_CHECK_EQUAL(SampleRig(mirrored, *rig.Find("Left Knee"), 1.5f), 0.0f);
	SWIM_CHECK(std::abs(SampleRig(mirrored, *rig.Find("Turn"), 1.5f) + pose.at("Turn")) < 0.06f);
	SWIM_CHECK_EQUAL(SampleRig(mirrored, *rig.Find("Left Side"), 1.5f), 5.0f);
}

SWIM_TEST("Editor.ClipEdit", "MirroredTwiceIsTheClipAgain")
{
	const ChannelRig rig = MakeRig();
	ChannelClip clip = PastePose(MakeClip(), rig, { { "Left Side", 12.0f }, { "Turn", -7.0f } }, 0.3f, false);
	clip.Turning = { "Turn" };
	const ChannelClip once = MirrorClip(clip, rig);
	SWIM_CHECK(!(once == clip));
	SWIM_CHECK(MirrorClip(once, rig) == clip);
	SWIM_CHECK_EQUAL(WriteChannelClip(MirrorClip(once, rig)), WriteChannelClip(clip));
}

SWIM_TEST("Editor.ClipEdit", "AnEventKeepsItsRowWhileItPassesOthers")
{
	ChannelClip clip = MakeClip();
	std::vector<std::size_t> rows;
	ChangeEvent(clip, rows, 0, { 0.7f, "Step", 1.0f });
	SWIM_CHECK_EQUAL(clip.Events[1].Name, std::string("Step"));
	SWIM_CHECK_EQUAL(clip.Events[rows[0]].Name, std::string("Step"));
	ChangeEvent(clip, rows, 0, { 1.5f, "Stamp", 2.0f });
	SWIM_CHECK_EQUAL(clip.Events[2].Name, std::string("Stamp"));
	SWIM_CHECK_EQUAL(clip.Events[rows[1]].Name, std::string("Impact"));
	SWIM_CHECK_EQUAL(clip.Events[rows[2]].Name, std::string("End"));
	ChangeEvent(clip, rows, 0, { 0.2f, "Step", 1.0f });
	SWIM_CHECK(clip == MakeClip());
}
