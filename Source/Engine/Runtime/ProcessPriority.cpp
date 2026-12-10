#include "Engine/Runtime/ProcessPriority.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace Engine
{

	int ApplyGameProcessPriority()
	{
#ifdef _WIN32
		int applied = 0;
		HANDLE process = GetCurrentProcess();

		if (SetPriorityClass(process, ABOVE_NORMAL_PRIORITY_CLASS))
		{
			++applied;
		}

		// Opt out of execution-speed throttling (EcoQoS) and of the timer-resolution
		// throttling Windows 11 applies to windows it considers occluded or minimized.
		PROCESS_POWER_THROTTLING_STATE throttling{};
		throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
		throttling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
		throttling.StateMask = 0;

		if (SetProcessInformation(process, ProcessPowerThrottling, &throttling, sizeof(throttling)))
		{
			++applied;
		}

#ifdef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
		throttling.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
		throttling.StateMask = 0;

		if (SetProcessInformation(process, ProcessPowerThrottling, &throttling, sizeof(throttling)))
		{
			++applied;
		}
#endif

		return applied;
#else
		return 0;
#endif
	}

} // namespace Engine
