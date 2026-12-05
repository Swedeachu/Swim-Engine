#include "Engine/Systems/Renderer/Features/RenderMask.h"
#include "Engine/Systems/Renderer/Features/ScreenLooks.h"
#include "Engine/Systems/Replay/EditBulletTime.h"
#include "Engine/Systems/Replay/EditEffects.h"
#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/EditTransitions.h"
#include "Engine/Systems/Replay/ReplayLooks.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Tests/Framework/Test.h"

#include <cmath>
#include <filesystem>
#include <numeric>

using namespace Swim::Replay;

namespace
{

	class StillSource : public IReplayCaptureSource
	{
	  public:
		void Capture(ReplayCapture& capture) override
		{
			NodeState& node = capture.Node(10);
			node.Kind = capture.Name("mesh");
			node.Pose.Position = { static_cast<float>(capture.GetTime()), 0.0f, 0.0f };
		}
	};

} // namespace

SWIM_TEST("Replay.Looks", "RenderMaskTagsAndParsesLayerSets")
{
	using namespace Engine;
	const auto tagged = WithRenderMask(Swim::Render::RenderObjectFlags{}, RenderMaskLayer::Projectile);
	SWIM_CHECK(GetRenderMask(tagged) == RenderMaskLayer::Projectile);
	SWIM_CHECK(GetRenderMask(WithRenderMask(tagged, RenderMaskLayer::Sky)) == RenderMaskLayer::World);
	SWIM_CHECK(ParseRenderMaskSet("") == RenderMaskAll);
	SWIM_CHECK(ParseRenderMaskSet("player, projectile") == (RenderMaskBit(RenderMaskLayer::Player) | RenderMaskBit(RenderMaskLayer::Projectile)));
	SWIM_CHECK(ParseRenderMaskSet("!viewmodel") == (RenderMaskAll & ~RenderMaskBit(RenderMaskLayer::Viewmodel)));
}

SWIM_TEST("Replay.Looks", "GlowWeightsSumToOneAndTrailsProject")
{
	using namespace Engine;

	for (const bool deep : { true, false })
	{
		for (const float radius : { 0.0f, 0.5f, 1.0f })
		{
			const auto w = ScreenLooks::GlowWeights(deep, radius, 8);
			SWIM_CHECK_NEAR(std::accumulate(w.begin(), w.end(), 0.0f), 1.0f, 1e-4f);
		}
	}

	// A wider deep glow puts more weight on the widest scale.
	SWIM_CHECK(ScreenLooks::GlowWeights(true, 1.0f, 8).back() > ScreenLooks::GlowWeights(true, 0.0f, 8).back());

	RenderFeatureView view;
	view.ViewProjection = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	view.Width = 1920;
	view.Height = 1080;
	ScreenLookSettings::Trail trail;
	trail.Points = { { -0.5f, 0.0f, 0.5f }, { 0.0f, 0.0f, 0.5f }, { 0.5f, 0.5f, 0.5f } };
	const auto segments = ScreenLooks::ProjectTrails({ trail }, view);
	SWIM_REQUIRE(segments.size() == 2);
	SWIM_CHECK_NEAR(segments[0].Points[2], 960.0f, 1e-3f);
	SWIM_CHECK_NEAR(segments[0].Points[3], 540.0f, 1e-3f);
	SWIM_CHECK(ScreenLooks::ProjectTrails({ trail }, view, 1).size() == 1);
}

SWIM_TEST("Replay.Looks", "LibraryHasTheLooksAndCombineAddsAmounts")
{
	for (const char* id : { "glow", "halation", "film_bloom", "god_rays", "trails", "lens_distortion", "edge_chromatic",
			 "contrast_curves", "pixel_sort", "datamosh", "depth_fog", "look_teal_orange", "montage_deep_glow" })
	{
		SWIM_CHECK(FindEffect(id) != nullptr);
	}

	SWIM_CHECK(FindTransition("depth_wipe") != nullptr);

	LookState a;
	a.Glow = 1.0f;
	a.Halation = 0.5f;
	LookState b;
	b.Glow = 0.5f;
	b.CurveContrast = 0.3f;
	const LookState c = CombineLooks(a, b);
	SWIM_CHECK(c.Glow > 1.0f && c.Halation == 0.5f && c.CurveContrast == 0.3f);
	SWIM_CHECK(CombineLooks(LookState{}, LookState{}) == LookState{});
}

SWIM_TEST("Replay.Looks", "BulletTimeHoldsTheWorldWhileAnOrbitShotRuns")
{
	const auto dir = std::filesystem::temp_directory_path() / "swim-looks-bullet";
	std::error_code ignored;
	std::filesystem::remove_all(dir, ignored);
	std::filesystem::create_directories(dir);
	{
		StillSource source;
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(dir / "one.swrp", {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= 40; ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	EditProject project;
	project.SetFolder(dir / "edit");
	const std::string one = ImportMedia(project, dir / "one.swrp", BinKind::Recording, nullptr).Id;
	ClipId clip = NoClip;
	ApplyEdit(project,
		[&](EditProject&)
		{
			clip = InsertClip(project, project.GetMain(), "V1", one, 0.0, -1.0, 0.0);
		});

	BulletTimeDesc desc;
	desc.At = 1.0;
	desc.Hold = 2.0;
	desc.Ramp = 0.0;
	desc.Point = Vec3{ 0.0f, 0.0f, 0.0f };
	SWIM_CHECK_THROWS(BulletTime(project, project.GetMain(), clip, BulletTimeDesc{}), EditError);
	std::string shot;
	ApplyEdit(project,
		[&](EditProject&)
		{
			shot = BulletTime(project, project.GetMain(), clip, desc);
		});

	const EditClip& c = *project.GetMain().FindClip(clip);
	SWIM_REQUIRE(c.Project.FindShot(shot) != nullptr);
	SWIM_CHECK_NEAR(*c.Project.TimeScale.Evaluate(2.0), 0.0f, 1e-6f);
	SWIM_CHECK_NEAR(*c.Project.TimeScale.Evaluate(3.5), 1.0f, 1e-6f);
	// The world stands still over the hold and plays on after it.
	SWIM_CHECK_NEAR(c.Project.ToRecordingTime(1.5), c.Project.ToRecordingTime(2.5), 1e-3);
	SWIM_CHECK_NEAR(c.Project.ToRecordingTime(3.5), 1.5, 0.02);

	// A host's camera aims it without a player: the subject is Radius in front of the camera.
	BulletTimeDesc aimed;
	aimed.At = 4.0;
	aimed.Hold = 1.0;
	aimed.Ramp = 0.0;
	aimed.Radius = 3.0f;
	double asked = -1.0;
	ApplyEdit(project,
		[&](EditProject&)
		{
			shot = BulletTime(project, project.GetMain(), clip, aimed,
				[&](const EditClip&, double timeline, double) -> std::optional<CameraPose>
				{
					asked = timeline;
					CameraPose pose;
					pose.Valid = true;
					pose.Position = Vec3{ 10.0f, 2.0f, 0.0f };
					return pose;
				});
		});
	SWIM_CHECK(project.GetMain().FindClip(clip)->Project.FindShot(shot) != nullptr);
	SWIM_CHECK_NEAR(asked, 4.0, 1e-9);
	std::filesystem::remove_all(dir, ignored);
}
