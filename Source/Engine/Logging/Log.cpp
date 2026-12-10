#include "Engine/Logging/Log.h"

#include <spdlog/logger.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include "Engine/Platform/Internal/WindowsApi.h"
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace Engine::Logging
{

	namespace
	{

		class SpdlogStreamBuffer final : public std::streambuf
		{

		public:

			SpdlogStreamBuffer(std::shared_ptr<spdlog::logger> logger, spdlog::level::level_enum level)
				: logger(std::move(logger)), level(level)
			{
			}

			~SpdlogStreamBuffer() override
			{
				sync();
			}

		protected:

			int_type overflow(int_type character) override
			{
				if (traits_type::eq_int_type(character, traits_type::eof()))
				{
					std::lock_guard<std::mutex> lock(mutex);
					EmitLocked();
					return traits_type::not_eof(character);
				}

				const char value = traits_type::to_char_type(character);
				std::lock_guard<std::mutex> lock(mutex);
				AppendLocked(&value, 1);
				return character;
			}

			std::streamsize xsputn(const char* data, std::streamsize count) override
			{
				if (!data || count <= 0)
				{
					return 0;
				}

				std::lock_guard<std::mutex> lock(mutex);
				AppendLocked(data, static_cast<std::size_t>(count));
				return count;
			}

			int sync() override
			{
				std::lock_guard<std::mutex> lock(mutex);
				EmitLocked();

				if (logger)
				{
					logger->flush();
				}

				return 0;
			}

		private:

			void AppendLocked(const char* data, std::size_t count)
			{
				for (std::size_t index = 0; index < count; ++index)
				{
					const char value = data[index];

					if (value == '\n')
					{
						EmitLocked();
					}
					else if (value != '\r')
					{
						line.push_back(value);
					}
				}
			}

			void EmitLocked()
			{
				if (line.empty() || !logger)
				{
					line.clear();
					return;
				}

				logger->log(level, line);
				line.clear();
			}

			std::shared_ptr<spdlog::logger> logger;
			spdlog::level::level_enum level = spdlog::level::info;
			std::mutex mutex;
			std::string line;

		};

		std::mutex stateMutex;
		std::shared_ptr<spdlog::logger> logger;
		std::unique_ptr<SpdlogStreamBuffer> coutBuffer;
		std::unique_ptr<SpdlogStreamBuffer> cerrBuffer;
		std::streambuf* originalCoutBuffer = nullptr;
		std::streambuf* originalCerrBuffer = nullptr;
		std::filesystem::path logFilePath;
		std::shared_ptr<spdlog::sinks::basic_file_sink_mt> logFileSink;
		bool cerrWasUnitBuffered = false;
		bool initialized = false;

		// Writes queued lines on its own thread (WriteDeferred). Started on first use.
		class DeferredWriter
		{

		public:

			~DeferredWriter()
			{
				Stop();
			}

			void Push(Level level, std::string text)
			{
				{
					std::lock_guard<std::mutex> lock(mutex);

					if (!thread.joinable())
					{
						stopping = false;
						thread = std::thread([this] { Run(); });
					}

					if (queue.size() >= MaxQueued)
					{
						queue.pop_front();
					}

					queue.emplace_back(level, std::move(text));
				}

				wake.notify_one();
			}

			// Writes what is queued, then ends the thread. Call without holding stateMutex.
			void Stop()
			{
				{
					std::lock_guard<std::mutex> lock(mutex);

					if (!thread.joinable())
					{
						return;
					}

					stopping = true;
				}

				wake.notify_one();
				thread.join();
			}

		private:

			static constexpr std::size_t MaxQueued = 64;

			void Run()
			{
				std::unique_lock<std::mutex> lock(mutex);

				while (true)
				{
					wake.wait(lock, [this] { return stopping || !queue.empty(); });

					while (!queue.empty())
					{
						auto entry = std::move(queue.front());
						queue.pop_front();
						lock.unlock();
						Write(entry.first, entry.second);
						lock.lock();
					}

					if (stopping)
					{
						return;
					}
				}
			}

			std::mutex mutex;
			std::condition_variable wake;
			std::deque<std::pair<Level, std::string>> queue;
			std::thread thread;
			bool stopping = false;

		};

		DeferredWriter& Deferred()
		{
			static DeferredWriter writer;
			return writer;
		}

		std::atomic<int>& DebugLevelValue() noexcept
		{
			static std::atomic<int> value = []
			{
				const char* text = std::getenv("SWIM_DEBUG_LOG_LEVEL");
				return text ? std::max(0, std::atoi(text)) : 0;
			}();
			return value;
		}

		spdlog::level::level_enum BaseLevel()
		{
#if defined(_SWIM_DEBUG)
			return spdlog::level::debug;
#else
			return DebugLevelValue().load(std::memory_order_relaxed) > 0 ? spdlog::level::debug : spdlog::level::info;
#endif
		}

		std::filesystem::path ResolveExecutableDirectory()
		{
#if defined(_WIN32)
			std::wstring buffer(1024, L'\0');

			while (true)
			{
				const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));

				if (length == 0)
				{
					break;
				}

				if (length < buffer.size() - 1)
				{
					buffer.resize(length);
					return std::filesystem::path(buffer).parent_path();
				}

				buffer.resize(buffer.size() * 2);
			}

#elif defined(__linux__)
			std::vector<char> buffer(1024, '\0');

			while (true)
			{
				const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size());

				if (length < 0)
				{
					break;
				}

				if (static_cast<std::size_t>(length) < buffer.size())
				{
					return std::filesystem::path(std::string(buffer.data(), static_cast<std::size_t>(length))).parent_path();
				}

				buffer.resize(buffer.size() * 2);
			}

