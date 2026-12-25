#pragma once

#include <filesystem>

#include "FileSystem.h"
#include "WindowSystem.h"
#include <memory>
#include <string>

namespace Swim::Platform
{

	struct PlatformDesc
	{
		bool Headless = false;
		std::string OrganizationName = "Swim Services";
		std::string ApplicationName = "Swim Engine";
		// Loose-asset root; empty = <executable directory>/Assets.
		std::filesystem::path AssetRoot;
		// User-data root; empty = the OS per-user folder (SDL_GetPrefPath).
		std::filesystem::path UserDataRoot;
		// Without gamepads until OpenGamepads: looking for them takes a good part of a second, and a
		// window need not wait for that.
		bool GamepadsLater = false;
	};

	class PlatformSystem
	{

	  public:

		PlatformSystem();

		~PlatformSystem();

		bool Initialize(const PlatformDesc& desc = {});

		// See PlatformDesc::GamepadsLater. Once; the thread of Initialize.
		void OpenGamepads();

		void Shutdown();

		bool IsInitialized() const { return initialized; }

		bool IsHeadless() const { return headless; }

		WindowSystem& GetWindowSystem();

		const WindowSystem& GetWindowSystem() const;

		FileSystem& GetFileSystem();

		const FileSystem& GetFileSystem() const;

		void PumpEvents(const WindowSystem::WindowEventHandler& windowHandler, const WindowSystem::InputEventHandler& inputHandler);

	  private:

		bool initialized = false;
		bool headless = false;
		std::unique_ptr<WindowSystem> windowSystem;
		std::unique_ptr<FileSystem> fileSystem;

	};

} // namespace Swim::Platform
