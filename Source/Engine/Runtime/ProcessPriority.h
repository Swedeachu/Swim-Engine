#pragma once

namespace Engine
{

	// Scheduling for an interactive game process: above-normal process priority, and Windows
	// power throttling (EcoQoS: lower clocks and efficiency cores for "background" work) turned
	// off for the process, so a laptop keeps the game on fast cores at full clock. Each step is
	// best effort and silently skipped where the OS refuses it. Returns how many steps applied.
	// No-op off Windows.
	int ApplyGameProcessPriority();

} // namespace Engine
