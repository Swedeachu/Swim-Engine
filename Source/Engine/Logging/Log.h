#pragma once

#include <filesystem>
#include <string_view>

namespace Engine::Logging
{

	// The log file goes to <executable dir>/Logs when that is writable, else <temp>/SwimEngine/Logs.
	bool Initialize();
	// Moves the log file to another folder (later lines only; the engine passes
	// <user data>/Logs when --user-data is given). False when it cannot be written there.
	bool SetDirectory(const std::filesystem::path& directory);
	void Flush();
	void Shutdown();
	const std::filesystem::path& GetLogFilePath();

	enum class Level
	{
		Debug,
		Info,
		Warning,
		Error,
	};

	// Detail level for debug lines (0 = none). It starts from the SWIM_DEBUG_LOG_LEVEL
	// environment variable; asking whether a level is shown costs one relaxed atomic load.
	void SetDebugLevel(int level) noexcept;
	int GetDebugLevel() noexcept;

	// One line into the engine log at its level. Before Initialize (or after Shutdown),
	// warnings and errors go to stderr and the rest is dropped.
	void Write(Level level, std::string_view text) noexcept;

	// Like Write, but returns at once: the text is queued and a background thread writes
	// it, so long multi-line dumps cost the calling thread only the hand-off. The thread
	// starts on first use; Shutdown writes what is still queued. The queue keeps the newest
	// 64 entries.
	void WriteDeferred(Level level, std::string text) noexcept;
}
