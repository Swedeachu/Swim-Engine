#include "Engine/Systems/Replay/EditEffects.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayMotion.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Replay/Runtime/SequenceMotion.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <vector>

using namespace Swim::Replay;

namespace
{

	// A mover that curves (y = t^2) and runs along x until it stops dead at t = 1.
	class CurveSource : public IReplayCaptureSource
	{

	  public:
		void Capture(ReplayCapture& capture) override
		{
			const float t = static_cast<float>(capture.GetTime());
			NodeState& mover = capture.Node(10);
			mover.Kind = capture.Name("mesh");
			mover.Pose.Position = { std::min(t, 1.0f), t * t, 0.0f };
		}
	};

	Vec3 MoverAt(const ReplayView& view)
	{
		for (const auto& node : view.Nodes)
		{
			if (node.Id == 10)
			{
				return node.Pose.Position;
			}
		}

		SWIM_REQUIRE(false);
		return {};
	}

} // namespace

SWIM_TEST("Replay.Motion", "SlowMotionFollowsASmoothCurveThroughRecordedFrames")
{
	const auto path = std::filesystem::temp_directory_path() / "swim-replay-motion.swrp";
	{
		CurveSource source;
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(path, {}));
		recorder.AddSource(source);

		// 0..2 s at 10 frames per second.
		for (int frame = 0; frame <= 20; ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(path));

	// Played forward at 0.05x in small steps (frames roll forward) ...
	std::vector<Vec3> rolled;
	player.Seek(0.0);
	player.SetSpeed(0.05);
	player.Play();

	for (int i = 1; i <= 300; ++i)
	{
		rolled.push_back(MoverAt(player.Update(1.0 / 60.0)));
	}

	// ... matches what a seek to each time shows.
	for (int i = 1; i <= 300; i += 7)
	{
		const Vec3 seeked = MoverAt(player.Peek(i * 0.05 / 60.0));

		for (int axis = 0; axis < 3; ++axis)
		{
			SWIM_CHECK_NEAR(seeked[axis], rolled[i - 1][axis], 1.0e-5f);
		}
	}

	const auto at = [&](double t)
	{
		return MoverAt(player.Peek(t));
	};

	// Recorded frames are hit exactly.
	SWIM_CHECK_NEAR(at(0.3)[1], 0.09f, 1.0e-5f);
	SWIM_CHECK_NEAR(at(0.7)[0], 0.7f, 1.0e-5f);

	// The velocity does not jump at a recorded frame (straight lines would jump from 0.9 to 1.1).
	constexpr double h = 0.002;
	const float left = (at(0.5)[1] - at(0.5 - h)[1]) / float(h);
	const float right = (at(0.5 + h)[1] - at(0.5)[1]) / float(h);
	SWIM_CHECK(std::abs(left - right) < 0.02f);
	SWIM_CHECK_NEAR(left, 1.0f, 0.05f);

	// Stopping does not overshoot or wobble back.
	float last = at(0.85)[0];

	for (double t = 0.86; t < 1.3; t += 0.01)
	{
		const float x = at(t)[0];
		SWIM_CHECK(x <= 1.0f + 1.0e-5f);
		SWIM_CHECK(x >= last - 1.0e-6f);
		last = x;
	}

	player.Close();
	std::error_code ignored;
	std::filesystem::remove(path, ignored);
}

SWIM_TEST("Replay.Motion", "SmoothPositionWithoutNeighboursIsTheStraightLine")
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const Vec3 p = SmoothPosition(nullptr, { 0.0f, 0.0f, 0.0f }, { 2.0f, 4.0f, -2.0f }, nullptr, { nan, 0.0, 1.0, nan }, 0.25f);
	SWIM_CHECK_NEAR(p[0], 0.5f, 1.0e-6f);
	SWIM_CHECK_NEAR(p[1], 1.0f, 1.0e-6f);
	SWIM_CHECK_NEAR(p[2], -0.5f, 1.0e-6f);
}

