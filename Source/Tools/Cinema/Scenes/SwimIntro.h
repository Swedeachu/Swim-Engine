#pragma once

#include "Tools/Cinema/CinemaScene.h"

#include <memory>

namespace Cinema
{

	// The engine's start-up film: a wave breaks over a concrete and steel wall, and the sign on it
	// strikes up through the water running off.
	namespace SwimIntro
	{

		// Neon groups.
		constexpr int LetterCount = 4;			// S W I M are groups 0..3.
		constexpr int EngineGroup = 4;			// E N G I N E: 4..9.
		constexpr int WaveGroup = 10;			// The lines under the name: 10..12.
		constexpr double Length = 9.2;
		constexpr double WaveStart = 0.55;		// The water begins to move.
		constexpr double WaveHits = 1.35;		// It is across the wall.
		constexpr double LetterTimes[LetterCount] = { 4.10, 4.44, 4.72, 4.98 };
		constexpr double EngineTime = 5.45;
		constexpr double FullTime = 6.15;		// Everything strikes at once.
		constexpr double FadeTime = 8.45;

		// How bright a group burns, 0..1 (over 1 as it strikes). The sound follows it too.
		float Brightness(int group, double time);

		std::vector<float> Sound();

	} // namespace SwimIntro

	std::unique_ptr<Scene> MakeSwimIntro();

} // namespace Cinema
