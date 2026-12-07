#pragma once

#include <filesystem>

// The racing game's sound effects, synthesised (no recordings ship with it): engines, boost,
// tyres, metal, glass, whooshes, stingers, the crowd and fireworks. Written once as WAV files
// to a cache folder and played from there.
namespace Game::Racing
{

	// The folder holding the WAVs, generating any that are missing. Empty if it cannot be written.
	std::filesystem::path EnsureRaceSounds();

	// File names (inside that folder).
	namespace RaceSound
	{
		inline constexpr const char* EngineLow = "engine_low.wav";	 // Loop.
		inline constexpr const char* EngineHigh = "engine_high.wav"; // Loop.
		inline constexpr const char* EngineCpu = "engine_cpu.wav";	 // Loop.
		inline constexpr const char* Boost = "boost.wav";			 // Loop.
		inline constexpr const char* Skid = "skid.wav";				 // Loop.
		inline constexpr const char* Scrape = "scrape.wav";			 // Loop.
		inline constexpr const char* Wind = "wind.wav";				 // Loop.
		inline constexpr const char* Rain = "rain.wav";				 // Loop.
		inline constexpr const char* Crowd = "crowd.wav";			 // Loop.
		inline constexpr const char* BoostStart = "boost_start.wav";
		inline constexpr const char* Crash1 = "crash_1.wav";
		inline constexpr const char* Crash2 = "crash_2.wav";
		inline constexpr const char* Crash3 = "crash_3.wav";
		inline constexpr const char* Hit = "hit.wav";
		inline constexpr const char* Thud = "thud.wav";
		inline constexpr const char* Glass = "glass.wav";
		inline constexpr const char* Takedown = "takedown.wav";
		inline constexpr const char* Revenge = "revenge.wav";
		inline constexpr const char* NearMiss = "near_miss.wav";
		inline constexpr const char* Horn = "horn.wav";
		inline constexpr const char* Beep = "beep.wav";
		inline constexpr const char* Go = "go.wav";
		inline constexpr const char* Select = "select.wav";
		inline constexpr const char* Move = "move.wav";
		inline constexpr const char* Back = "back.wav";
		inline constexpr const char* Cheer = "cheer.wav";
		inline constexpr const char* Firework = "firework.wav";
		inline constexpr const char* Lap = "lap.wav";
		inline constexpr const char* Eliminated = "eliminated.wav";
		inline constexpr const char* Landing = "landing.wav";
		inline constexpr const char* SlowIn = "slow_in.wav";
		inline constexpr const char* BoostFull = "boost_full.wav";
		inline constexpr const char* Road = "road.wav";			  // Loop: tyre roar on tarmac.
		inline constexpr const char* Ambience = "ambience.wav";	  // Loop: the world's distant hum.
		inline constexpr const char* PassBy = "pass_by.wav";	  // A car flashing past.
	} // namespace RaceSound

} // namespace Game::Racing
