#include "Tests/Framework/Test.h"

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Racing/RaceAudio.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceSounds.h"

using namespace TakedownRush;

// The boost went on roaring behind the pause screen: what sounds on and on is silent there, also
// what is asked for meanwhile, and comes back as loud as it should be.
SWIM_TEST("RacingAudio", "LoopingSoundsAreSilentWhilePaused")
{
	Engine::AudioSystemDesc desc;
	desc.Output = Engine::AudioOutput::Null;
	Engine::AudioSystem audio(desc, nullptr);
	audio.SetProjectFiles(GetRaceFiles());
	RaceLoops loops;
	loops.Start(&audio);
	Engine::PlayParams params;
	params.Volume = 0.35f;
	const auto rain = loops.Play(RaceSound::Rain, params);
	params.Volume = 0.0f;
	const auto boost = loops.Play(RaceSound::Boost, params);
	SWIM_REQUIRE(rain && boost);
	loops.SetVolume(boost, 0.32f, 0.1f);
	SWIM_CHECK(loops.GetHeard(rain) == 0.35f && loops.GetHeard(boost) == 0.32f);

	loops.SetPaused(true);
	SWIM_CHECK(loops.GetHeard(rain) == 0.0f && loops.GetHeard(boost) == 0.0f);
	loops.SetVolume(boost, 0.2f, 0.1f);
	params.Volume = 0.5f;
	const auto late = loops.Play(RaceSound::Wind, params);
	SWIM_CHECK(loops.GetHeard(boost) == 0.0f && loops.GetHeard(late) == 0.0f);

	loops.SetPaused(false);
	SWIM_CHECK(loops.GetHeard(rain) == 0.35f && loops.GetHeard(boost) == 0.2f && loops.GetHeard(late) == 0.5f);
	SWIM_CHECK(loops.Count() == 3);
	loops.Stop(0.0f);
	SWIM_CHECK(loops.Count() == 0);
}