#endif
			std::error_code error;
			const std::filesystem::path current = std::filesystem::current_path(error);
			return error ? std::filesystem::path(".") : current;
		}

		std::string TimestampForFileName()
		{
			const auto now = std::chrono::system_clock::now();
			const std::time_t time = std::chrono::system_clock::to_time_t(now);
			std::tm local{};
#if defined(_WIN32)
			localtime_s(&local, &time);
#else
			localtime_r(&time, &local);
#endif
			std::ostringstream stream;
			stream << std::put_time(&local, "%Y-%m-%d_%H-%M-%S");
			return stream.str();
		}

		// A new log file in the folder (created), or null when it cannot be written.
		std::shared_ptr<spdlog::sinks::basic_file_sink_mt> OpenLogFile(const std::filesystem::path& directory, std::filesystem::path& path)
		{
			std::error_code directoryError;
			std::filesystem::create_directories(directory, directoryError);

			if (directoryError)
			{
				return nullptr;
			}

			path = directory / ("swim_engine_log_" + TimestampForFileName() + ".txt");

			try
			{
				auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
				sink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
				return sink;
			}
			catch (const spdlog::spdlog_ex&)
			{
				path.clear();
				return nullptr;
			}
		}

	}

	bool Initialize()
	{
		std::lock_guard<std::mutex> lock(stateMutex);

		if (initialized)
		{
			return true;
		}

		try
		{
			std::vector<spdlog::sink_ptr> sinks;
			auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
			consoleSink->set_pattern("%^[%H:%M:%S.%e] [%l]%$ %v");
			sinks.push_back(consoleSink);

			// <exe dir>/Logs when it is writable (not under Program Files), else the temp folder's.
			// SetDirectory moves later lines to the user-data root.
			logFileSink = OpenLogFile(ResolveExecutableDirectory() / "Logs", logFilePath);

			if (!logFileSink)
			{
				logFileSink = OpenLogFile(std::filesystem::temp_directory_path() / "SwimEngine" / "Logs", logFilePath);
			}

			if (logFileSink)
			{
				sinks.push_back(logFileSink);
			}

			logger = std::make_shared<spdlog::logger>("swim_engine", sinks.begin(), sinks.end());
			logger->set_level(BaseLevel());
			logger->flush_on(spdlog::level::info);
			spdlog::set_default_logger(logger);

			originalCoutBuffer = std::cout.rdbuf();
			originalCerrBuffer = std::cerr.rdbuf();
			cerrWasUnitBuffered = (std::cerr.flags() & std::ios::unitbuf) != 0;
			std::cerr.unsetf(std::ios::unitbuf);
			coutBuffer = std::make_unique<SpdlogStreamBuffer>(logger, spdlog::level::info);
			cerrBuffer = std::make_unique<SpdlogStreamBuffer>(logger, spdlog::level::err);
			std::cout.rdbuf(coutBuffer.get());
			std::cerr.rdbuf(cerrBuffer.get());

			initialized = true;

			if (logFilePath.empty())
			{
				logger->warn("File logging is unavailable; continuing with console logging only.");
			}
			else
			{
				logger->info("Logging to {}", logFilePath.string());
			}

			return true;
		}
		catch (const std::exception& error)
		{
			if (originalCoutBuffer)
			{
				std::cout.rdbuf(originalCoutBuffer);
			}

			if (originalCerrBuffer)
			{
				std::cerr.rdbuf(originalCerrBuffer);
			}

			if (cerrWasUnitBuffered)
			{
				std::cerr.setf(std::ios::unitbuf);
			}

			coutBuffer.reset();
			cerrBuffer.reset();
			logger.reset();
			std::cerr << "[Logging] Failed to initialize spdlog: " << error.what() << '\n';
			return false;
		}
	}

	bool SetDirectory(const std::filesystem::path& directory)
	{
		std::lock_guard<std::mutex> lock(stateMutex);

		if (!logger)
		{
			return false;
		}

		std::filesystem::path path;
		auto sink = OpenLogFile(directory, path);

		if (!sink)
		{
			logger->warn("Cannot write logs in {}; staying with {}", directory.string(), logFilePath.string());
			return false;
		}

		auto& sinks = logger->sinks();

		if (logFileSink)
		{
			logger->info("Logging continues in {}", path.string());
			logger->flush();
			std::erase(sinks, std::static_pointer_cast<spdlog::sinks::sink>(logFileSink));
		}

		sinks.push_back(sink);
		logFileSink = std::move(sink);
		logFilePath = std::move(path);
		return true;
	}

	void SetDebugLevel(int level) noexcept
	{
		DebugLevelValue().store(std::max(0, level), std::memory_order_relaxed);
		std::lock_guard<std::mutex> lock(stateMutex);

		if (logger)
		{
			logger->set_level(BaseLevel());
		}
	}

	int GetDebugLevel() noexcept
	{
		return DebugLevelValue().load(std::memory_order_relaxed);
	}

	void Write(Level level, std::string_view text) noexcept
	{
		try
		{
			std::lock_guard<std::mutex> lock(stateMutex);

			if (logger)
			{
				const auto native = level == Level::Error ? spdlog::level::err
					: level == Level::Warning			  ? spdlog::level::warn
					: level == Level::Info				  ? spdlog::level::info
														  : spdlog::level::debug;
				logger->log(native, text);
				return;
			}
		}
		catch (...)
		{
			return;
		}

		if (level == Level::Error || level == Level::Warning)
		{
			std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
		}
	}

	void WriteDeferred(Level level, std::string text) noexcept
	{
		try
		{
			Deferred().Push(level, std::move(text));
		}
		catch (...)
		{
		}
	}

	void Flush()
	{
		std::lock_guard<std::mutex> lock(stateMutex);

		if (!initialized)
		{
			return;
		}

		std::cout.flush();
		std::cerr.flush();

		if (logger)
		{
			logger->flush();
		}
	}

	void Shutdown()
	{
		Deferred().Stop(); // Its thread writes through stateMutex.
		std::lock_guard<std::mutex> lock(stateMutex);

		if (!initialized)
		{
			return;
		}

		std::cout.flush();
		std::cerr.flush();

		if (originalCoutBuffer)
		{
			std::cout.rdbuf(originalCoutBuffer);
		}

		if (originalCerrBuffer)
		{
			std::cerr.rdbuf(originalCerrBuffer);
		}

		if (cerrWasUnitBuffered)
		{
			std::cerr.setf(std::ios::unitbuf);
		}

		coutBuffer.reset();
		cerrBuffer.reset();

		if (logger)
		{
			logger->flush();
		}

		spdlog::shutdown();
		logger.reset();
		logFileSink.reset();
		originalCoutBuffer = nullptr;
		originalCerrBuffer = nullptr;
		cerrWasUnitBuffered = false;
		initialized = false;
	}

	const std::filesystem::path& GetLogFilePath()
	{
		return logFilePath;
	}

}
