#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Text split into lines (the project's pretty-printed JSON, one value per line).
	using HistoryLines = std::vector<std::string>;

	HistoryLines SplitHistoryLines(std::string_view text);

	std::string JoinHistoryLines(const HistoryLines& lines);

	// The difference between two texts as line hunks. It turns the older text into the newer
	// one (Apply) and back (Revert), so one delta serves undo and redo.
	struct HistoryDelta
	{
		struct Hunk
		{
			std::uint32_t At = 0; // Line index in the older text.
			HistoryLines Removed; // Older lines replaced there...
			HistoryLines Added;	  // ...by these.
		};

		std::vector<Hunk> Hunks;

		bool Empty() const { return Hunks.empty(); }

		// Bytes held (text plus bookkeeping).
		std::size_t Bytes() const;
	};

	// Myers' line diff (common prefix and suffix first; very different texts fall back to one
	// hunk instead of a slow search).
	HistoryDelta DiffHistoryLines(const HistoryLines& older, const HistoryLines& newer);

	HistoryLines ApplyHistoryDelta(const HistoryLines& older, const HistoryDelta& delta);

	HistoryLines RevertHistoryDelta(const HistoryLines& newer, const HistoryDelta& delta);

	// One step of an edit project's history (EditProject::GetHistory).
	struct EditHistoryEntry
	{
		std::string Label;
		std::size_t Bytes = 0; // What the step holds in memory.
	};

} // namespace Swim::Replay
