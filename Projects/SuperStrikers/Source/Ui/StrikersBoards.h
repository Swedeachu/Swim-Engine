#pragma once

#include "Sim/Match.h"
#include "Sim/Tournament.h"
#include "Ui/StrikersHud.h"
#include "Ui/StrikersKit.h"

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace Engine
{
	class UiView;
} // namespace Engine

// Pieces of paper more than one screen puts up: both sides' numbers beside each other, a league
// table, a cup's tree, a side's ratings.
namespace SuperStrikers::Boards
{

	// "23'  Gantry  x2", one string for each goal in order.
	std::string GoalLine(const std::array<int, 2>& teams, const GoalRecord& goal);

	// One word of the team's name, the telling one ("GHOULS", "VOLTAGE"): where the whole does not fit.
	std::string Nickname(int team);

	// As much of a side's name as there is room for.
	enum class Names
	{
		Whole,
		Last,  // "RAMS".
		Short, // Three letters.
	};

	std::string SideName(int team, Names names);

	// What several prefabs have in them, by the names of the elements:
	// "Score": both sides with their crests and "2 - 1" (below nought: VS). width: the element's.
	void FillScore(Engine::UiView& view, const std::array<int, 2>& teams, const std::array<int, 2>& score, float width);

	// "Home goals" and "Away goals" with a "Goal" each to repeat: `most` lines, the last ones or the first.
	void FillGoals(Engine::UiView& view, const std::array<int, 2>& teams, const std::vector<GoalRecord>& goals, std::size_t most, bool first);

	// "Stat", a line to repeat, `width` wide: shots, possession and the rest, home on the left.
	void FillStats(Engine::UiView& view, const std::array<int, 2>& teams, const std::array<TeamStats, 2>& stats, float width, int most);

	// A "Title" and a "Side" to repeat: a group's table (-1: the league's). in: "League/", or nothing
	// where the view is the table.
	void FillTable(Engine::UiView& view, const std::string& in, const Tournament& cup, int group, const std::string& title, Names names);

	// The knockout rounds as a tree: "First round", "Second round" and "Final", with a "Tie" each to
	// repeat.
	void FillBracket(Engine::UiView& view, const std::string& name, const Tournament& cup, Names names);

	// "Rating", a line to repeat: attack, defence, speed, flair.
	void FillRatings(Engine::UiView& view, int team);

} // namespace SuperStrikers::Boards
