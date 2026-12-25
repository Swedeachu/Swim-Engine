#pragma once

#include "StrikersSession.h"
#include "Ui/StrikersRows.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Everything that can be set, described once: the menu and the pause screen list it with
// RowList. Each change is made in the value handed in and then reported.
namespace SuperStrikers::Options
{

	struct Option
	{
		std::string Label;
		std::string Detail;
		bool Header = false;
		int Count = 0;	   // So many choices, which go round; 0: a range.
		float Step = 0.05f; // Of a range, a share of it.
		std::function<float()> Get; // 0..1.
		std::function<void(float)> Set;
		std::function<std::string()> Text;
		std::function<void()> Reset;
		std::function<bool()> Changed;
		std::function<bool()> Off; // Means nothing as things are.
		std::function<void()> Press; // A button.
	};

	using List = std::vector<Option>;
	using Done = std::function<void()>;

	// The rules. live: in the middle of a match, where the pitch and the sides stay as they are.
	List Rules(MatchRules& rules, Done changed, bool live = false);

	List Sky(Weather& weather, Done changed);

	// The sliders of a section. `side`: whose values are turned, 0, 1 or -1 both; names for them.
	List Sliders(Tuning& tuning, int& side, std::array<std::string, 3> names, SliderGroup group, Done changed);

	// The page of them: the sections (SliderGroup::Count), or what is in one. `open` is asked for
	// another section, `reset` for everything as usual.
	std::vector<RowList::Row> SliderPage(Tuning& tuning, int& side, std::array<std::string, 3> names, SliderGroup group, Done changed, std::function<void(SliderGroup)> open);

	// Whole kinds of football. The index is the session's PresetIndex.
	List Presets(MatchRules& rules, Tuning& tuning, int& index, Done changed);

	List Music(Engine::Scene& scene, Done changed);

	List Game(Done changed);

	List Bench(std::function<Style()> get, std::function<void(const Style&)> set);

	std::vector<RowList::Row> ToRows(const List& list);

	// The engine's: volumes, and what the picture is made with.
	std::vector<RowList::Row> Audio(Engine::Scene& scene);

	std::vector<RowList::Row> Graphics();

	// Rows of other kinds: something to press, a heading, one of several, round and round.
	RowList::Row PressRow(std::string label, std::string detail, std::function<void()> press, bool big = false);

	RowList::Row Header(std::string label);

	RowList::Row Choice(std::string label, std::string detail, int count, std::function<int()> get, std::function<void(int)> set, std::function<std::string(int)> name);

} // namespace SuperStrikers::Options
