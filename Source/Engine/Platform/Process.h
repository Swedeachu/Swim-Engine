#pragma once

#include <atomic>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Swim::Platform
{

	struct ProcessResult
	{
		bool Started = false;
		int ExitCode = -1;
		std::string Output; // Standard output and standard error, interleaved.
		std::string Error;	// Why the process could not start.
		bool Cancelled = false;
	};

	struct ProcessOptions
	{
		// Added to this process's environment, or in place of what it has there.
		std::vector<std::pair<std::string, std::string>> Environment;
		// Every line as it comes, without its end; Output then stays empty. Called on the
		// thread that waits.
		std::function<void(std::string_view line)> OnLine;
		// Becomes true: the program is ended, with (on Windows) all it started.
		const std::atomic<bool>* Cancel = nullptr;
	};

	// Runs a program (arguments[0], a path) to completion without a console window and
	// returns its exit code and output. Blocks the calling thread; any thread.
	ProcessResult RunProcess(std::span<const std::string> arguments);

	ProcessResult RunProcess(std::span<const std::string> arguments, const ProcessOptions& options);

	// Starts a program that goes on by itself, also after this one ends.
	bool StartProcess(std::span<const std::string> arguments, std::string* error = nullptr);

	// Opens a file or folder with the program the system has for it.
	bool OpenWithSystem(const std::string& path, std::string* error = nullptr);

	std::string ReadEnvironment(const char* name); // "" when it is not set.

} // namespace Swim::Platform
