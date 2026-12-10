#pragma once

// Asks hybrid-graphics laptop drivers to run the process on the discrete GPU.
//
// The NVIDIA (Optimus) and AMD (PowerXpress) drivers look for these two exported variables in
// the *executable* when it starts. Exports from a static library are dropped by the linker when
// nothing references them, so the engine cannot define them for you: put
//
//     SWIM_REQUEST_HIGH_PERFORMANCE_GPU()
//
// once, at file scope, in one .cpp of the executable (for example next to main). Define them
// only once per executable: an application that already exports these names must not add it.
// The engine's own adapter choice (RenderDeviceDesc::Adapter "auto") already prefers a discrete
// GPU; this makes the driver agree, so presents and driver profiles follow the same GPU.
#ifdef _WIN32
#define SWIM_REQUEST_HIGH_PERFORMANCE_GPU()                                                                                                \
	extern "C"                                                                                                                             \
	{                                                                                                                                      \
		__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;                                                              \
		__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;                                                                \
	}
#else
#define SWIM_REQUEST_HIGH_PERFORMANCE_GPU()
#endif
