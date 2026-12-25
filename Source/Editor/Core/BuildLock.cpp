#include "Editor/Core/BuildLock.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Tooling/Json.h"

#include <chrono>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace SwimEditor
{

	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Json;

	namespace
	{

		// Which folder this is, whatever it is called: another one made later under the same name
		// is another. "" when it cannot be told.
		std::string IdentityOf(const std::filesystem::path& folder)
		{
#if defined(_WIN32)
			const HANDLE handle =
				CreateFileW(folder.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);

			if (handle == INVALID_HANDLE_VALUE)
			{
				return {};
			}

			BY_HANDLE_FILE_INFORMATION information{};
			const bool known = GetFileInformationByHandle(handle, &information) != 0;
			CloseHandle(handle);
			return known ? std::to_string(information.dwVolumeSerialNumber) + ":" + std::to_string(information.nFileIndexHigh) + ":" +
					std::to_string(information.nFileIndexLow)
						 : std::string();
#else
			struct stat information{};
			return stat(folder.c_str(), &information) == 0 ? std::to_string(information.st_dev) + ":" + std::to_string(information.st_ino) + ":" +
					std::to_string(information.st_ctime)
														   : std::string();
#endif
		}

		struct Owner
		{
			ProcessMark Process;
			std::string Folder; // IdentityOf.
			std::string Program;
		};

		std::optional<Owner> ReadOwner(const std::filesystem::path& file)
		{
			const auto text = Swim::Platform::ReadWholeTextFile(file);
			const auto json = text ? Json::TryParse(*text) : std::nullopt;

			if (!json || !json->IsObject())
			{
				return std::nullopt;
			}

			Owner owner;

			try
			{
				// Text: the start time has more digits than a number of JSON holds.
				owner.Process = { std::stoull((*json)["Process"].AsString()), std::stoull((*json)["Started"].AsString()) };
			}
			catch (const std::exception&)
			{
				return std::nullopt;
			}

			owner.Folder = (*json)["Folder"].AsString();
			owner.Program = (*json)["Program"].AsString();
			return owner.Process.Id != 0 && owner.Process.Started != 0 && !owner.Folder.empty() ? std::optional(owner) : std::nullopt;
		}

#if !defined(_WIN32)

		std::uint64_t StartOf(std::uint64_t id)
		{
			std::ifstream file("/proc/" + std::to_string(id) + "/stat");
			std::string text((std::istreambuf_iterator<char>(file)), {});
			const std::size_t name = text.rfind(')'); // It may hold anything.

			if (name == std::string::npos)
			{
				return 0;
			}

			std::istringstream words(text.substr(name + 1));
			std::string word;

			for (int i = 3; i <= 22 && words >> word; ++i)
			{
				if (i == 3 && word == "Z")
				{
					return 0; // It has ended and only waits to be counted.
				}
			}

			return word.empty() ? 0 : std::strtoull(word.c_str(), nullptr, 10);
		}

#endif

	} // namespace

	ProcessMark GetOwnProcess()
	{
#if defined(_WIN32)
		FILETIME created{};
		FILETIME other{};
		GetProcessTimes(GetCurrentProcess(), &created, &other, &other, &other);
		return { GetCurrentProcessId(), (static_cast<std::uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime };
#else
		const auto id = static_cast<std::uint64_t>(getpid());
		return { id, StartOf(id) };
#endif
	}

	std::optional<bool> IsRunning(const ProcessMark& process)
	{
#if defined(_WIN32)
		const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, static_cast<DWORD>(process.Id));

		if (!handle)
		{
			return GetLastError() == ERROR_INVALID_PARAMETER ? std::optional(false) : std::nullopt;
		}

		FILETIME created{};
		FILETIME other{};
		const bool known = GetProcessTimes(handle, &created, &other, &other, &other) != 0;
		const bool ended = WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
		CloseHandle(handle);

		if (ended)
		{
			return false;
		}

		const std::uint64_t started = (static_cast<std::uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
		return known ? std::optional(started == process.Started) : std::nullopt;
#else
		std::error_code code;

		if (!std::filesystem::exists("/proc/self/stat", code))
		{
			return std::nullopt;
		}

		return StartOf(process.Id) == process.Started;
#endif
	}

	std::filesystem::path BuildLock::GetOwnerFile(const std::filesystem::path& folder)
	{
		auto file = folder;
		file += ".owner";
		return file;
	}

	bool BuildLock::TryTake(std::string& why)
	{
		std::error_code code;
		const auto file = GetOwnerFile(folder);

		if (std::filesystem::create_directory(folder, code))
		{
			held = true;
			Json json = Json::MakeObject();
			const ProcessMark own = GetOwnProcess();
			json["Process"] = Json(std::to_string(own.Id));
			json["Started"] = Json(std::to_string(own.Started));
			json["Folder"] = Json(IdentityOf(folder));
			json["Program"] = Json("Swim Editor");
			Swim::Platform::WriteFileAtomic(file, json.Dump(2) + "\n"); // Without it the lock still holds.
			return true;
		}

		if (code)
		{
			why = "Waiting: the build lock " + PathToUtf8(folder) + " cannot be made (" + code.message() + ")";
			return false;
		}

		const std::string identity = IdentityOf(folder);
		const auto owner = ReadOwner(file);

		// A file that is left from an earlier lock says nothing about this one.
		if (!owner || identity.empty() || owner->Folder != identity)
		{
			why = "Waiting for another build. " + PathToUtf8(folder) + " does not say whose it is; if nothing is building, delete it";
			return false;
		}

		const auto running = IsRunning(owner->Process);

		if (!running || *running)
		{
			why = "Waiting for another build (" + owner->Program + ", process " + std::to_string(owner->Process.Id) + ")";
			return false;
		}

		// It is gone. Of several that see this at once, one gets hold of its file; and only if it
		// is still the file that was read is the folder removed.
		auto claimed = file;
		claimed += "." + std::to_string(GetOwnProcess().Id);
		std::filesystem::rename(file, claimed, code);

		if (code)
		{
			return false;
		}

		const auto again = ReadOwner(claimed);

		if (again && again->Process == owner->Process && again->Folder == identity && IdentityOf(folder) == identity)
		{
			std::filesystem::remove(folder, code); // Only when empty, as it was made.
			std::filesystem::remove(claimed, code);
			why = "Taking over the lock of a build that ended without removing it";
		}
		else
		{
			std::filesystem::rename(claimed, file, code);
		}

		return false; // The next attempt makes it, unless somebody else is first.
	}

	bool BuildLock::Take(const std::atomic<bool>& cancel, const std::function<void(const std::string&)>& waiting)
	{
		std::string told;

		for (std::string why; !TryTake(why);)
		{
			if (cancel.load(std::memory_order_acquire))
			{
				return false;
			}

			if (why != told)
			{
				told = why;
				waiting(why);
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(300));
		}

		return true;
	}

	void BuildLock::Release()
	{
		if (held)
		{
			std::error_code code;
			std::filesystem::remove(GetOwnerFile(folder), code);
			std::filesystem::remove(folder, code); // Only when empty, as it was made.
			held = false;
		}
	}

} // namespace SwimEditor
