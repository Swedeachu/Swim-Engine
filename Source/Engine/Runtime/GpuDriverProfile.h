#pragma once

#include <string>

namespace Engine
{

	// The graphics driver's per-application profile for the running executable, where the driver
	// has one the engine can write (NVIDIA, through NVAPI's driver settings; built only when the
	// NVAPI SDK is present, see cmake/NvapiDependencies.cmake). The profile asks for:
	// - maximum performance (the GPU stays at its highest power state instead of clocking down
	//   between frames), and
	// - the discrete GPU on hybrid-graphics laptops (the driver's own choice, which the
	//   SWIM_REQUEST_HIGH_PERFORMANCE_GPU exports also ask for).
	// The driver reads profiles when a process starts, so a change applies from the next launch.
	// Settings that already have these values are left alone and nothing is saved. Elsewhere
	// (other vendors, no NVAPI, no NVIDIA GPU) it does nothing.
	struct GpuDriverProfileResult
	{
		bool Available = false; // The vendor library loaded and found a GPU of its own.
		bool Changed = false;	// Settings differed (and were saved, unless a dry run).
		bool Saved = false;
		std::string Summary;	// One line for the log.
	};

	// dryRun: read and compare only; nothing is written.
	GpuDriverProfileResult ApplyGpuDriverProfile(bool dryRun);

} // namespace Engine
