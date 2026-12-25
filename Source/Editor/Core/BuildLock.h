#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace SwimEditor
{

	// A running program: numbers are used again, so when it began belongs to it.
	struct ProcessMark
	{
		std::uint64_t Id = 0;
		std::uint64_t Started = 0; // In the system's own units.

		bool operator==(const ProcessMark&) const = default;
	};

	ProcessMark GetOwnProcess();

	// None: the system does not say, for example because the program is somebody else's.
	std::optional<bool> IsRunning(const ProcessMark& process);

	// Whoever builds in this tree makes a folder first and removes it after, so that builds do
	// not run over each other: the editor and scripts alike. The editor also writes beside it
	// ("<folder>.owner") which process it is and which folder it means. Where that process is
	// gone, the next build takes the lock over. A lock that does not say whose it is, is never
	// touched.
	class BuildLock
	{

	  public:

		explicit BuildLock(std::filesystem::path folder) : folder(std::move(folder)) {}

		~BuildLock() { Release(); }

		BuildLock(const BuildLock&) = delete;

		BuildLock& operator=(const BuildLock&) = delete;

		// Waits for it. `waiting` is told why, and again when that changes. False: cancelled.
		bool Take(const std::atomic<bool>& cancel, const std::function<void(const std::string&)>& waiting);

		// One attempt; `why` says what it waits for.
		bool TryTake(std::string& why);

		void Release();

		bool IsHeld() const { return held; }

		static std::filesystem::path GetOwnerFile(const std::filesystem::path& folder);

	  private:

		std::filesystem::path folder;
		bool held = false;

	};

} // namespace SwimEditor
