#include "Host/ModuleHost.h"

#include "Engine/Platform/FileSystem.h"
#include "Engine/Platform/AtomicFile.h"
#include "SwimEngineId.h"

#include <chrono>
#include <iostream>
#include <new>
#include <ostream>
#include <streambuf>
#include <system_error>

// Modules allocate with these (Source/Sdk/ModuleEntry.cpp).
extern "C" void* SwimHostAllocate(std::size_t size, std::size_t alignment)
{
	return alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__ ? ::operator new(size, static_cast<std::align_val_t>(alignment), std::nothrow)
														: ::operator new(size, std::nothrow);
}

extern "C" void SwimHostFree(void* memory, std::size_t alignment)
{
	if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
	{
		::operator delete(memory, static_cast<std::align_val_t>(alignment));
	}
	else
	{
		::operator delete(memory);
	}
}

namespace
{

	// What a module's streams write to: wherever the program's go at that moment. The console, for
	// one, catches them while it runs a command.
	class ForwardingBuffer final : public std::streambuf
	{

	  public:

		explicit ForwardingBuffer(std::ostream& target) : target(target) {}

	  protected:

		int_type overflow(int_type c) override { return c == traits_type::eof() ? traits_type::not_eof(c) : target.rdbuf()->sputc(static_cast<char>(c)); }

		std::streamsize xsputn(const char* text, std::streamsize count) override { return target.rdbuf()->sputn(text, count); }

		int sync() override { return target.rdbuf()->pubsync(); }

	  private:

		std::ostream& target;

	};

} // namespace

namespace SwimHost
{

	using Swim::Platform::PathToUtf8;

	const char* GetEngineId()
	{
		return SWIM_ENGINE_ID;
	}

	Swim::Platform::DynamicLibrary* LoadModule(const std::filesystem::path& file, const std::filesystem::path& copies,
		const std::function<std::string(const Engine::SwimModuleInfo*)>& check, std::string& error)
	{
		static int loads = 0;
		std::filesystem::path loaded = file;
		std::error_code code;

		if (!std::filesystem::is_regular_file(file, code))
		{
			error = PathToUtf8(file) + " does not exist.";
			return nullptr;
		}

		if (!copies.empty())
		{
			// A folder for each, so that the module keeps its name and debuggers find the symbols beside it.
			const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
			const auto folder = copies / (std::to_string(stamp) + "-" + std::to_string(++loads));
			std::filesystem::create_directories(folder, code);
			loaded = folder / file.filename();

			if (!std::filesystem::copy_file(file, loaded, code))
			{
				error = "It could not be copied to " + PathToUtf8(folder) + ": " + code.message() + ".";
				return nullptr;
			}

			auto symbols = file;
			symbols.replace_extension(".pdb");
			std::filesystem::copy_file(symbols, folder / symbols.filename(), code); // Only for debuggers.
		}

		auto library = std::make_unique<Swim::Platform::DynamicLibrary>();

		if (!library->Open(loaded))
		{
			error = "It could not be loaded: " + library->GetLastError();
			return nullptr;
		}

		const auto query = reinterpret_cast<Engine::GameModuleQuery>(library->GetFunction("SwimModuleQuery"));
		error = check(query ? query() : nullptr);

		if (!error.empty())
		{
			return nullptr; // Nothing of it ran: it can go again.
		}

		const auto start = reinterpret_cast<Engine::GameModuleStart>(library->GetFunction("SwimModuleStart"));
		// Never destroyed: modules stay loaded to the very end.
		static auto* const out = new ForwardingBuffer(std::cout);
		static auto* const problems = new ForwardingBuffer(std::cerr);
		const Engine::GameModuleHost host{ out, problems };
		const char* missing = start && library->GetFunction("SwimModuleRegister") ? start(&host) : "SwimModuleStart";

		if (missing)
		{
			error = "It needs a function this program does not have: " + std::string(missing) + ". The engine's sources are newer than this program: build that first.";
			return nullptr;
		}

		return library.release();
	}

	bool GameModuleLoader::Load(const std::filesystem::path& file, const std::string& game, const std::filesystem::path& copies, std::string& error)
	{
		const auto* library = LoadModule(
			file, copies,
			[&](const Engine::SwimModuleInfo* info)
			{
				return CheckModule(info, game, GetEngineId());
			},
			error);

		if (!library)
		{
			return false;
		}

		registerTypes = reinterpret_cast<Engine::GameModuleRegister>(library->GetFunction("SwimModuleRegister"));
		return true;
	}

	void GameModuleLoader::Register(Engine::TypeRegistry& types, const std::string& game) const
	{
		types.SetModule(game);

		try
		{
			registerTypes(&types);
		}
		catch (...)
		{
			types.SetModule("");
			types.RemoveModule(game);
			throw;
		}

		types.SetModule("");
	}

	void RemoveOldCopies(const std::filesystem::path& copies)
	{
		std::error_code code;

		for (const auto& entry : std::filesystem::directory_iterator(copies, code))
		{
			std::error_code busy; // Another editor may have it open.
			std::filesystem::remove_all(entry.path(), busy);
		}
	}

} // namespace SwimHost
