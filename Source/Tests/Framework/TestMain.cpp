#include "Tests/Framework/TestRunner.h"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

// The single entry point for the whole Swim Engine test corpus. Suites register
// themselves before this runs; the runner owns selection, execution, reporting,
// and the process exit code.
int main(int argc, char** argv)
{
	// Engines the tests start keep their config, caches and saves in a folder of this run
	// (SWIM_USER_DATA, Engine/Platform/FileSystem), never in the real per-user profile.
#if defined(_WIN32)
	const auto process = _getpid();
#else
	const auto process = getpid();
#endif
	std::error_code error;
	const auto userData = std::filesystem::temp_directory_path(error) / "SwimTests" / ("UserData-" + std::to_string(process));
	std::filesystem::remove_all(userData, error);
	std::filesystem::create_directories(userData, error);
	const std::string userDataText = userData.string();
#if defined(_WIN32)
	_putenv_s("SWIM_USER_DATA", userDataText.c_str());
#else
	setenv("SWIM_USER_DATA", userDataText.c_str(), 1);
#endif

	const int result = Swim::Testing::RunTests(argc, argv);
	std::filesystem::remove_all(userData, error);
	return result;
}
