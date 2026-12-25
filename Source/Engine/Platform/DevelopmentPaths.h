#pragma once

#include <string_view>

namespace Swim::Platform
{

	// The repository's Assets folder in development builds, "" in shipping ones. It stands in a
	// file of its own so that a program that must not carry the path (the player) defines this
	// function itself.
	std::string_view GetDevelopmentAssetRoot();

} // namespace Swim::Platform
