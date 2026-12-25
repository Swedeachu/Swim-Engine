#pragma once

#include <filesystem>

namespace Racing
{

	// The pictures of the boost meter, baked: a line of fire (a gas simulated in three
	// dimensions and looked through), the rubber streak it burns on and the tyre that laid it.
	// Writes boost_fire.tga, boost_streak.tga and boost_tyre.tga for Tools/Bake/Hud.cpp, which colours them.
	void BakeBoostFire(const std::filesystem::path& folder);

} // namespace Racing
