#pragma once

#include "Engine/Platform/PlatformTypes.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{

	struct StartupFilmDesc
	{
		Swim::Platform::NativeWindowHandle Window;
		float Volume = 1.0f;		 // 0..1.
		// The window's size in pixels and in the desktop's units (Linux; Windows asks the window).
		int Width = 0;
		int Height = 0;
		int LogicalWidth = 0;
		int LogicalHeight = 0;
		std::string Font; // A TrueType file for the hint (Linux).
	};

	// The engine's film (Assets/Intro, made by SwimCinema) over the window while the engine loads.
	//
	// It plays from a thread and graphics device of its own, composed above whatever the window
	// shows, so it needs nothing of the engine and runs smoothly while the main thread is busy
	// creating devices. It is opened before there is a window (Open), so that it starts at once when
	// there is one (Show). The engine reports its progress:
	//
	//	 SetLoaded()  loading is over: the film may be skipped (a hint says so), and it ends by itself;
	//	 Skip()       fade to black (ignored until loaded);
	//	 IsOver()     black, or it could not play: the engine may start running;
	//	 Reveal()     the engine has drawn its first frames: fade the black away;
	//	 IsGone()     nothing is left on the window: destroy it.
	//
	// A film shorter than the loading holds on black with a quiet "Loading".
	class StartupFilm
	{

	  public:
		virtual ~StartupFilm() = default;

		// Plays on this window, from now on or as soon as it can. Once.
		virtual void Show(StartupFilmDesc desc) = 0;

		// Its pictures are on the screen, and it needs nothing more to be loaded. Any thread.
		virtual bool IsRunning() const = 0;

		// Until it is running, or cannot play (IsGone): at most a few seconds. The window's thread.
		virtual void WaitUntilRunning() const = 0;

		// It is not wanted after all. Returns at once; what it had begun ends by itself, or as it is
		// destroyed.
		virtual void Cancel() = 0;

		virtual void SetLoaded() = 0;

		virtual void Skip() = 0;

		virtual bool IsOver() const = 0;

		virtual void Reveal() = 0;

		virtual bool IsGone() const = 0;

		// The window changed size.
		virtual void SetSize(int width, int height, int logicalWidth, int logicalHeight) = 0;

		// An MP4 (H.264, AAC): a file, or all of its bytes. Loads the player and opens the film on a
		// thread of its own. Null where there is no player (macOS, or Linux built without FFmpeg).
		static std::unique_ptr<StartupFilm> Open(std::filesystem::path file, std::vector<std::byte> bytes = {});
	};

} // namespace Engine
