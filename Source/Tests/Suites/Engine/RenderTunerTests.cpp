#include "Engine/Systems/Renderer/Runtime/RenderTuner.h"
#include "Tests/Framework/Test.h"

#include <filesystem>

namespace
{
	// Runs the tuner until it settles, timing option o as costs[o] milliseconds.
	void RunUntilSettled(Engine::RenderTuner& tuner, std::string_view name, const std::vector<double>& costs)
	{
		for (int i = 0; i < 10000 && !tuner.AllSettled(); ++i)
		{
			tuner.Sample(costs[tuner.Get(name)]);
		}
	}
} // namespace

SWIM_TEST("Engine.RenderTuner", "PicksTheFasterOptionAndKeepsTheFallbackOnATie")
{
	Engine::RenderTuner tuner;
	tuner.SetContext("gpu", "classic");
	tuner.Add("prepass", 2, 1);
	SWIM_CHECK_EQUAL(tuner.Get("prepass"), 1u);
	SWIM_CHECK(!tuner.Settled("prepass"));

	RunUntilSettled(tuner, "prepass", { 0.6, 1.0 });
	SWIM_CHECK(tuner.Settled("prepass"));
	SWIM_CHECK_EQUAL(tuner.Get("prepass"), 0u);

	// Within the minimum gain, the fallback stays.
	tuner.Retune();
	SWIM_CHECK(!tuner.Settled("prepass"));
	RunUntilSettled(tuner, "prepass", { 0.99, 1.0 });
	SWIM_CHECK_EQUAL(tuner.Get("prepass"), 1u);
}

SWIM_TEST("Engine.RenderTuner", "TriesOneChoiceAtATimeAndRemembersResultsPerContext")
{
	Engine::RenderTuner tuner;
	tuner.SetContext("gpu", "a");
	tuner.Add("first", 2, 0);
	tuner.Add("second", 3, 0);

	// While the first is measured the second stays on its fallback.
	for (int i = 0; i < 20; ++i)
	{
		tuner.Sample(1.0);
		SWIM_CHECK_EQUAL(tuner.Get("second"), 0u);
	}

	for (int i = 0; i < 10000 && !tuner.AllSettled(); ++i)
	{
		const double cost = (tuner.Get("first") == 1 ? 0.5 : 1.0) + (tuner.Get("second") == 2 ? 0.0 : 0.5);
		tuner.Sample(cost);
	}

	SWIM_CHECK_EQUAL(tuner.Get("first"), 1u);
	SWIM_CHECK_EQUAL(tuner.Get("second"), 2u);

	// Another context starts again; coming back restores what was chosen there.
	tuner.SetContext("gpu", "b");
	SWIM_CHECK(!tuner.AllSettled());
	SWIM_CHECK_EQUAL(tuner.Get("first"), 0u);
	tuner.SetContext("gpu", "a");
	SWIM_CHECK(tuner.AllSettled());
	SWIM_CHECK_EQUAL(tuner.Get("second"), 2u);

	// Saved and loaded results apply without measuring.
	const auto path = std::filesystem::temp_directory_path() / "swim-render-tuner-test.txt";
	SWIM_REQUIRE(tuner.Save(path));
	Engine::RenderTuner loaded;
	loaded.Add("first", 2, 0);
	loaded.Add("second", 3, 0);
	loaded.Load(path);
	loaded.SetContext("gpu", "a");
	SWIM_CHECK(loaded.AllSettled());
	SWIM_CHECK_EQUAL(loaded.Get("first"), 1u);
	SWIM_CHECK_EQUAL(loaded.Get("second"), 2u);
	loaded.SetContext("other gpu", "a");
	SWIM_CHECK(!loaded.AllSettled());
	std::error_code ignored;
	std::filesystem::remove(path, ignored);
}
