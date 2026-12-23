#include "Game/Racing/RaceProgress.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/Track.h"

#include <algorithm>
#include <array>
#include <bit>
#include <sstream>

namespace Game::Racing
{

	namespace
	{

		std::array<std::array<std::uint32_t, 3>, TrackCount> found{};
		Swim::Commands::ConsoleVariable* saved = nullptr;
		bool loaded = false;

		void Ensure()
		{
			if (!loaded && saved)
			{
				loaded = true;
				LoadProgress(saved->GetString());
			}
		}

		// A stunt is known by its piece, whichever way round the map it is jumped.
		std::uint32_t Everything(int track, Find what)
		{
			const CourseDesign& design = GetCourse(track);
			const std::size_t count = what == Find::Board ? design.Boards.size() : what == Find::Target ? design.Targets.size() : 1u;
			return count >= 32 ? 0xffffffffu : (1u << count) - 1u;
		}

		template<typename Test>
		bool All(Test&& test) { return test(Find::Board) && test(Find::Target) && test(Find::Jump); }

		bool Known(int track) { return track >= 0 && track < TrackCount; }

	} // namespace

	void RegisterProgress(Swim::Commands::CommandRegistry& commands)
	{
		saved = commands.FindVariable("racing_progress");

		if (!saved)
		{
			saved = &commands.AddString("racing_progress", "", "Takedown Rush: what has been found on each map (billboards, takedown spots, jumps)", "Racing",
				Swim::Commands::VariableFlags::Saved);
		}

		loaded = false; // The config is read after this.
	}

	std::string SaveProgress()
	{
		std::ostringstream out;
		out << std::hex;

		for (std::size_t track = 0; track < found.size(); ++track)
		{
			out << (track ? "/" : "") << found[track][0] << '.' << found[track][1] << '.' << found[track][2];
		}

		return out.str();
	}

	void LoadProgress(const std::string& text)
	{
		found = {};
		std::istringstream maps(text);
		std::string map;

		for (std::size_t track = 0; track < found.size() && std::getline(maps, map, '/'); ++track)
		{
			std::istringstream parts(map);
			std::string part;

			for (std::size_t k = 0; k < 3 && std::getline(parts, part, '.'); ++k)
			{
				std::uint32_t bits = 0;
				std::istringstream(part) >> std::hex >> bits;
				found[track][k] = bits;
			}
		}
	}

	bool IsFound(int track, Find what, int id)
	{
		Ensure();
		return Known(track) && id >= 0 && id < 32 && (found[static_cast<std::size_t>(track)][static_cast<std::size_t>(what)] >> id & 1u) != 0;
	}

	bool MarkFound(int track, Find what, int id)
	{
		if (!Known(track) || id < 0 || id >= 32 || IsFound(track, what, id))
		{
			return false;
		}

		found[static_cast<std::size_t>(track)][static_cast<std::size_t>(what)] |= 1u << id;

		if (saved)
		{
			saved->SetString(SaveProgress());
		}

		return true;
	}

	FindCount CountFinds(int track, Find what)
	{
		Ensure();

		if (!Known(track))
		{
			return {};
		}

		const std::uint32_t all = Everything(track, what);
		return { std::popcount(found[static_cast<std::size_t>(track)][static_cast<std::size_t>(what)] & all), std::popcount(all) };
	}

	bool MapComplete(int track)
	{
		return Known(track) && All([track](Find what)
			{
				const FindCount count = CountFinds(track, what);
				return count.Found >= count.Total;
			});
	}

	bool PaintOwned(int paint) { return paint >= 0 && (paint < PaintCount || (paint < PaintCount + TrackCount && MapComplete(paint - PaintCount))); }

} // namespace Game::Racing
