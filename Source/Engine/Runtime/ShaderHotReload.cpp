#include "Engine/Runtime/ShaderHotReload.h"

#include "Engine/Platform/Thread.h"
#include "Engine/Runtime/ShaderCompile.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine
{

	namespace
	{

		namespace fs = std::filesystem;

		std::vector<std::string> Split(std::string_view text, char separator)
		{
			std::vector<std::string> parts;
			std::size_t start = 0;

			while (start <= text.size())
			{
				const auto end = std::min(text.find(separator, start), text.size());
				parts.emplace_back(text.substr(start, end - start));
				start = end + 1;
			}

			return parts;
		}

	} // namespace

	struct ShaderHotReload::Impl
	{
		struct Program : ShaderCompileJob
		{
			std::vector<fs::file_time_type> Times;
		};

		struct Result
		{
			std::string Name;
			bool Compiled = false;
			fs::path Bytecode;
			fs::path Reflection;
			std::string Log;
		};

		ShaderHotReloadDesc desc;
		Swim::Commands::CommandRegistry& commands;
		FrameRenderer& renderer;
		Swim::Commands::ConsoleVariable* watch = nullptr;
		Swim::Commands::ConsoleVariable::SubscriptionId watchSubscription{};
		std::vector<Program> programs; // The worker's once it runs.
		std::vector<std::string> names; // Under the mutex, as what is below it.
		std::optional<std::vector<Program>> fresh; // The game's, for the worker to take.
		std::size_t engineCount = 0;			   // The first of both are the engine's.
		std::mutex mutex;
		std::condition_variable wake;
		bool stop = false;
		std::vector<std::string> requests;
		std::vector<Result> results;
		std::atomic<bool> watching{ true };
		std::thread worker;

		Impl(ShaderHotReloadDesc descValue, Swim::Commands::CommandRegistry& commandsValue, FrameRenderer& rendererValue)
			: desc(std::move(descValue)), commands(commandsValue), renderer(rendererValue)
		{
		}

		static std::vector<Program> ReadManifest(const fs::path& manifest)
		{
			std::vector<Program> programs;
			std::ifstream file(manifest, std::ios::binary);
			std::string line;

			while (file && std::getline(file, line))
			{
				if (!line.empty() && line.back() == '\r')
				{
					line.pop_back();
				}

				const auto fields = Split(line, '\t');

				if (fields.size() < 6 || fields[0].empty())
				{
					continue;
				}

				Program program;
				program.Name = fields[0];
				program.Source = fs::path(fields[1]);
				program.Entry = fields[2];

				for (auto& include : Split(fields[3], '|'))
				{
					if (!include.empty())
					{
						program.Includes.push_back(std::move(include));
					}
				}

				for (auto& define : Split(fields[4], '|'))
				{
					if (!define.empty())
					{
						program.Defines.push_back(std::move(define));
					}
				}

				program.Files = ReadShaderDepfile(fs::path(fields[5]));

				if (std::find(program.Files.begin(), program.Files.end(), program.Source) == program.Files.end())
				{
					program.Files.insert(program.Files.begin(), program.Source);
				}

				programs.push_back(std::move(program));
			}

			return programs;
		}

		static void Snapshot(Program& program)
		{
			program.Times.clear();

			for (const auto& file : program.Files)
			{
				std::error_code error;
				const auto time = fs::last_write_time(file, error);
				program.Times.push_back(error ? fs::file_time_type::min() : time);
			}
		}

		// stamps: this poll's write times, so a file shared by many programs (an include) is
		// read once per poll.
		static bool Changed(const Program& program, std::unordered_map<fs::path::string_type, fs::file_time_type>& stamps)
		{
			for (std::size_t i = 0; i < program.Files.size(); ++i)
			{
				auto [found, added] = stamps.try_emplace(program.Files[i].native());

				if (added)
				{
					std::error_code error;
					const auto time = fs::last_write_time(program.Files[i], error);
					found->second = error ? fs::file_time_type::min() : time;
				}

				if (found->second != program.Times[i])
				{
					return true;
				}
			}

			return false;
		}

		Result Compile(Program& program) const
		{
			const ShaderCompileSettings settings{ desc.Compiler, desc.CacheRoot, desc.DxcDirectory, desc.DxilProfile };
			auto compiled = CompileShaderProgram(settings, program);
			return { program.Name, compiled.Compiled, std::move(compiled.Bytecode), std::move(compiled.Reflection), std::move(compiled.Log) };
		}

		void Run()
		{
			Swim::Platform::SetCurrentThreadName("Shader hot reload");

			for (auto& program : programs)
			{
				Snapshot(program);
			}

			std::unique_lock lock(mutex);

			while (!stop)
			{
				wake.wait_for(lock, std::chrono::seconds(1),
					[&]
					{
						return stop || !requests.empty() || fresh;
					});

				if (stop)
				{
					break;
				}

				const auto asked = std::move(requests);
				requests.clear();
				auto taken = std::exchange(fresh, std::nullopt);
				lock.unlock();

				if (taken)
				{
					programs.resize(engineCount);

					for (auto& program : *taken)
					{
						Snapshot(program);
						programs.push_back(std::move(program));
					}
				}

				const bool all = std::find(asked.begin(), asked.end(), "all") != asked.end();
				std::vector<Program*> due;
				std::unordered_map<fs::path::string_type, fs::file_time_type> stamps;

				for (auto& program : programs)
				{
					const bool requested = all || std::find(asked.begin(), asked.end(), program.Name) != asked.end();

					if (requested || (watching && Changed(program, stamps)))
					{
						due.push_back(&program);
					}
				}

				if (!due.empty() && asked.empty())
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(100)); // Let the editor finish writing.
				}

				for (auto* program : due)
				{
					auto result = Compile(*program);
					Snapshot(*program);
					std::lock_guard guard(mutex);
					results.push_back(std::move(result));
				}

				lock.lock();
			}
		}
	};

	ShaderHotReload::ShaderHotReload(ShaderHotReloadDesc desc, Swim::Commands::CommandRegistry& commands, FrameRenderer& renderer)
		: impl(std::make_unique<Impl>(std::move(desc), commands, renderer))
	{
		std::error_code error;

		if (!fs::is_regular_file(impl->desc.Compiler, error))
		{
			return;
		}

		impl->programs = Impl::ReadManifest(impl->desc.Sources);

		if (impl->programs.empty())
		{
			return;
		}

		for (const auto& program : impl->programs)
		{
			impl->names.push_back(program.Name);
		}

		impl->engineCount = impl->programs.size();

		impl->watch = &commands.AddBool("shader_hot_reload", true, "Recompiles runtime shaders when their files change", "Developer/Shaders");
		impl->watching = impl->watch->GetBool();
		impl->watchSubscription = impl->watch->Subscribe(
			[impl = impl.get()](const Swim::Commands::ConsoleVariable& variable)
			{
				impl->watching = variable.GetBool();
			});
		commands.Register({ "shader_reload", "Recompiles a runtime shader program, or all of them", "Developer/Shaders", "<name|all>" },
			[this](const std::vector<std::string>& args)
			{
				if (args.size() != 1)
				{
					throw std::invalid_argument("usage: shader_reload <name|all>");
				}

				if (!Reload(args[0]))
				{
					throw std::invalid_argument("no runtime shader program named " + args[0]);
				}
			});
		impl->worker = std::thread(
			[impl = impl.get()]
			{
				impl->Run();
			});
	}

	ShaderHotReload::~ShaderHotReload()
	{
		if (!impl->worker.joinable())
		{
			return;
		}

		{
			std::lock_guard guard(impl->mutex);
			impl->stop = true;
		}

		impl->wake.notify_all();
		impl->worker.join();
		impl->watch->Unsubscribe(impl->watchSubscription);
		impl->commands.Unregister("shader_reload");
	}

	bool ShaderHotReload::IsActive() const
	{
		return impl->worker.joinable();
	}

	void ShaderHotReload::SetGameSources(const std::filesystem::path& manifest)
	{
		if (!IsActive())
		{
			return;
		}

		auto programs = Impl::ReadManifest(manifest);

		{
			std::lock_guard guard(impl->mutex);
			impl->names.resize(impl->engineCount);

			for (const auto& program : programs)
			{
				impl->names.push_back(program.Name);
			}

			impl->fresh = std::move(programs);
		}

		impl->wake.notify_all();
	}

	bool ShaderHotReload::Reload(std::string_view name)
	{
		if (!IsActive())
		{
			return false;
		}

		{
			std::lock_guard guard(impl->mutex);

			if (name != "all" && std::find(impl->names.begin(), impl->names.end(), name) == impl->names.end())
			{
				return false;
			}

			impl->requests.emplace_back(name);
		}

		impl->wake.notify_all();
		return true;
	}

	void ShaderHotReload::Update()
	{
		std::vector<Impl::Result> finished;

		{
			std::lock_guard guard(impl->mutex);
			finished.swap(impl->results);
		}

		for (auto& result : finished)
		{
			if (!result.Compiled)
			{
				std::cerr << "[Shaders] " << result.Name << " did not compile; the previous program stays.\n" << result.Log;

				if (!result.Log.empty() && result.Log.back() != '\n')
				{
					std::cerr << '\n';
				}

				continue;
			}

			RuntimeShaderDesc program;
			program.Name = result.Name;
			program.Bytecode = result.Bytecode;
			program.Reflection = result.Reflection;
			impl->renderer.ReplaceProgram(std::move(program),
				[name = result.Name](std::string_view error)
				{
					if (error.empty())
					{
						std::cout << "[Shaders] Reloaded " << name << '\n';
					}
					else
					{
						std::cerr << "[Shaders] " << name << " was not swapped in: " << error << '\n';
					}
				});
		}
	}

} // namespace Engine
