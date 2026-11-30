#pragma once

#include "Engine/Platform/Window.h"
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#include <array>

namespace Swim::Platform
{

	struct Window::Impl
	{
		SDL_Window* Window = nullptr;
		bool ExternalWindow = false;
		bool CaptureMouse = true; // False: the window never moves, confines or captures the OS cursor.
		bool Activate = true;	  // False: showing or restoring the window never takes focus.
		bool ExternalParent = false;
		NativeWindowHandle Parent{};
		uint32_t ParentThreadId = 0;
		uint32_t ForegroundThreadId = 0;
		std::uintptr_t OriginalWindowProc = 0;
		// System cursors made on first use, and the shape last set (repeats skip the OS).
		std::array<SDL_Cursor*, static_cast<std::size_t>(CursorShape::Count)> Cursors{};
		CursorShape Shape = CursorShape::Arrow;
	};

	namespace Internal
	{

		// SDL window property: relative mouse mode requested by the application (kept
		// across focus changes, which release the mode itself).
		inline constexpr const char* RelativeMouseRequestedProperty = "Swim.RelativeMouseRequested";

		struct WindowAccess
		{
			static SDL_Window* GetSdlWindow(Window& window)
			{
				return window.impl ? window.impl->Window : nullptr;
			}
		};

	}

}
