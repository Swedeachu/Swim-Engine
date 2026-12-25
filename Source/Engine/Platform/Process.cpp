#include "Process.h"

#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_stdinc.h>

#include <chrono>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Swim::Platform
{

	namespace
	{

		std::vector<const char*> MakeArguments(std::span<const std::string> arguments)
		{
			std::vector<const char*> argv;
			argv.reserve(arguments.size() + 1);

			for (const auto& argument : arguments)
			{
				argv.push_back(argument.c_str());
			}

			argv.push_back(nullptr);
			return argv;
		}

		// The program and everything it starts, so that all of it can be ended at once; it also
		// ends when this process goes. Only Windows needs and has it.
		//
		// It also knows the exit code: SDL gives 0 for every program started without a console
		// window (SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN), whatever it really was.
		class ProcessTree
		{

		  public:

			explicit ProcessTree([[maybe_unused]] SDL_Process* process, [[maybe_unused]] bool grouped)
			{
#ifdef _WIN32
				const auto id = static_cast<DWORD>(SDL_GetNumberProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_PID_NUMBER, 0));
				handle = id ? OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id) : nullptr;

				if (grouped && handle)
				{
					job = CreateJobObjectW(nullptr, nullptr);
					JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
					limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;

					if (job)
					{
						SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
						AssignProcessToJobObject(job, handle);
					}
				}
#endif
			}

			~ProcessTree()
			{
#ifdef _WIN32
				for (HANDLE open : { job, handle })
				{
					if (open)
					{
						CloseHandle(open);
					}
				}
#endif
			}

			ProcessTree(const ProcessTree&) = delete;

			ProcessTree& operator=(const ProcessTree&) = delete;

			void Kill()
			{
#ifdef _WIN32
				if (job)
				{
					TerminateJobObject(job, 1);
				}
#endif
			}

			// After it ended.
			int GetExitCode([[maybe_unused]] int reported) const
			{
#ifdef _WIN32
				DWORD code = 0;
				return handle && GetExitCodeProcess(handle, &code) ? static_cast<int>(code) : -1;
#else
				return reported;
#endif
			}

		  private:

#ifdef _WIN32
			HANDLE handle = nullptr;
			HANDLE job = nullptr;
#endif
		};

	} // namespace

	ProcessResult RunProcess(std::span<const std::string> arguments)
	{
		return RunProcess(arguments, {});
	}

	ProcessResult RunProcess(std::span<const std::string> arguments, const ProcessOptions& options)
	{
		ProcessResult result;

		if (arguments.empty())
		{
			result.Error = "no program";
			return result;
		}

		auto argv = MakeArguments(arguments);
		const SDL_PropertiesID properties = SDL_CreateProperties();
		SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
		SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
		SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
		SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
#ifdef _WIN32
		SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true); // No console window.
#endif
		SDL_Environment* environment = nullptr;

		if (!options.Environment.empty())
		{
			environment = SDL_CreateEnvironment(true);

			for (const auto& [name, value] : options.Environment)
			{
				SDL_SetEnvironmentVariable(environment, name.c_str(), value.c_str(), true);
			}

			SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
		}

		SDL_Process* process = SDL_CreateProcessWithProperties(properties);
		SDL_DestroyProperties(properties);
		SDL_DestroyEnvironment(environment);

		if (!process)
		{
			result.Error = SDL_GetError();
			return result;
		}

		result.Started = true;
		ProcessTree tree(process, options.OnLine || options.Cancel);

		if (!options.OnLine && !options.Cancel)
		{
			std::size_t size = 0;
			int exitCode = -1;

			if (void* data = SDL_ReadProcess(process, &size, &exitCode))
			{
				result.Output.assign(static_cast<const char*>(data), size);
				SDL_free(data);
			}

			result.ExitCode = tree.GetExitCode(exitCode);
			SDL_DestroyProcess(process);
			return result;
		}

		SDL_IOStream* output = SDL_GetProcessOutput(process);
		std::string line;
		char buffer[4096];

		while (output)
		{
			if (options.Cancel && options.Cancel->load(std::memory_order_acquire))
			{
				result.Cancelled = true;
				tree.Kill();
				SDL_KillProcess(process, true);
				break;
			}

			const std::size_t count = SDL_ReadIO(output, buffer, sizeof(buffer));

			if (count == 0)
			{
				if (SDL_GetIOStatus(output) != SDL_IO_STATUS_NOT_READY)
				{
					break;
				}

				// It runs on without having said anything, or it ended and a child it left has the pipe.
				if (int code = 0; SDL_WaitProcess(process, false, &code))
				{
					const std::size_t last = SDL_ReadIO(output, buffer, sizeof(buffer));

					if (last == 0)
					{
						break;
					}

					(options.OnLine ? line : result.Output).append(buffer, last);
				}

				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			else if (options.OnLine)
			{
				line.append(buffer, count);
			}
			else
			{
				result.Output.append(buffer, count);
			}

			for (std::size_t end = line.find('\n'); options.OnLine && end != std::string::npos; end = line.find('\n'))
			{
				options.OnLine(std::string_view(line).substr(0, end > 0 && line[end - 1] == '\r' ? end - 1 : end));
				line.erase(0, end + 1);
			}
		}

		if (options.OnLine && !line.empty() && !result.Cancelled)
		{
			options.OnLine(line);
		}

		int exitCode = -1;
		SDL_WaitProcess(process, true, &exitCode);
		result.ExitCode = result.Cancelled ? -1 : tree.GetExitCode(exitCode);
		SDL_DestroyProcess(process);
		return result;
	}

	bool StartProcess(std::span<const std::string> arguments, std::string* error)
	{
		if (arguments.empty())
		{
			return false;
		}

		auto argv = MakeArguments(arguments);
		const SDL_PropertiesID properties = SDL_CreateProperties();
		SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
		SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
		SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
		SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
		SDL_Process* process = SDL_CreateProcessWithProperties(properties);
		SDL_DestroyProperties(properties);

		if (!process && error)
		{
			*error = SDL_GetError();
		}

		SDL_DestroyProcess(process); // Lets go of the handle; the program runs on.
		return process != nullptr;
	}

	bool OpenWithSystem(const std::string& path, std::string* error)
	{
		// As a URL: only what would end it early has to be written differently.
		std::string url = path.starts_with('/') ? "file://" : "file:///";

		for (const char c : path)
		{
			url += c == '%' ? "%25" : c == '#' ? "%23" : c == '?' ? "%3F" : c == ' ' ? "%20" : c == '\\' ? "/" : std::string(1, c);
		}

		const bool ok = SDL_OpenURL(url.c_str());

		if (!ok && error)
		{
			*error = SDL_GetError();
		}

		return ok;
	}

	std::string ReadEnvironment(const char* name)
	{
		const char* value = SDL_getenv(name);
		return value ? value : "";
	}

} // namespace Swim::Platform
