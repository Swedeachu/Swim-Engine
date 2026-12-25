#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/BuildLock.h"
#include "Engine/Platform/AtomicFile.h"

using namespace SwimEditor;

namespace
{

	void Replace(const std::filesystem::path& file, const std::string& from, const std::string& to)
	{
		std::string text = *Swim::Platform::ReadWholeTextFile(file);
		const std::size_t at = text.find(from);
		SWIM_REQUIRE(at != std::string::npos);
		SWIM_REQUIRE(Swim::Platform::WriteFileAtomic(file, text.replace(at, from.size(), to)));
	}

} // namespace

SWIM_TEST("Editor.BuildLock", "KnowsItsOwnProcess")
{
	const ProcessMark own = GetOwnProcess();
	SWIM_CHECK(own.Id != 0 && own.Started != 0);
	SWIM_CHECK(IsRunning(own) == std::optional(true));
	SWIM_CHECK(IsRunning({ own.Id, own.Started + 1 }) == std::optional(false)); // The number is somebody else's now.
}

SWIM_TEST("Editor.BuildLock", "OneAtATime")
{
	Swim::Tests::TemporaryFolder folder;
	const auto path = folder.Get() / "build.lock";
	const auto owner = BuildLock::GetOwnerFile(path);
	std::string why;
	BuildLock first(path);
	BuildLock second(path);
	SWIM_CHECK(first.TryTake(why));
	SWIM_CHECK(std::filesystem::is_directory(path) && std::filesystem::is_empty(path)); // A script's rmdir works on it.
	SWIM_CHECK(!second.TryTake(why) && !second.TryTake(why));
	SWIM_CHECK(why.find("process " + std::to_string(GetOwnProcess().Id)) != std::string::npos);
	second.Release(); // Never had it.
	SWIM_CHECK(std::filesystem::exists(path));
	first.Release();
	SWIM_CHECK(!std::filesystem::exists(path) && !std::filesystem::exists(owner));
	SWIM_CHECK(second.TryTake(why));
}

SWIM_TEST("Editor.BuildLock", "TakesOverOnlyFromAProcessThatIsGone")
{
	Swim::Tests::TemporaryFolder folder;
	const auto path = folder.Get() / "build.lock";
	const auto owner = BuildLock::GetOwnerFile(path);
	const std::string started = std::to_string(GetOwnProcess().Started);
	std::string why;
	BuildLock dead(path);
	SWIM_REQUIRE(dead.TryTake(why));
	Replace(owner, "\"" + started + "\"", "\"1234567\""); // The process that had this number then.
	BuildLock next(path);
	SWIM_CHECK(!next.TryTake(why)); // Clears it away...
	SWIM_CHECK(next.TryTake(why));	// ...and stands in line like everybody.
	SWIM_CHECK(next.IsHeld());
	SWIM_CHECK(Swim::Platform::ReadWholeTextFile(owner)->find(started) != std::string::npos);
}

SWIM_TEST("Editor.BuildLock", "NeverTouchesALockThatDoesNotSayWhose")
{
	Swim::Tests::TemporaryFolder folder;
	const auto path = folder.Get() / "build.lock";
	const auto owner = BuildLock::GetOwnerFile(path);
	const std::string started = std::to_string(GetOwnProcess().Started);
	std::string why;
	std::filesystem::create_directory(path); // A script's.
	BuildLock lock(path);

	const auto refuses = [&]
	{
		for (int i = 0; i < 3; ++i)
		{
			SWIM_CHECK(!lock.TryTake(why));
		}

		SWIM_CHECK(std::filesystem::exists(path));
		SWIM_CHECK(why.find("does not say whose") != std::string::npos);
	};
	refuses();
	Swim::Platform::WriteFileAtomic(owner, std::string("{ broken"));
	refuses();
	Swim::Platform::WriteFileAtomic(owner, std::string("{ \"Process\": \"4\" }"));
	refuses();

	// The owner of an earlier lock died after removing the folder; this one is a script's.
	std::filesystem::remove(path);
	std::filesystem::remove(owner);
	SWIM_REQUIRE(lock.TryTake(why));
	Replace(owner, "\"" + started + "\"", "\"1234567\"");
	std::filesystem::rename(path, folder.Get() / "old");
	std::filesystem::create_directory(path);
	BuildLock other(path);
	SWIM_CHECK(!other.TryTake(why) && !other.TryTake(why));
	SWIM_CHECK(why.find("does not say whose") != std::string::npos);
	SWIM_CHECK(std::filesystem::exists(path));
}
