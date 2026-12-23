#pragma once

#include <cstdint>
#include <string_view>

namespace Swim::Platform
{

	bool SetCurrentThreadName(std::string_view name);
	bool SetCurrentThreadAffinity(uint64_t affinityMask);

	// Helper threads that build content while a scene is on screen: they give way to the
	// threads that make its frames.
	bool SetCurrentThreadBackground();

	// Sleeps for the duration with sub-millisecond precision (frame limiters).
	void SleepPrecise(uint64_t nanoseconds);

}
