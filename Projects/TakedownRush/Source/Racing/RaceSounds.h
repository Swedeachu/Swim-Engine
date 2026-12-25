#pragma once

#include <cstdint>

// The sounds of the race and its menus, as files in Assets/Sounds. Tools/Bake/Sounds.cpp makes them
// (Build > Make Assets); a recording under the same name takes the place of any of them.
namespace TakedownRush
{

	enum class BreakKind : std::uint8_t
	{
		Planks,	   // Crates, barriers, benches: boards that snap and clatter down.
		Billboard, // The same and more of it, with a skin of sheet steel.
		Cart,	   // Sheet metal folding, and what was on it.
		Drums,	   // Hollow steel barrels.
		Boxes,	   // Cardboard.
		Straw,
		Cafe, // Light wood, crockery and glass.
		Count
	};

	inline constexpr int BreakTakes = 3; // How many different ones there are of each.

	namespace RaceSound
	{
		inline constexpr const char* EngineLow = "Sounds/engine_low.wav";	 // Loop.
		inline constexpr const char* EngineHigh = "Sounds/engine_high.wav"; // Loop.
		inline constexpr const char* EngineCpu = "Sounds/engine_cpu.wav";	 // Loop.
		inline constexpr const char* Boost = "Sounds/boost.wav";			 // Loop.
		inline constexpr const char* Skid = "Sounds/skid.wav";				 // Loop.
		inline constexpr const char* Scrape = "Sounds/scrape.wav";			 // Loop.
		inline constexpr const char* Wind = "Sounds/wind.wav";				 // Loop.
		inline constexpr const char* Rain = "Sounds/rain.wav";				 // Loop.
		inline constexpr const char* Crowd = "Sounds/crowd.wav";			 // Loop.
		inline constexpr const char* BoostStart = "Sounds/boost_start.wav";
		inline constexpr const char* Crash1 = "Sounds/crash_1.wav";
		inline constexpr const char* Crash2 = "Sounds/crash_2.wav";
		inline constexpr const char* Crash3 = "Sounds/crash_3.wav";
		inline constexpr const char* Hit = "Sounds/hit.wav";
		inline constexpr const char* Thud = "Sounds/thud.wav";
		inline constexpr const char* Glass = "Sounds/glass.wav";
		inline constexpr const char* Takedown = "Sounds/takedown.wav";
		inline constexpr const char* Revenge = "Sounds/revenge.wav";
		inline constexpr const char* NearMiss = "Sounds/near_miss.wav";
		inline constexpr const char* Horn = "Sounds/horn.wav";
		inline constexpr const char* Beep = "Sounds/beep.wav";
		inline constexpr const char* Go = "Sounds/go.wav";
		inline constexpr const char* Select = "Sounds/select.wav";
		inline constexpr const char* Move = "Sounds/move.wav";
		inline constexpr const char* Back = "Sounds/back.wav";
		inline constexpr const char* Cheer = "Sounds/cheer.wav";
		inline constexpr const char* Firework = "Sounds/firework.wav";
		inline constexpr const char* Lap = "Sounds/lap.wav";
		inline constexpr const char* Eliminated = "Sounds/eliminated.wav";
		inline constexpr const char* Landing = "Sounds/landing.wav";
		inline constexpr const char* SlowIn = "Sounds/slow_in.wav";
		inline constexpr const char* BoostFull = "Sounds/boost_full.wav";
		inline constexpr const char* Road = "Sounds/road.wav";			  // Loop: tyre roar on tarmac.
		inline constexpr const char* Ambience = "Sounds/ambience.wav";	  // Loop: the world's distant hum.
		inline constexpr const char* PassBy = "Sounds/pass_by.wav";	  // A car flashing past.
		inline constexpr const char* Splash = "Sounds/splash.wav";
		inline constexpr const char* Roar = "Sounds/roar.wav";			  // Something very large.
		inline constexpr const char* Rumble = "Sounds/rumble.wav";		  // A mountainside coming down.
		inline constexpr const char* TrainHorn = "Sounds/train_horn.wav";
		inline constexpr const char* Jet = "Sounds/jet.wav";			  // Right overhead.
		// What stands in the way, by kind and take.
		inline constexpr const char* Breaks[static_cast<int>(BreakKind::Count)][BreakTakes] = {
			{ "Sounds/break_planks_1.wav", "Sounds/break_planks_2.wav", "Sounds/break_planks_3.wav" },
			{ "Sounds/break_billboard_1.wav", "Sounds/break_billboard_2.wav", "Sounds/break_billboard_3.wav" },
			{ "Sounds/break_cart_1.wav", "Sounds/break_cart_2.wav", "Sounds/break_cart_3.wav" },
			{ "Sounds/break_drums_1.wav", "Sounds/break_drums_2.wav", "Sounds/break_drums_3.wav" },
			{ "Sounds/break_boxes_1.wav", "Sounds/break_boxes_2.wav", "Sounds/break_boxes_3.wav" },
			{ "Sounds/break_straw_1.wav", "Sounds/break_straw_2.wav", "Sounds/break_straw_3.wav" },
			{ "Sounds/break_cafe_1.wav", "Sounds/break_cafe_2.wav", "Sounds/break_cafe_3.wav" },
		};
	} // namespace RaceSound

} // namespace TakedownRush
