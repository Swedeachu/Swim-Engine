#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SwimEditor
{

	enum class LogLevel : std::uint8_t
	{
		Info,
		Warning,
		Error,
	};

	struct LogLine
	{
		LogLevel Level = LogLevel::Info;
		std::string Time;
		std::string Text;
		std::uint32_t Count = 1; // The same line again and again is one line with a number.
	};

	// Everything that goes to the engine's log, from any thread, kept for the Console panel.
	class ConsoleLog
	{

	  public:

		ConsoleLog(); // Starts listening to the engine log.

		~ConsoleLog();

		ConsoleLog(const ConsoleLog&) = delete;

		ConsoleLog& operator=(const ConsoleLog&) = delete;

		void Update(); // Main thread, once a frame: takes over what came in.

		const std::vector<LogLine>& GetLines() const { return lines; }

		// Every line has a number that stays its own: the first one kept, and the next to come.
		std::uint64_t GetFirst() const { return dropped; }

		std::uint64_t GetNext() const { return dropped + lines.size(); }

		std::uint32_t GetCount(LogLevel level) const { return counts[static_cast<int>(level)]; }

		std::uint64_t GetRevision() const { return revision; }

		void Clear();

	  private:

		class Sink;
		std::shared_ptr<Sink> sink;
		std::vector<LogLine> lines;
		std::uint64_t dropped = 0;
		std::uint32_t counts[3]{};
		std::uint64_t revision = 0;

	};

} // namespace SwimEditor
