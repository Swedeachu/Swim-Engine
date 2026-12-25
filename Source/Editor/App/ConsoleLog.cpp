#include "Editor/App/ConsoleLog.h"

#include <spdlog/details/os.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <ctime>
#include <mutex>

namespace SwimEditor
{

	class ConsoleLog::Sink : public spdlog::sinks::base_sink<std::mutex>
	{

	  public:

		std::vector<LogLine> Take()
		{
			const std::lock_guard lock(mutex_);
			return std::exchange(waiting, {});
		}

	  protected:

		void sink_it_(const spdlog::details::log_msg& message) override
		{
			if (waiting.size() >= 5000)
			{
				return; // Nobody is looking: the log file has it all.
			}

			LogLine line;
			line.Level = message.level >= spdlog::level::err ? LogLevel::Error : message.level == spdlog::level::warn ? LogLevel::Warning : LogLevel::Info;
			line.Text.assign(message.payload.data(), message.payload.size());

			while (!line.Text.empty() && (line.Text.back() == '\n' || line.Text.back() == '\r'))
			{
				line.Text.pop_back();
			}

			if (line.Text.empty())
			{
				return;
			}

			const std::time_t seconds = std::chrono::system_clock::to_time_t(message.time);
			const std::tm local = spdlog::details::os::localtime(seconds);
			char text[16];
			std::strftime(text, sizeof(text), "%H:%M:%S", &local);
			line.Time = text;
			waiting.push_back(std::move(line));
		}

		void flush_() override {}

	  private:

		std::vector<LogLine> waiting;

	};

	ConsoleLog::ConsoleLog() : sink(std::make_shared<Sink>())
	{
		spdlog::default_logger()->sinks().push_back(sink);
	}

	ConsoleLog::~ConsoleLog()
	{
		if (const auto logger = spdlog::default_logger())
		{
			std::erase(logger->sinks(), std::static_pointer_cast<spdlog::sinks::sink>(sink));
		}
	}

	void ConsoleLog::Update()
	{
		constexpr std::size_t most = 5000;

		for (LogLine& line : sink->Take())
		{
			++counts[static_cast<int>(line.Level)];
			++revision;

			if (!lines.empty() && lines.back().Text == line.Text && lines.back().Level == line.Level)
			{
				++lines.back().Count;
				lines.back().Time = line.Time;
				continue;
			}

			lines.push_back(std::move(line));
		}

		if (lines.size() > most)
		{
			dropped += lines.size() - most;
			lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(lines.size() - most));
		}
	}

	void ConsoleLog::Clear()
	{
		dropped += lines.size();
		lines.clear();
		std::fill(std::begin(counts), std::end(counts), 0u);
		++revision;
	}

} // namespace SwimEditor