SWIM_TEST("Replay.Motion", "ShutterSamplesSpreadOverTheOpenShutter")
{
	// 180 degrees at 30 fps: open 1/60 s around the frame, four slices of 1/240 s.
	const auto samples = ShutterSamples(1.0, 30.0, 180.0f, 4, std::numeric_limits<double>::quiet_NaN());
	SWIM_REQUIRE(samples.size() == 4);
	const double slice = 1.0 / 240.0;

	for (std::size_t i = 0; i < 4; ++i)
	{
		SWIM_CHECK_NEAR(samples[i].Time, 1.0 - 1.0 / 120.0 + (double(i) + 0.5) * slice, 1.0e-9);
		// Each render's blur covers exactly its own slice.
		SWIM_CHECK_NEAR(samples[i].Exposure, 1.0f, 1.0e-4f);
	}

	// The first sample after the previous frame's last render covers only its slice of a longer gap.
	const auto next = ShutterSamples(1.0 + 1.0 / 30.0, 30.0, 180.0f, 4, samples.back().Time);
	SWIM_CHECK_NEAR(next[0].Exposure, float(slice / (next[0].Time - samples.back().Time)), 1.0e-4f);
	SWIM_CHECK_NEAR(next[1].Exposure, 1.0f, 1.0e-4f);
	SWIM_CHECK(ShutterSamples(0.0, 30.0, 180.0f, 0, 0.0).size() == 1);
}

SWIM_TEST("Replay.Motion", "MotionBlurEffectFollowsTheSpeedRamp")
{
	// The library entry sets the blur; the stronger of two wins and survives transitions.
	const EffectSpec* spec = FindEffect("motion_blur");
	SWIM_REQUIRE(spec && spec->Category == "Time");
	std::vector<ClipEffect> stack{ ClipEffect{ "fx1", "motion_blur" } };
	stack[0].Numbers["shutter_angle"].Set(0.0, 90.0f);
	stack[0].Numbers["camera_only"].Set(0.0, 1.0f);
	const EffectState state = EvaluateEffectStack(stack, 0.0);
	SWIM_CHECK_NEAR(state.VelocityBlur.Amount, 1.0f, 1.0e-6f);
	SWIM_CHECK_NEAR(state.VelocityBlur.ShutterAngle, 90.0f, 1.0e-6f);
	SWIM_CHECK(state.VelocityBlur.CameraOnly);
	SWIM_CHECK(CombineEffects({}, state).VelocityBlur == state.VelocityBlur);

	// A clip at quarter speed plays a quarter of a recording second per second.
	EditClip clip;
	clip.Duration = 8.0;
	clip.Speed = 0.25;
	EditHit hit;
	hit.Clip = &clip;
	hit.Time = 2.0;
	SWIM_CHECK_NEAR(RecordingRate(hit), 0.25, 1.0e-6);
	SWIM_CHECK_NEAR(RecordingRate({}), 1.0, 1.0e-9);

	// 90 degrees: the blur covers a quarter of the time since the previous frame.
	Engine::MotionBlurTiming timing;
	timing.FrameRate = 30.0;
	timing.Span = 1.0 / 30.0;
	timing.Speed = 0.25;
	SWIM_CHECK_NEAR(Engine::MotionBlurExposure(state.VelocityBlur, timing), 0.25f, 1.0e-5f);

	// An override streaks the slow part as if it played at the override's speed.
	VelocityBlurState overridden = state.VelocityBlur;
	overridden.SpeedOverride = 1.0f;
	SWIM_CHECK_NEAR(Engine::MotionBlurExposure(overridden, timing), 1.0f, 1.0e-5f);

	Engine::RenderSettings settings;
	Engine::ApplyMotionBlur(state.VelocityBlur, timing, settings);
	SWIM_CHECK(settings.MotionBlur.Enabled);
	SWIM_CHECK(settings.MotionBlur.Mode == Swim::Render::MotionBlurMode::Camera);
	SWIM_CHECK_EQUAL(settings.MotionBlur.Samples, 12u);
	Engine::ApplyMotionBlur({}, timing, settings);
	SWIM_CHECK(!settings.MotionBlur.Enabled);
}
