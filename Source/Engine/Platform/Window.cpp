#include "Window.h"
#include "Internal/WindowInternal.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_properties.h>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>

#if defined(_WIN32)
	#include "Internal/WindowsApi.h"
#endif

namespace Swim::Platform
{


	namespace
	{

		NativeWindowHandle QueryNativeHandle(SDL_Window* window)
		{
			NativeWindowHandle handle{};

			if (!window)
			{
				return handle;
			}

			const SDL_PropertiesID properties = SDL_GetWindowProperties(window);

		#if defined(_WIN32)
			handle.Type = NativeWindowType::Win32;
			handle.Window = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
		#elif defined(__APPLE__)
			handle.Type = NativeWindowType::Cocoa;
			handle.Window = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
		#elif defined(__linux__)
			void* waylandSurface = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);

			if (waylandSurface)
			{
				handle.Type = NativeWindowType::Wayland;
				handle.Window = waylandSurface;
				handle.Display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
			}
			else
			{
				handle.Type = NativeWindowType::X11;
				handle.Window = reinterpret_cast<void*>(static_cast<std::uintptr_t>(
					SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0)
				));
				handle.Display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
			}

		#endif

			if (!handle.Window)
			{
				handle = {};
			}

			return handle;
		}


	}

	Window::Window(std::unique_ptr<Impl> impl) : impl(std::move(impl)) {}
	Window::Window(Window&&) noexcept = default;
	Window& Window::operator=(Window&&) noexcept = default;

	Window::~Window()
	{
		if (!impl)
		{
			return;
		}

		// The cursor is global: hand the default back before destroying ours.
		if (SDL_GetCursor() != SDL_GetDefaultCursor())
		{
			SDL_SetCursor(SDL_GetDefaultCursor());
		}

		for (SDL_Cursor*& cursor : impl->Cursors)
		{
			if (cursor)
			{
				SDL_DestroyCursor(cursor);
				cursor = nullptr;
			}
		}

		for (auto& [key, cursor] : impl->Images)
		{
			SDL_DestroyCursor(cursor);
		}

		impl->Images.clear();

#if defined(_WIN32)

		if (impl->ExternalParent)
		{
			const NativeWindowHandle native = QueryNativeHandle(impl->Window);
			HWND hwnd = static_cast<HWND>(native.Window);

			if (hwnd && impl->OriginalWindowProc != 0)
			{
				RemovePropW(hwnd, L"SwimEngine.EmbeddedOriginalWindowProc");
				SetWindowLongPtrW(hwnd, GWLP_WNDPROC, static_cast<LONG_PTR>(impl->OriginalWindowProc));
			}

			const DWORD currentThreadId = GetCurrentThreadId();

			if (impl->ForegroundThreadId != 0)
			{
				AttachThreadInput(currentThreadId, impl->ForegroundThreadId, FALSE);
			}

			if (impl->ParentThreadId != 0)
			{
				AttachThreadInput(currentThreadId, impl->ParentThreadId, FALSE);
			}
		}

	#endif

		if (impl->Window)
		{
			SDL_DestroyWindow(impl->Window);
			impl->Window = nullptr;
		}
	}

	WindowId Window::GetId() const
	{
		return impl && impl->Window ? static_cast<WindowId>(SDL_GetWindowID(impl->Window)) : 0;
	}

	Extent2D Window::GetLogicalSize() const
	{
		Extent2D size{};

		if (!impl || !impl->Window)
		{
			return size;
		}

		int width = 0;
		int height = 0;

		if (SDL_GetWindowSize(impl->Window, &width, &height))
		{
			size.Width = static_cast<uint32_t>(std::max(width, 0));
			size.Height = static_cast<uint32_t>(std::max(height, 0));
		}

		return size;
	}

	Extent2D Window::GetPixelSize() const
	{
		Extent2D size{};

		if (!impl || !impl->Window)
		{
			return size;
		}

		int width = 0;
		int height = 0;

		if (SDL_GetWindowSizeInPixels(impl->Window, &width, &height))
		{
			size.Width = static_cast<uint32_t>(std::max(width, 0));
			size.Height = static_cast<uint32_t>(std::max(height, 0));
		}

		return size;
	}

	float Window::GetDpiScale() const
	{
		return impl && impl->Window ? SDL_GetWindowDisplayScale(impl->Window) : 1.0f;
	}

	bool Window::IsFocused() const
	{
		return impl && impl->Window && (SDL_GetWindowFlags(impl->Window) & SDL_WINDOW_INPUT_FOCUS) != 0;
	}

	bool Window::IsMinimized() const
	{
		return impl && impl->Window && (SDL_GetWindowFlags(impl->Window) & SDL_WINDOW_MINIMIZED) != 0;
	}

	bool Window::IsExternal() const
	{
		return impl && (impl->ExternalWindow || impl->ExternalParent);
	}

	NativeWindowHandle Window::GetNativeHandle() const
	{
		return impl ? QueryNativeHandle(impl->Window) : NativeWindowHandle{};
	}

	void Window::SetTitle(const std::string& title)
	{
		if (impl && impl->Window)
		{
			SDL_SetWindowTitle(impl->Window, title.c_str());
		}
	}

	void Window::SetSize(Extent2D size)
	{
		if (impl && impl->Window && size.Width > 0 && size.Height > 0)
		{
			SDL_SetWindowSize(impl->Window, static_cast<int>(size.Width), static_cast<int>(size.Height));
		}
	}

	void Window::SyncExternalParentSize()
	{
		if (!impl || !impl->Window || !impl->ExternalParent || !impl->Parent.IsValid())
		{
			return;
		}

	#if defined(_WIN32)

		if (impl->Parent.Type == NativeWindowType::Win32)
		{
			const NativeWindowHandle native = QueryNativeHandle(impl->Window);
			HWND hwnd = static_cast<HWND>(native.Window);
			HWND parentHwnd = static_cast<HWND>(impl->Parent.Window);
			RECT rect{};

			if (hwnd && parentHwnd && GetClientRect(parentHwnd, &rect))
			{
				const int width = std::max(1L, rect.right - rect.left);
				const int height = std::max(1L, rect.bottom - rect.top);
				SetWindowPos(hwnd, nullptr, 0, 0, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
			}
		}

	#endif
	}

	void Window::Show()
	{
		if (impl && impl->Window)
		{
			// The hints are global and read when the window is shown: apply this window's own choice.
			SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, impl->Activate ? "1" : "0");
			SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, impl->Activate ? "1" : "0");
			SDL_ShowWindow(impl->Window);
		}
	}

	bool Window::Minimize()
	{
		return impl && impl->Window && SDL_MinimizeWindow(impl->Window);
	}

	bool Window::Restore()
	{
		if (!impl || !impl->Window)
		{
			return false;
		}

	#if defined(_WIN32)
		// SDL restores with SW_RESTORE, which activates the window.
		if (!impl->Activate && (SDL_GetWindowFlags(impl->Window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED)) != 0)
		{
			if (HWND hwnd = static_cast<HWND>(QueryNativeHandle(impl->Window).Window))
			{
				ShowWindow(hwnd, SW_SHOWNOACTIVATE);
				return true;
			}
		}
	#endif

		return SDL_RestoreWindow(impl->Window);
	}

	bool Window::SetMode(WindowMode mode, const DisplayModeDesc* fullscreenMode)
	{
		if (!impl || !impl->Window || IsExternal())
		{
			return false;
		}

		SDL_Window* window = impl->Window;

		if (mode == WindowMode::Windowed)
		{
			SDL_SetWindowFullscreen(window, false);
			return true;
		}

		if (mode == WindowMode::ExclusiveFullscreen)
		{
			SDL_DisplayID display = SDL_GetDisplayForWindow(window);
			display = display ? display : SDL_GetPrimaryDisplay();
			SDL_DisplayMode closest{};
			const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
			const bool wantsDesktop = !fullscreenMode || fullscreenMode->Width == 0 || fullscreenMode->Height == 0;
			const int width = wantsDesktop ? (desktop ? desktop->w : 0) : static_cast<int>(fullscreenMode->Width);
			const int height = wantsDesktop ? (desktop ? desktop->h : 0) : static_cast<int>(fullscreenMode->Height);
			const float refresh = wantsDesktop ? (desktop ? desktop->refresh_rate : 0.0f) : fullscreenMode->RefreshRate;

			if (width > 0 && height > 0 && SDL_GetClosestFullscreenDisplayMode(display, width, height, refresh, true, &closest) &&
				SDL_SetWindowFullscreenMode(window, &closest) && SDL_SetWindowFullscreen(window, true))
			{
				return true;
			}

			std::cerr << "[Platform] Exclusive fullscreen is unavailable (" << SDL_GetError() << "); using borderless.\n";
		}

		SDL_SetWindowFullscreenMode(window, nullptr);
		const bool ok = SDL_SetWindowFullscreen(window, true);
		return ok && mode == WindowMode::Borderless;
	}

	WindowMode Window::GetMode() const
	{
		if (!impl || !impl->Window || (SDL_GetWindowFlags(impl->Window) & SDL_WINDOW_FULLSCREEN) == 0)
		{
			return WindowMode::Windowed;
		}

		return SDL_GetWindowFullscreenMode(impl->Window) ? WindowMode::ExclusiveFullscreen : WindowMode::Borderless;
	}

	uint32_t Window::GetDisplay() const
	{
		return impl && impl->Window ? static_cast<uint32_t>(SDL_GetDisplayForWindow(impl->Window)) : 0;
	}

	bool Window::MoveToDisplay(uint32_t displayId)
	{
		if (!impl || !impl->Window || IsExternal())
		{
			return false;
		}

		const SDL_DisplayID display = displayId ? static_cast<SDL_DisplayID>(displayId) : SDL_GetPrimaryDisplay();

		if (display == SDL_GetDisplayForWindow(impl->Window))
		{
			return true;
		}

		const WindowMode mode = GetMode();

		if (mode != WindowMode::Windowed)
		{
			SDL_SetWindowFullscreen(impl->Window, false);
		}

		const bool moved = SDL_SetWindowPosition(impl->Window, static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display)),
			static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display)));
		SDL_SyncWindow(impl->Window);

		if (mode != WindowMode::Windowed)
		{
			SetMode(mode);
		}

		return moved;
	}

	namespace
	{

		// Shows cursor unless it already is the OS pointer. Compared with SDL's current cursor
		// rather than a cached request, so a cursor changed elsewhere is never kept stale.
		bool ShowCursor(SDL_Cursor* cursor)
		{
			return cursor && (SDL_GetCursor() == cursor || SDL_SetCursor(cursor));
		}

	} // namespace

	void Window::SetCursorShape(CursorShape shape)
	{
		if (!impl || !impl->Window || shape >= CursorShape::Count)
		{
			return;
		}

		static constexpr std::array<SDL_SystemCursor, static_cast<std::size_t>(CursorShape::Count)> System{ SDL_SYSTEM_CURSOR_DEFAULT,
			SDL_SYSTEM_CURSOR_TEXT, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_MOVE, SDL_SYSTEM_CURSOR_EW_RESIZE,
			SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_CROSSHAIR, SDL_SYSTEM_CURSOR_NOT_ALLOWED };
		SDL_Cursor*& cursor = impl->Cursors[static_cast<std::size_t>(shape)];

		if (!cursor)
		{
			cursor = SDL_CreateSystemCursor(System[static_cast<std::size_t>(shape)]);
		}

		// SDL answers the platform's set-cursor requests with the cursor set here.
		if (ShowCursor(cursor))
		{
			impl->Shape = shape;
			impl->ImageKey = 0;
		}
	}

	CursorShape Window::GetCursorShape() const
	{
		return impl ? impl->Shape : CursorShape::Arrow;
	}

	bool Window::SetCursorImage(const uint8_t* rgba, uint32_t width, uint32_t height, int32_t hotX, int32_t hotY)
	{
		if (!impl || !impl->Window || !rgba || width == 0 || height == 0 || width > CursorImage::MaxSize || height > CursorImage::MaxSize ||
			hotX < 0 || hotY < 0 || static_cast<uint32_t>(hotX) >= width || static_cast<uint32_t>(hotY) >= height)
		{
			return false;
		}

		// FNV-1a over the size, hot spot and pixels (at most 256 KiB, usually 4 KiB).
		const std::size_t bytes = static_cast<std::size_t>(width) * height * 4;
		std::uint64_t key = 14695981039346656037ull;
		const auto mix = [&key](uint8_t byte)
		{
			key = (key ^ byte) * 1099511628211ull;
		};

		for (const uint32_t v : { width, height, static_cast<uint32_t>(hotX), static_cast<uint32_t>(hotY) })
		{
			for (int shift = 0; shift < 32; shift += 8)
			{
				mix(static_cast<uint8_t>(v >> shift));
			}
		}

		for (std::size_t i = 0; i < bytes; ++i)
		{
			mix(rgba[i]);
		}

		key = key ? key : 1; // Zero means no image.
		auto found = impl->Images.find(key);

		if (found == impl->Images.end())
		{
			// Keep the cache bounded: an app animating a cursor through many images drops the
			// ones not on screen.
			constexpr std::size_t MaxImages = 64;

			if (impl->Images.size() >= MaxImages)
			{
				for (auto it = impl->Images.begin(); it != impl->Images.end();)
				{
					if (it->first != impl->ImageKey)
					{
						SDL_DestroyCursor(it->second);
						it = impl->Images.erase(it);
					}
					else
					{
						++it;
					}
				}
			}

			SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
				const_cast<uint8_t*>(rgba), static_cast<int>(width * 4));
			SDL_Cursor* cursor = surface ? SDL_CreateColorCursor(surface, hotX, hotY) : nullptr;
			SDL_DestroySurface(surface);

			if (!cursor)
			{
				return false;
			}

			found = impl->Images.emplace(key, cursor).first;
		}

		if (!ShowCursor(found->second))
		{
			return false;
		}

		impl->ImageKey = key;
		return true;
	}

	bool Window::SetCursorImage(const CursorImage& image)
	{
		const std::size_t needed = static_cast<std::size_t>(image.Width) * image.Height * 4;
		return needed > 0 && image.Rgba.size() >= needed &&
			SetCursorImage(image.Rgba.data(), image.Width, image.Height, image.HotX, image.HotY);
	}

	bool Window::HasCursorImage() const
	{
		return impl && impl->ImageKey != 0;
	}

	void Window::SetCursorVisible(bool visible)
	{
		if (visible)
		{
			SDL_ShowCursor();
		}
		else
		{
			SDL_HideCursor();
		}
	}

	void Window::SetCursorConfined(bool confined)
	{
		if (impl && impl->Window && (impl->CaptureMouse || !confined))
		{
			SDL_SetWindowMouseGrab(impl->Window, confined);
		}
	}

	bool Window::SetRelativeMouseMode(bool enabled)
	{
		if (!impl || !impl->Window || (enabled && !impl->CaptureMouse))
		{
			return false;
		}

		SDL_SetBooleanProperty(SDL_GetWindowProperties(impl->Window), Internal::RelativeMouseRequestedProperty, enabled);

		// Applied now only while focused; WindowSystem re-applies it on focus changes.
		if (enabled && !IsFocused())
		{
			return true;
		}

		return SDL_SetWindowRelativeMouseMode(impl->Window, enabled);
	}

	bool Window::GetMousePosition(float& x, float& y) const
	{
		if (!impl || !impl->Window || SDL_GetMouseFocus() != impl->Window)
		{
			return false;
		}

		SDL_GetMouseState(&x, &y);
		return true;
	}

	void Window::WarpMouse(float x, float y)
	{
		if (impl && impl->Window && impl->CaptureMouse && !SDL_GetWindowRelativeMouseMode(impl->Window))
		{
			SDL_WarpMouseInWindow(impl->Window, x, y);
		}
	}

	bool Window::IsRelativeMouseModeRequested() const
	{
		return impl && impl->Window &&
			SDL_GetBooleanProperty(SDL_GetWindowProperties(impl->Window), Internal::RelativeMouseRequestedProperty, false);
	}

}
