// Compiled into every game module and editor plugin (cmake/SwimGame.cmake) and nothing else: the
// module's side of the border in GameModule.h.
//
// The engine lives in the program that loads the module, which exports it as "SwimHost.exe". The
// import is delayed and bound here to the running program, whatever its file is called.
#include "Engine/Systems/Project/GameModule.h"

#include "SwimEngineId.h"

#include <cstddef>
#include <iostream>
#include <new>

#ifdef SWIM_EDITOR_PLUGIN

#include "SwimEditorId.h"

namespace SwimEditor
{

	class PluginHost;

}

extern "C" const char* SwimPluginName();
extern "C" void SwimPluginRegister(SwimEditor::PluginHost& editor);

#else

extern "C" const char* SwimGameName();
extern "C" void SwimGameRegister(Engine::TypeRegistry& types);

#endif

// The program's allocator: what one side allocates the other may free.
extern "C" void* SwimHostAllocate(std::size_t size, std::size_t alignment);
extern "C" void SwimHostFree(void* memory, std::size_t alignment);

#ifdef _WIN32

#include <windows.h>

#include <delayimp.h>

#define SWIM_MODULE_EXPORT extern "C" __declspec(dllexport)

namespace
{

	thread_local char missingFunction[512];

	FARPROC WINAPI BindToProgram(unsigned event, PDelayLoadInfo info)
	{
		if (event == dliNotePreLoadLibrary && lstrcmpiA(info->szDll, "SwimHost.exe") == 0)
		{
			return reinterpret_cast<FARPROC>(GetModuleHandleW(nullptr));
		}

		return nullptr;
	}

	FARPROC WINAPI NoteMissing(unsigned event, PDelayLoadInfo info)
	{
		if (event == dliFailGetProc)
		{
			lstrcpynA(missingFunction, info->dlp.fImportByName ? info->dlp.szProcName : "a function without a name",
				static_cast<int>(sizeof(missingFunction)));
		}

		return nullptr;
	}

} // namespace

extern "C" const PfnDliHook __pfnDliNotifyHook2 = BindToProgram;
extern "C" const PfnDliHook __pfnDliFailureHook2 = NoteMissing;

#else
#define SWIM_MODULE_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#define SWIM_TEXT_OF(value) #value
#define SWIM_TEXT(value) SWIM_TEXT_OF(value)

SWIM_MODULE_EXPORT const Engine::SwimModuleInfo* SwimModuleQuery()
{
	static const Engine::SwimModuleInfo info
	{
#ifdef SWIM_EDITOR_PLUGIN
		Engine::EditorPluginMagic, Engine::GameModuleVersion, SWIM_ENGINE_ID "-" SWIM_EDITOR_ID,
#else
		Engine::GameModuleMagic, Engine::GameModuleVersion, SWIM_ENGINE_ID,
#endif
#ifdef _MSC_VER
			"MSVC " SWIM_TEXT(_MSC_VER),
#else
			__VERSION__,
#endif
#ifdef SWIM_EDITOR_PLUGIN
			SwimPluginName()
#else
			SwimGameName()
#endif
	};
	return &info;
}

SWIM_MODULE_EXPORT const char* SwimModuleStart(const Engine::GameModuleHost* host)
{
#ifdef _WIN32
	// All functions now rather than each on its first call: one that is missing is an answer
	// here and would be a crash later.
	__try
	{
		if (FAILED(__HrLoadAllImportsForDll("SwimHost.exe")))
		{
			return missingFunction[0] ? missingFunction : "(unknown)";
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return missingFunction[0] ? missingFunction : "(unknown)";
	}
#endif

	// This runtime's streams write where the program's do (the editor's console).
	if (host->Out)
	{
		std::cout.rdbuf(host->Out);
	}

	if (host->Error)
	{
		std::cerr.rdbuf(host->Error);
		std::clog.rdbuf(host->Error);
	}

	return nullptr;
}

#ifdef SWIM_EDITOR_PLUGIN

SWIM_MODULE_EXPORT void SwimModuleRegister(SwimEditor::PluginHost* editor)
{
	SwimPluginRegister(*editor);
}

#else

SWIM_MODULE_EXPORT void SwimModuleRegister(Engine::TypeRegistry* types)
{
	SwimGameRegister(*types);
}

#endif

#ifdef _WIN32

namespace
{

	void* Allocate(std::size_t size, std::size_t alignment)
	{
		if (void* memory = SwimHostAllocate(size, alignment))
		{
			return memory;
		}

		throw std::bad_alloc();
	}

} // namespace

// clang-format off
void* operator new(std::size_t size) { return Allocate(size, 0); }
void* operator new[](std::size_t size) { return Allocate(size, 0); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return SwimHostAllocate(size, 0); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return SwimHostAllocate(size, 0); }
void* operator new(std::size_t size, std::align_val_t alignment) { return Allocate(size, static_cast<std::size_t>(alignment)); }
void* operator new[](std::size_t size, std::align_val_t alignment) { return Allocate(size, static_cast<std::size_t>(alignment)); }
void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept { return SwimHostAllocate(size, static_cast<std::size_t>(alignment)); }
void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept { return SwimHostAllocate(size, static_cast<std::size_t>(alignment)); }
void operator delete(void* memory) noexcept { SwimHostFree(memory, 0); }
void operator delete[](void* memory) noexcept { SwimHostFree(memory, 0); }
void operator delete(void* memory, std::size_t) noexcept { SwimHostFree(memory, 0); }
void operator delete[](void* memory, std::size_t) noexcept { SwimHostFree(memory, 0); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { SwimHostFree(memory, 0); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { SwimHostFree(memory, 0); }
void operator delete(void* memory, std::align_val_t alignment) noexcept { SwimHostFree(memory, static_cast<std::size_t>(alignment)); }
void operator delete[](void* memory, std::align_val_t alignment) noexcept { SwimHostFree(memory, static_cast<std::size_t>(alignment)); }
void operator delete(void* memory, std::size_t, std::align_val_t alignment) noexcept { SwimHostFree(memory, static_cast<std::size_t>(alignment)); }
void operator delete[](void* memory, std::size_t, std::align_val_t alignment) noexcept { SwimHostFree(memory, static_cast<std::size_t>(alignment)); }
void operator delete(void* memory, std::align_val_t alignment, const std::nothrow_t&) noexcept { SwimHostFree(memory, static_cast<std::size_t>(alignment)); }
void operator delete[](void* memory, std::align_val_t alignment, const std::nothrow_t&) noexcept { SwimHostFree(memory, static_cast<std::size_t>(alignment)); }
// clang-format on

#endif
