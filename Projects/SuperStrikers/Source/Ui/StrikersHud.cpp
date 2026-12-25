#include "Ui/StrikersHud.h"

#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Art/CastBody.h"
#include "StrikersSession.h"
#include "Ui/StrikersBoards.h"
#include "Ui/StrikersGlyphs.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersLook.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include <utility>

namespace SuperStrikers
{

	using Engine::UiPage;
	using Engine::UiView;

	namespace
	{

		constexpr int CardPips = 5;
		constexpr float MapWidth = 290.0f; // As the prefab has it.
		constexpr const char* Halves[] = { "Home", "Away" };
		constexpr int MaxChannels = 5;
		constexpr int VerdictWeight = 9; // Of an attempt in training: over everything.

		// What the hints teach. Each is shown until it has been done so many times: across matches,
		// for as long as the program runs.
		enum class Lesson : std::uint8_t
		{
			Attack,
			Shoot,
			Defend,
			Power,
			Ability,
			Skill,
			Count
		};

		std::array<int, static_cast<std::size_t>(Lesson::Count)> learned{};
		constexpr std::array<int, static_cast<std::size_t>(Lesson::Count)> Enough{ 14, 5, 7, 3, 3, 4 };

		bool Knows(Lesson lesson) { return learned[static_cast<std::size_t>(lesson)] >= Enough[static_cast<std::size_t>(lesson)]; }

		void Learn(Lesson lesson) { ++learned[static_cast<std::size_t>(lesson)]; }

		struct Callout
		{
			std::string Big;
			std::string Small;
			std::uint32_t Colour = Kit::Lime;
			CardColor Card = CardColor::None;
			float Seconds = 1.6f;
			int Weight = 1; // A heavier one pushes a lighter one off.
			bool Huge = false;
		};

		std::uint32_t CardHex(CardColor card) { return card == CardColor::Yellow ? 0xffd21fu : card == CardColor::Blue ? 0x2f8dffu : 0xf0282du; }

		// Where a point of the world is on the picture, shares of it from the top left. None behind.
		std::optional<glm::vec2> Project(const glm::mat4& viewProjection, const glm::vec3& point, bool* behind = nullptr)
		{
			const glm::vec4 clip = viewProjection * glm::vec4(point, 1.0f);

			if (behind)
			{
				*behind = clip.w <= 0.05f;
			}

			if (std::abs(clip.w) < 0.05f)
			{
				return std::nullopt;
			}

			return glm::vec2(clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f);
		}

	} // namespace

	struct StrikersHud::Parts
	{
		using Page = std::unique_ptr<UiPage>;

		struct Side
		{
			int CardsShown = -1;
			bool Full = false;
			float Shown = 0.0f; // The hype as drawn: it runs after the real one.
		};

		struct Key // What to press for a tile.
		{
			Kit::Node Glyph;
			int Device = 0; // 0 nothing, 1 keys, 2 gamepad.
			int Stamp = -1; // PromptStamp when it was made.
		};

		struct Kitbag // A side's power-ups and its captain's move.
		{
			std::string Name; // In the prefab.
			std::array<int, PowerSlots> Powers{ -1, -1 };
			std::array<Key, 1 + PowerSlots> Keys; // The move's first.
			bool Ready = false;
			bool Mine = false;
			float Opacity = 1.0f;
		};

		// Each a prefab in Assets/Ui, in this order from the bottom up.
		Page Hud, Third, Board, Callouts, Channels, Song, Super, Replay, Wipe;
		Kit::Sheet Drawn; // What no prefab can say: the keys to press and the map's dots, on the Hud's page.
		Painter Paints;

		std::array<int, 2> Teams{};
		std::array<std::uint32_t, 2> Colours{};
		MatchRules Rules;
		int Person = -1; // The side played or coached: 0, 1 or nobody.
		float Open = 1.0f; // How much there is of what goes away for a replay.

		std::array<Side, 2> Sides;
		std::array<int, 2> ScoreShown{ -1, -1 };
		std::array<Kitbag, 2> Bags;
		int Advantage = -1;
		float BugOpacity = 1.0f;

		int TagPlayer = -1;

		glm::vec2 MapHalf{ 0.0f }; // The pitch. None: too small for a map.
		std::array<Kit::Node, MaxPlayers> Dots{};
		Kit::Node BallDot;
		float MapOpacity = 1.0f;

		PromptRow MeterPrompt;
		int MeterStage = -1;
		bool MeterOn = false;

		std::deque<Callout> Waiting;
		float CalloutFor = 0.0f;
		int CalloutWeight = 0;
		bool CalloutUp = false;

		PromptRow Hints, SkipWalk;
		float HintShown = 0.0f;
		float HintOpacity = 0.0f;
		std::string HintKey;
		std::vector<PromptRow::Item> HintItems;

		PromptRow SkipReplay;
		bool InReplay = false;

		std::function<void()> Covered; // To be done behind the wipe.
		float WipeFor = -1.0f;		   // Seconds since it began; -1 none.
		int Lately = 0;				   // The side it is about: its crest is on the wipe.

		PromptRow StripPrompt;
		std::string StripKey;
		bool StripUp = false;

		float ThirdFor = 0.0f;
		float NextStat = 24.0f;
		int StatTurn = 0;

		std::string SongShown;
		bool SongUp = false;

		Phase BoardPhase = Phase::Play;
		bool BoardUp = false;

		bool Training = false; // In place of the score.
		int StreakShown = 0;
		int TallyShown = 0;
		float VerdictWas = 1000.0f;

		float Time = 0.0f;
		Phase Was = Phase::WalkOn;
		int WalkCard = 0; // While they walk on: 0 both sides, 1 and 2 the captain shown.

		void SetUp(Engine::Scene& scene, const Pitch& pitch);

		void UpdateBug(const Match& match, const MatchSnapshot& shown, float dt);
		void UpdateBag(int team, const MatchSnapshot& shown, const HudState& state);
		void UpdateMarkers(const MatchSnapshot& shown, const HudState& state);
		void UpdateMap(const MatchSnapshot& shown, const HudState& state);
		void UpdateMeter(const MatchSnapshot& shown, const HudState& state);
		void UpdateCallouts(const HudState& state, float dt);
		void UpdateHints(const Match& match, const MatchSnapshot& shown, const HudState& state, float dt);
		void UpdateReplay(const Match& match, const HudState& state, float dt);
		void UpdateStrip(const HudState& state);
		void UpdateThird(const Match& match, const MatchSnapshot& shown, const HudState& state, float dt);
		void UpdateBoard(const Match& match, const MatchSnapshot& shown, const HudState& state);
		void UpdateArena(const ArenaScore& arena);

		void Say(Callout callout);
		void ShowThird(const char* which, float seconds);
		std::array<UiPage*, 9> Pages() const { return { Hud.get(), Third.get(), Board.get(), Callouts.get(), Channels.get(), Song.get(), Super.get(), Replay.get(), Wipe.get() }; }
		std::string NameOf(int player) const { return Kit::Upper(PlayerName(Teams[static_cast<std::size_t>(TeamOf(player))], SlotOf(player))); }
	};

	StrikersHud::StrikersHud() = default;

	StrikersHud::~StrikersHud() = default;

	void StrikersHud::Parts::SetUp(Engine::Scene& scene, const Pitch& pitch)
	{
		const auto page = [&](const char* name) { return std::make_unique<UiPage>(scene, std::string("Assets/Ui/") + name + ".swimprefab"); };
		Hud = page("Hud");
		Third = page("LowerThird");
		Board = page("Board");
		Callouts = page("Callout");
		Channels = page("Channels");
		Song = page("Song");
		Super = page("SuperStrike");
		Replay = page("Replay");
		Wipe = page("Wipe");

		for (UiPage* hidden : { Third.get(), Board.get(), Callouts.get(), Channels.get(), Song.get(), Super.get(), Replay.get(), Wipe.get() })
		{
			hidden->SetVisible(false);
		}

		UiView& hud = Hud->GetView();
		Drawn.Use(*scene.GetRenderServices()->Ui, Hud->GetDocument());

		for (const std::size_t i : { std::size_t{ 0 }, std::size_t{ 1 } })
		{
			const std::string side = Halves[i];
			hud.SetText(side + "/Short", GetTeam(Teams[i]).Short);
			hud.SetTextColor(side + "/Short", Rgb(Kit::OnColour(Colours[i])));
			hud.SetVisible(side + "/Hype", Rules.SuperStrikesOn());
			hud.SetBackground(side + "/Hype/Fill", Rgb(Kit::Hex(GetTeam(Teams[i]).Accent)));
			hud.SetVisible(side + "/Super ready", false);
			hud.Repeat(side + "/Card", 0);

			// The person's own stand bottom left, the others' bottom right; nobody's as home and away.
			Kitbag& bag = Bags[i];
			bag.Mine = Person == static_cast<int>(i);
			bag.Name = bag.Mine ? "Own bag" : Person >= 0 || i == 1 ? "Right bag" : "Left bag";
		}

		for (const char* name : { "Own bag", "Left bag", "Right bag" })
		{
			hud.SetVisible(name, name == Bags[0].Name || name == Bags[1].Name);
		}

		for (std::size_t i = 0; i < 2; ++i)
		{
			const std::string& name = Bags[i].Name;
			hud.SetVisible(name + "/Move", Rules.AbilitiesOn());
			hud.SetVisible(name + "/First", Rules.PowerUpsOn());
			hud.SetVisible(name + "/Second", Rules.PowerUpsOn());

			for (const char* tile : { "/Move/Fill", "/First/Fill", "/Second/Fill" })
			{
				hud.SetBackground(name + tile, Rgb(Colours[i], 0.85f));
			}
		}

		for (const char* name : { "Player", "Receiver", "Out of view", "Advantage", "Training", "Hint", "Skip" })
		{
			hud.SetVisible(name, false);
		}

		const bool map = pitch.HalfLength >= 27.0f;
		hud.SetVisible("Map", map);

		if (map)
		{
			// The prefab has the map's place and width; its height is the pitch's.
			MapHalf = { pitch.HalfLength, pitch.HalfWidth };
			Kit::Style field;
			field.Width = Swim::UI::UiLength::Percent(1.0f);
			field.Height = Swim::UI::UiLength::Pixels(MapWidth * MapHalf.y / MapHalf.x);
			field.Flow = Swim::UI::UiFlow::Overlay;
			const Kit::Node on = Drawn.Box(hud.Find("Map"), field);

			const auto dot = [&](float size, std::uint32_t colour)
			{
				Kit::Style one = Kit::Pin(0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f);
				one.Width = one.Height = Swim::UI::UiLength::Pixels(size);
				one.CornerRadius = size * 0.5f;
				one.BorderWidth = 1.5f;
				one.BorderColor = Swim::UI::UiSrgbHex(Kit::Ink);
				one.Background = Swim::UI::UiSrgbHex(colour);
				return Drawn.Box(on, one);
			};

			for (int i = 0; i < MaxPlayers; ++i)
			{
				Dots[static_cast<std::size_t>(i)] = dot(12.0f, TeamOf(i) == 1 && Art::KitsClash(Teams[0], Teams[1]) ? 0xf4f0e6 : Colours[static_cast<std::size_t>(TeamOf(i))]); // The visitors change shirts, here too.
			}

			BallDot = dot(9.0f, 0xd6ff2e);
		}

		Hints.Build(scene, *Hud, "Hint/Prompts", 34.0f);
		SkipWalk.Build(scene, *Hud, "Skip/Prompts", 34.0f);
		StripPrompt.Build(scene, *Channels, "Prompts", 34.0f);
		MeterPrompt.Build(scene, *Super, "Prompts", 46.0f);
		SkipReplay.Build(scene, *Replay, "Prompts", 34.0f);
	}

	// --- The score. -------------------------------------------------------------------------

	void StrikersHud::Parts::UpdateBug(const Match& match, const MatchSnapshot& shown, float dt)
	{
		UiView& hud = Hud->GetView();

		for (const int t : { 0, 1 })
		{
			const auto i = static_cast<std::size_t>(t);
			const std::string name = Halves[i];
			Side& side = Sides[i];
			Paints.Set(hud, name + "/Slab", Art::Piece::Slant, Colours[i]);
			Paints.Crest(hud, name + "/Crest", Teams[i]);

			if (const int goals = shown.Teams[i].Score; ScoreShown[i] != goals)
			{
				hud.SetText(name + " goals", std::to_string(goals));

				if (ScoreShown[i] >= 0)
				{
					hud.Play(name + " goal");
				}

				ScoreShown[i] = goals;
			}

			if (Rules.SuperStrikesOn())
			{
				side.Shown += (shown.Teams[i].Hype - side.Shown) * std::min(1.0f, dt * 9.0f);
				hud.SetValue(name + "/Hype", side.Shown > 0.985f ? 1.0f : side.Shown);

				if (const bool full = shown.Teams[i].Hype >= 0.999f; full != side.Full)
				{
					side.Full = full;
					hud.SetVisible(name + "/Hype/Ready", full);
					hud.SetVisible(name + "/Super ready", full);

					if (full)
					{
						hud.Play(name + " ready");
					}
				}
			}

			// Reds first, then those in the bin, then the yellows.
			const TeamStats& stats = match.Stats(t);

			if (const int key = stats.Reds * 10000 + stats.Blues * 100 + stats.Yellows; key != side.CardsShown)
			{
				side.CardsShown = key;
				const int count = std::min(stats.Reds + stats.Blues + stats.Yellows, CardPips);
				hud.Repeat(name + "/Card", static_cast<std::size_t>(count));

				for (int n = 0; n < count; ++n)
				{
					const CardColor card = n < stats.Reds ? CardColor::Red : n < stats.Reds + stats.Blues ? CardColor::Blue : CardColor::Yellow;
					hud.GetRow(name + "/Card", static_cast<std::size_t>(n)).SetBackground("", Rgb(CardHex(card)));
				}
			}
		}

		const bool sudden = shown.Half >= 3;
		const bool level = shown.Now == Phase::HalfTime || shown.Now == Phase::SuddenDeathBreak;
		hud.SetText("Clock/Period", sudden ? "SUDDEN DEATH" : !Rules.Halves ? "TIME" : shown.Half == 1 ? "1ST" : "2ND");
		hud.SetTextColor("Clock/Period", Rgb(sudden ? Kit::Red : Kit::Chalk));

		// Real time left, as an arcade clock: it is what matters. Sudden death counts up.
		const float left = std::max(0.0f, shown.ClockLeft);
		const bool extra = !sudden && !level && left <= 0.0f && shown.Added > 0.0f;
		const int seconds = static_cast<int>(sudden ? left : std::ceil(left));
		const std::string digits = std::to_string(seconds % 60);
		hud.SetText("Clock/Time", level ? "BREAK" : extra ? "ADDED" : std::to_string(seconds / 60) + ":" + (digits.size() < 2 ? "0" : "") + digits);
		const bool hurry = !sudden && !level && left < 10.0f && shown.Now == Phase::Play;
		hud.SetTextColor("Clock/Time", Rgb(hurry && std::fmod(Time, 0.5f) < 0.25f ? Kit::Red : Kit::Paper));

		if (const int advantage = shown.Now == Phase::Play ? shown.Advantage : -1; advantage != Advantage)
		{
			hud.SetVisible("Advantage", advantage >= 0);

			if (advantage >= 0)
			{
				Paints.Set(hud, "Advantage", Art::Piece::Slant, Colours[static_cast<std::size_t>(advantage & 1)]);

				if (Advantage < 0)
				{
					hud.Play("Advantage");
				}
			}

			Advantage = advantage;
		}
	}

	// --- Training. --------------------------------------------------------------------------

	void StrikersHud::Parts::UpdateArena(const ArenaScore& arena)
	{
		UiView& hud = Hud->GetView();

		if (Training != arena.On)
		{
			Training = arena.On;
			hud.SetVisible("Score", !Training);
			hud.SetVisible("Training", Training);
			VerdictWas = 1000.0f;
			StreakShown = arena.Streak;
			TallyShown = arena.Goals;
		}

		if (!Training)
		{
			return;
		}

		constexpr const char* Drills[] = { "SHOOTING", "DEFENDERS", "CROSSES", "PENALTIES" };
		const std::uint32_t colour = Colours[static_cast<std::size_t>(std::max(Person, 0))];
		Paints.Set(hud, "Drill", Art::Piece::Slant, colour);
		hud.SetTextColor("Drill/Text", Rgb(Kit::OnColour(colour)));
		hud.SetText("Drill/Text", Drills[std::clamp(arena.Drill, 0, 3)]);
		hud.SetText("Goals/Number", std::to_string(arena.Goals) + " / " + std::to_string(arena.Attempts));
		hud.SetText("Streak/Number", std::to_string(arena.Streak));
		hud.SetText("Best/Number", std::to_string(arena.Best));

		if (arena.Goals > TallyShown)
		{
			hud.Play("Scored");
		}

		if (arena.Streak > StreakShown)
		{
			hud.Play("In a row");
		}

		TallyShown = arena.Goals;
		StreakShown = arena.Streak;

		// The age starting over is a new one, the same word or not.
		if (!arena.Verdict.empty() && arena.VerdictAge < VerdictWas && arena.VerdictAge < 1.0f)
		{
			Waiting.clear();
			CalloutFor = 0.0f;
			Callout verdict;
			verdict.Big = arena.Verdict;
			verdict.Colour = arena.Verdict == "GOAL" ? Kit::Lime : arena.Verdict == "SAVED" ? Kit::Sky : Kit::Red;
			verdict.Huge = true;
			verdict.Seconds = 1.0f;
			verdict.Weight = VerdictWeight;
			Say(std::move(verdict));
		}

		VerdictWas = arena.VerdictAge;
	}

	// --- Power-ups and the captain's move. --------------------------------------------------

	void StrikersHud::Parts::UpdateBag(int team, const MatchSnapshot& shown, const HudState& state)
	{
		const auto index = static_cast<std::size_t>(team);
		UiView& hud = Hud->GetView();
		Kitbag& bag = Bags[index];
		const TeamView& view = shown.Teams[index];
		// Above the strip with the other channels.
		hud.SetOffset(bag.Name, { 0.0f, state.Watching && !state.Others.empty() ? -74.0f : 0.0f });

		// What to press, over a tile, for as long as there is something to press it for.
		const auto glyph = [&](std::size_t which, const std::string& tile, Button button, bool show)
		{
			Key& key = bag.Keys[which];

			if (const int device = show ? (state.Gamepad ? 2 : 1) : 0; bag.Mine && (device != key.Device || (show && key.Stamp != PromptStamp())))
			{
				key.Device = device;
				key.Stamp = PromptStamp();
				Drawn.Remove(key.Glyph);

				if (const Kit::Node holder = hud.Find(tile + "/Key"); show && holder)
				{
					key.Glyph = MakeGlyph(Drawn, holder, button, state.Gamepad, 30.0f);
				}
			}
		};

		if (Rules.AbilitiesOn())
		{
			const std::string tile = bag.Name + "/Move";
			const bool ready = view.Ability >= 0.999f;
			hud.SetValue(tile + "/Box", ready ? 1.0f : view.Ability);
			hud.SetBorderColor(tile + "/Box", ready ? Rgb(Kit::Lime) : Rgb(Kit::Paper, 0.28f));
			Paints.Set(hud, tile + "/Icon", Art::AbilityIcon(GetTeam(Teams[index]).Ability), ready ? Kit::Paper : Kit::Chalk, ready ? 1.0f : 0.75f);
			glyph(0, tile, Button::Ability, ready);

			if (ready && !bag.Ready)
			{
				hud.Play(bag.Name + " ready");
			}

			bag.Ready = ready;
		}

		if (!Rules.PowerUpsOn())
		{
			return;
		}

		for (std::size_t p = 0; p < PowerSlots; ++p)
		{
			const std::string slot = p == 0 ? "First" : "Second";
			const std::string tile = bag.Name + "/" + slot;
			const int what = static_cast<int>(view.Powers[p]);

			if (what)
			{
				Paints.Set(hud, tile + "/Icon", Art::PowerIcon(view.Powers[p]), Kit::Paper);
			}

			if (bag.Powers[p] != what)
			{
				bag.Powers[p] = what;
				hud.SetVisible(tile + "/Icon", what != 0);
				hud.SetBorderColor(tile + "/Box", what && p == 0 ? Rgb(Kit::Lime) : Rgb(Kit::Paper, what ? 0.7f : 0.28f));
				hud.SetValue(tile + "/Box", what ? 1.0f : 0.0f);

				if (what)
				{
					hud.Play(bag.Name + " " + slot);
				}
			}

			glyph(1 + p, tile, p == 0 ? Button::Power : Button::Swap, what != 0);
		}
	}

	// --- Over the players. ------------------------------------------------------------------

	void StrikersHud::Parts::UpdateMarkers(const MatchSnapshot& shown, const HudState& state)
	{
		UiView& hud = Hud->GetView();
		const glm::vec2 page = SizeOf(*Hud);
		int player = -1;
		int receiver = -1;

		if (!state.Watching && (shown.Now == Phase::Play || shown.Now == Phase::SetPiece || shown.Now == Phase::Stoppage || shown.Now == Phase::KickOff))
		{
			for (int i = 0; i < MaxPlayers; ++i)
			{
				const PlayerView& view = shown.Players[static_cast<std::size_t>(i)];
				player = view.Active && view.Controlled ? i : player;
				receiver = view.Active && view.MarkedReceiver ? i : receiver;
			}
		}

		// A player's marker goes with the head, whatever the window's size.
		const auto place = [&](const char* marker, int who) -> bool
		{
			bool behind = false;
			const auto at = Project(state.ViewProjection, state.Heads[static_cast<std::size_t>(who)] + glm::vec3(0.0f, 0.25f, 0.0f), &behind);
			const bool in = at && !behind && at->x > 0.012f && at->x < 0.988f && at->y > 0.03f && at->y < 0.99f;
			hud.SetVisible(marker, in);

			if (in)
			{
				hud.SetOffset(marker, *at * page);
			}

			return in;
		};

		if (receiver < 0 || receiver == player)
		{
			hud.SetVisible("Receiver", false);
		}
		else
		{
			place("Receiver", receiver);
		}

		if (player < 0)
		{
			hud.SetVisible("Player", false);
			hud.SetVisible("Out of view", false);
			TagPlayer = -1;
			return;
		}

		const PlayerView& me = shown.Players[static_cast<std::size_t>(player)];
		const std::uint32_t colour = Colours[static_cast<std::size_t>(TeamOf(player))];
		const bool in = place("Player", player);
		Paints.Set(hud, "Player/Arrow", Art::Icon::Chevron, colour);

		if (TagPlayer != player)
		{
			TagPlayer = player;
			hud.SetText("Player/Name", NameOf(player));
			hud.Play("Player");
		}

		const bool charging = in && CurrentSession().PowerBar && me.Charge > 0.01f;
		hud.SetVisible("Charge", charging);

		if (charging)
		{
			hud.SetValue("Charge", me.Charge);
			hud.SetBackground("Charge/Fill", Rgb(me.Charge > 0.92f ? Kit::Red : Kit::Mix(Kit::Lime, Kit::Amber, me.Charge)));
		}

		// Only once there is something to tell.
		const bool tired = me.Stamina < 0.97f;
		hud.SetVisible("Stamina", tired);

		if (tired)
		{
			hud.SetValue("Stamina", me.Stamina);
			hud.SetBackground("Stamina/Fill", Rgb(me.Stamina < 0.25f ? Kit::Red : Kit::Paper));
		}

		hud.SetVisible("Out of view", !in);

		if (!in)
		{
			bool behind = false;
			glm::vec2 at = Project(state.ViewProjection, state.Heads[static_cast<std::size_t>(player)], &behind).value_or(glm::vec2(0.5f, 1.5f)) - 0.5f;
			at = behind ? glm::vec2(-at.x, std::abs(at.y) + 1.0f) : at;
			const bool sideways = std::abs(at.x) >= std::abs(at.y);
			const Art::Icon arrow = sideways ? (at.x > 0.0f ? Art::Icon::Arrow : Art::Icon::ArrowLeft) : (at.y < 0.0f ? Art::Icon::ArrowUp : Art::Icon::ArrowDown);
			hud.SetOffset("Out of view", glm::vec2(std::clamp(at.x + 0.5f, 0.035f, 0.965f), std::clamp(at.y + 0.5f, 0.14f, 0.94f)) * page);
			Paints.Set(hud, "Out of view", arrow, colour);
		}
	}

	// --- The big pitches' map. --------------------------------------------------------------

	void StrikersHud::Parts::UpdateMap(const MatchSnapshot& shown, const HudState& state)
	{
		if (MapHalf.x <= 0.0f)
		{
			return;
		}

		Hud->GetView().SetOffset("Map", { 0.0f, state.Watching && !state.Others.empty() ? -72.0f : 0.0f });
		const auto put = [&](Kit::Node dot, const glm::vec3& at)
		{
			Drawn.SetAnchor(dot, std::clamp(at.x / MapHalf.x * 0.5f + 0.5f, 0.0f, 1.0f), std::clamp(at.z / MapHalf.y * 0.5f + 0.5f, 0.0f, 1.0f));
		};

		for (int i = 0; i < MaxPlayers; ++i)
		{
			const PlayerView& view = shown.Players[static_cast<std::size_t>(i)];
			const Kit::Node dot = Dots[static_cast<std::size_t>(i)];
			const bool there = view.Active && view.Doing != Action::Off && SlotOf(i) < shown.PlayersPerTeam;
			Drawn.SetVisible(dot, there);

			if (!there)
			{
				continue;
			}

			put(dot, view.Position);
			auto style = Drawn.Doc().GetStyle(dot);

			if (const float width = view.Controlled ? 3.5f : 1.5f; style.BorderWidth != width)
			{
				style.BorderWidth = width;
				style.BorderColor = Swim::UI::UiSrgbHex(view.Controlled ? 0xffffff : Kit::Ink);
				style.Width = style.Height = Swim::UI::UiLength::Pixels(view.Controlled ? 17.0f : 12.0f);
				style.CornerRadius = style.Width.Value * 0.5f;
				Drawn.Doc().SetStyle(dot, style);
			}
		}

		put(BallDot, shown.Ball.Position);
	}

	// --- The super strike's two stops. ------------------------------------------------------

	void StrikersHud::Parts::UpdateMeter(const MatchSnapshot& shown, const HudState& state)
	{
		const SuperMeter& super = shown.Super;
		const bool on = super.On && super.Stage < 2 && !state.Replay;
		UiView& meter = Super->GetView();

		if (on != MeterOn)
		{
			MeterOn = on;
			MeterStage = -1;
			Super->SetVisible(on);

			if (on)
			{
				meter.Show();
			}
		}

		if (!on)
		{
			return;
		}

		const float width = SizeOf(*Super, "Bar/Track").x;

		if (MeterStage != super.Stage)
		{
			MeterStage = super.Stage;
			meter.SetText("Title", super.Stage == 0 ? "POWER" : "AIM");
			meter.Play("Stage");
			meter.SetVisible("Stopped", super.Stage > 0);
		}

		const bool mine = Person >= 0 && super.Player >= 0 && TeamOf(super.Player) == Person && !state.Watching;
		MeterPrompt.Set(mine ? std::vector<PromptRow::Item>{ { Button::Shoot, "STOP IT IN THE GREEN" } } : std::vector<PromptRow::Item>{}, state.Gamepad);
		PutAt(meter, "Stopped", { width * super.Power, 0.0f });
		PutAt(meter, "Green", { width * super.SweetFrom, 0.0f });
		meter.SetWidth("Green", width * (super.SweetTo - super.SweetFrom));
		PutAt(meter, "Needle", { width * std::clamp(super.Needle, 0.0f, 1.0f), 0.0f });
		const bool in = super.Needle >= super.SweetFrom && super.Needle <= super.SweetTo;
		meter.SetBackground("Needle", Rgb(in ? Kit::Red : 0xffffffu));
	}

	// --- What just happened. ----------------------------------------------------------------

	void StrikersHud::Parts::Say(Callout callout)
	{
		// In training only the verdict counts.
		if (Training && callout.Weight != VerdictWeight)
		{
			return;
		}

		if (!CurrentSession().Commentary && callout.Weight < 5)
		{
			return;
		}

		// A light one with others in front of it would be old news by its turn.
		if (callout.Weight < 3 && (CalloutFor > 0.0f || !Waiting.empty()))
		{
			return;
		}

		if (callout.Weight > CalloutWeight)
		{
			CalloutFor = 0.0f;
			std::erase_if(Waiting, [&](const Callout& other) { return other.Weight < callout.Weight; });
		}

		if (Waiting.size() < 3)
		{
			Waiting.push_back(std::move(callout));
		}
	}

	void StrikersHud::Parts::UpdateCallouts(const HudState& state, float dt)
	{
		if (state.Replay)
		{
			Waiting.clear();
			CalloutFor = 0.0f;
			CalloutWeight = 0;
			Callouts->SetVisible(CalloutUp = false);
			return;
		}

		UiView& view = Callouts->GetView();
		const float before = CalloutFor;
		CalloutFor = std::max(0.0f, CalloutFor - dt);

		if (CalloutUp && before >= 0.14f && CalloutFor < 0.14f)
		{
			view.Hide();
		}

		if (CalloutFor > 0.0f)
		{
			return;
		}

		CalloutWeight = 0;

		if (Waiting.empty())
		{
			if (CalloutUp)
			{
				Callouts->SetVisible(CalloutUp = false);
			}

			return;
		}

		const Callout now = std::move(Waiting.front());
		Waiting.pop_front();
		CalloutFor = now.Seconds;
		CalloutWeight = now.Weight;
		CalloutUp = true;
		const std::string box = now.Huge ? "Goal" : "Shout";
		view.SetVisible("Goal", now.Huge);
		view.SetVisible("Shout", !now.Huge);
		view.SetVisible(box + "/Card", now.Card != CardColor::None); // Held up beside the word.
		Paint(view, box + "/Word", Art::Piece::Strip, now.Colour);
		Paint(view, box + "/Card", Art::Icon::Card, CardHex(now.Card));
		view.SetText(box + "/Word/Text", now.Big);
		view.SetTextColor(box + "/Word/Text", Rgb(Kit::OnColour(now.Colour)));
		view.SetVisible(box + "/Line", !now.Small.empty());
		view.SetText(box + "/Line/Text", now.Small);
		Callouts->SetVisible(true);
		view.Show();
	}

	// --- Hints. -----------------------------------------------------------------------------

	void StrikersHud::Parts::UpdateHints(const Match& match, const MatchSnapshot& shown, const HudState& state, float dt)
	{
		std::string title;
		std::vector<PromptRow::Item> items;
		const bool plays = !state.Watching && !state.Replay && Person >= 0 && match.Setup().Controls[static_cast<std::size_t>(Person)] == Control::Person;

		if (state.Replay || state.Paused || BoardUp)
		{
			// Nothing to press that is not said elsewhere.
		}
		else if (shown.Now == Phase::WalkOn && shown.PhaseTime > 0.8f)
		{
			items = { { Button::Confirm, "SKIP" } };
		}
		else if ((shown.Now == Phase::Stoppage || shown.Now == Phase::Goal || shown.Now == Phase::HalfTime) && shown.PhaseTime > 0.7f && !match.Over())
		{
			items = { { Button::Confirm, "SKIP" } };
		}
		else if (shown.Now == Phase::SetPiece && plays && shown.DeadTeam == Person)
		{
			title = Kit::Upper(RestartName(shown.Dead));

			switch (shown.Dead)
			{
			case Restart::Penalty:
				items = { { Button::Move, "AIM" }, { Button::Shoot, "HOLD AND LET GO" } };
				break;
			case Restart::FreeKick:
				items = { { Button::Move, "AIM" }, { Button::Shoot, "SHOOT" }, { Button::Lob, "CROSS" }, { Button::Pass, "SHORT" } };
				break;
			case Restart::Corner:
				items = { { Button::Move, "AIM" }, { Button::Lob, "CROSS" }, { Button::Pass, "SHORT" } };
				break;
			default:
				items = { { Button::Move, "AIM" }, { Button::Pass, "PASS" }, { Button::Lob, "LONG" } };
				break;
			}
		}
		else if (shown.Now == Phase::SetPiece && shown.Dead == Restart::Penalty && plays)
		{
			title = "PENALTY AGAINST YOU";
			items = { { Button::Move, "CHOOSE A SIDE AND DIVE" } };
		}
		else if (shown.Now == Phase::Play && plays && CurrentSession().Prompts && TagPlayer >= 0)
		{
			const PlayerView& me = shown.Players[static_cast<std::size_t>(TagPlayer)];
			const TeamView& side = shown.Teams[static_cast<std::size_t>(Person)];
			const bool ours = shown.Ball.Owner >= 0 && TeamOf(shown.Ball.Owner) == Person;
			const bool near = std::abs(match.Field().AttackX(Person) - me.Position.x) < match.Field().HalfLength * 0.75f;

			// The rare things first: what is ready and has not been tried much.
			if (me.HasBall && near && side.Hype >= 0.999f && Rules.SuperStrikesOn())
			{
				items = { { Button::Shoot, "HOLD FOR A SUPER STRIKE" } };
			}
			else if (side.Ability >= 0.999f && Rules.AbilitiesOn() && !Knows(Lesson::Ability))
			{
				items = { { Button::Ability, Kit::Upper(GetTeam(Teams[static_cast<std::size_t>(Person)]).AbilityName) } };
			}
			else if (side.Powers[0] != PowerUp::None && !Knows(Lesson::Power))
			{
				items = { { Button::Power, Kit::Upper(PowerName(side.Powers[0])) } };
			}
			else if (me.HasBall && near && !Knows(Lesson::Shoot))
			{
				items = { { Button::Shoot, "SHOOT, HOLD FOR POWER" }, { Button::Chip, "HELD: CHIP" }, { Button::Driven, "HELD: DRIVEN" } };
			}
			else if (me.HasBall && !Knows(Lesson::Attack))
			{
				items = { { Button::Pass, "PASS" }, { Button::Through, "THROUGH" }, { Button::Lob, "CROSS" }, { Button::Sprint, "SPRINT" } };
			}
			else if (me.HasBall && !Knows(Lesson::Skill))
			{
				items = { { Button::Skill, state.Gamepad ? "SKILL MOVES" : "SKILL MOVE, THE WAY YOU RUN" } };
			}
			else if (!ours && !Knows(Lesson::Defend))
			{
				items = { { Button::Tackle, "TACKLE" }, { Button::Slide, "SLIDE" }, { Button::Hit, "BIG HIT" }, { Button::Driven, "SECOND PLAYER" }, { Button::Switch, "SWITCH" } };
			}
		}

		// They stay a moment, so that quick changes of the ball do not flicker.
		std::string key = title;

		for (const auto& item : items)
		{
			key += '|' + item.Text;
		}

		UiView& hud = Hud->GetView();
		HintShown += dt;

		if (key != HintKey && (HintShown > 0.7f || !title.empty() || items.empty()))
		{
			HintKey = key;
			HintShown = 0.0f;

			if (!items.empty())
			{
				HintItems = items;
				hud.SetVisible("Hint/Title", !title.empty());
				hud.SetText("Hint/Title", title);
			}
		}

		HintOpacity = std::clamp(HintOpacity + (HintKey.empty() ? -dt : dt) / 0.15f, 0.0f, 1.0f);
		// Out of the captains' names while they walk on, and off whoever is looked at: in the corner.
		const bool walk = shown.Now == Phase::WalkOn || (HintItems.size() == 1 && HintItems[0].Text == "SKIP");
		hud.SetVisible("Hint", HintOpacity > 0.0f && !walk);
		hud.SetVisible("Skip", HintOpacity > 0.0f && walk);
		hud.SetOpacity("Hint", HintOpacity);
		hud.SetOpacity("Skip", HintOpacity);
		(walk ? SkipWalk : Hints).Set(HintItems, state.Gamepad);
		// Over the map, over the broadcast's strip.
		const float map = MapHalf.x > 0.0f ? MapWidth * MapHalf.y / MapHalf.x + 16.0f : 0.0f;
		hud.SetOffset("Hint", { 0.0f, -map - (state.Watching && !state.Others.empty() ? 74.0f : 0.0f) });
	}

	// --- A goal again. ----------------------------------------------------------------------

	void StrikersHud::Parts::UpdateReplay(const Match& match, const HudState& state, float dt)
	{
		UiView& view = Replay->GetView();

		if (state.Replay != InReplay)
		{
			InReplay = state.Replay;
			const auto& goals = match.Goals();
			const bool foul = state.Culprit >= 0;
			view.SetVisible("Scorer", InReplay && (foul || !goals.empty()));

			if (!InReplay)
			{
				view.Hide([this] { Replay->SetVisible(false); });
			}
			else
			{
				if (foul)
				{
					const auto side = static_cast<std::size_t>(TeamOf(state.Culprit));
					Paint(view, "Scorer/Name", Art::Piece::Strip, Colours[side]);
					PaintCrest(view, "Scorer/Crest", Teams[side]);
					view.SetText("Scorer/Name/Text", NameOf(state.Culprit));
					view.SetTextColor("Scorer/Name/Text", Rgb(Kit::OnColour(Colours[side])));
					const char* what = state.Card == CardColor::Red ? "SENT OFF" : state.Card == CardColor::Blue ? "SIN BIN" : state.Card == CardColor::Yellow ? "BOOKED" : "FOUL";
					view.SetText("Scorer/Goal/Text", std::string(what) + (state.Victim >= 0 ? "   FOR A FOUL ON " + NameOf(state.Victim) : ""));
				}
				else if (!goals.empty())
				{
					// Whose it was, standing on the lower bar.
					const GoalRecord& goal = goals.back();
					const auto side = static_cast<std::size_t>(goal.Team & 1);
					Paint(view, "Scorer/Name", Art::Piece::Strip, Colours[side]);
					PaintCrest(view, "Scorer/Crest", Teams[side]);
					view.SetText("Scorer/Name/Text", goal.Player >= 0 ? NameOf(goal.Player) : std::string("OWN GOAL"));
					view.SetTextColor("Scorer/Name/Text", Rgb(Kit::OnColour(Colours[side])));
					std::string text = Kit::Minute(goal.Minute);
					text += goal.Own ? "   OWN GOAL" : goal.Super ? "   SUPER STRIKE" : "";
					text += goal.Worth > 1 ? "   COUNTS " + std::to_string(goal.Worth) : "";
					text += goal.Assist >= 0 && !goal.Own ? "   SET UP BY " + NameOf(goal.Assist) : "";
					view.SetText("Scorer/Goal/Text", text);
				}

				Replay->SetVisible(true);
				view.Show();
			}
		}

		Open = std::clamp(Open + (InReplay ? -dt / 0.12f : dt / 0.2f), 0.0f, 1.0f);

		for (UiPage* page : { Hud.get(), Third.get(), Board.get(), Callouts.get() })
		{
			page->GetView().SetOpacity("", Open);
		}

		if (InReplay)
		{
			SkipReplay.Set({ { Button::Confirm, "SKIP" } }, state.Gamepad);
		}
	}

	// --- The broadcast. ---------------------------------------------------------------------

	void StrikersHud::Parts::UpdateStrip(const HudState& state)
	{
		StripUp = state.Watching && (!state.Others.empty() || !state.Channel.empty()) && !state.Replay;
		Channels->SetVisible(StripUp);

		if (!StripUp)
		{
			return;
		}

		UiView& view = Channels->GetView();
		// The one on screen is always among those that fit.
		std::size_t first = 0;

		for (std::size_t i = 0; i < state.Others.size(); ++i)
		{
			first = state.Others[i].Current && i >= MaxChannels ? i - MaxChannels + 1 : first;
		}

		const std::size_t count = std::min<std::size_t>(state.Others.size() - first, MaxChannels);
		std::string key = state.Channel;

		for (const ChannelScore& one : state.Others)
		{
			key += '|' + std::to_string(one.Home) + '-' + std::to_string(one.Away) + (one.Current ? "*" : "");
		}

		const bool fresh = key != StripKey;
		StripKey = std::move(key);
		view.SetVisible("Channel", !state.Channel.empty());
		view.SetText("Channel/Name", state.Channel);
		view.Repeat("Match", count);

		for (std::size_t c = 0; c < count; ++c)
		{
			const ChannelScore& one = state.Others[first + c];
			UiView& row = view.GetRow("Match", c);
			row.SetText("Goals", std::to_string(one.HomeGoals) + " - " + std::to_string(one.AwayGoals));
			row.SetText("Minute", one.Over ? "FT" : Kit::Minute(one.Minute));

			if (fresh)
			{
				row.SetBackground("", one.Current ? Rgb(Kit::Lime) : Rgb(Kit::Ink, 0.8f));
				row.SetTextColor("Goals", Rgb(one.Current ? Kit::Ink : Kit::Paper));
				row.SetTextColor("Minute", Rgb(one.Current ? Kit::Ink : Kit::Chalk));
				PaintCrest(row, "Home", one.Home);
				PaintCrest(row, "Away", one.Away);
			}
		}

		StripPrompt.Set(state.Others.size() > 1 ? std::vector<PromptRow::Item>{ { Button::PageLeft, "CHANNEL", true } } : std::vector<PromptRow::Item>{}, state.Gamepad);
	}

	void StrikersHud::Parts::ShowThird(const char* which, float seconds)
	{
		UiView& view = Third->GetView();

		for (const char* name : { "Teams", "Captain", "Fact" })
		{
			view.SetVisible(name, std::string_view(name) == which);
		}

		Third->SetVisible(true);
		view.Show();
		ThirdFor = seconds;
	}

	void StrikersHud::Parts::UpdateThird(const Match& match, const MatchSnapshot& shown, const HudState& state, float dt)
	{
		UiView& view = Third->GetView();

		if (ThirdFor > 0.0f)
		{
			const float before = ThirdFor;
			ThirdFor -= dt;

			if (before > 0.2f && ThirdFor <= 0.2f)
			{
				view.Hide();
			}
			else if (ThirdFor <= 0.0f)
			{
				Third->SetVisible(false);
			}
		}

		// Who meets whom, and where, while they walk on.
		if (shown.Now == Phase::WalkOn && ThirdFor <= 0.0f && Was == Phase::WalkOn && shown.PhaseTime > 0.3f && shown.PhaseTime < 1.2f)
		{
			Boards::FillScore(view, Teams, { -1, -1 }, 1240.0f);
			const StadiumInfo& ground = GetStadium(match.Setup().Stadium);
			view.SetText("Ground/Text", Kit::Upper(ground.Name) + "   " + Kit::Upper(ground.Place));
			ShowThird("Teams", WalkOnGround - 0.8f);
			WalkCard = 0;
		}

		// Then the captains, one after the other, as long as the camera has them (MatchCamera's walk-on).
		if (const int card = shown.Now != Phase::WalkOn || shown.PhaseTime < WalkOnCaptains + 0.1f || shown.PhaseTime > WalkOnPlaces ? 0 : shown.PhaseTime < WalkOnCaptains + WalkOnCaptain ? 1 : 2; card != WalkCard && card > 0)
		{
			WalkCard = card;
			const auto side = static_cast<std::size_t>(card - 1);
			const TeamInfo& team = GetTeam(Teams[side]);
			Paint(view, "Captain/Name", Art::Piece::Strip, Colours[side]);
			view.SetText("Captain/Name/Text", Kit::Upper(team.Captain));
			view.SetTextColor("Captain/Name/Text", Rgb(Kit::OnColour(Colours[side])));
			view.SetText("Captain/Epithet/Text", team.Epithet);
			ShowThird("Captain", 1.55f);
		}

		if (!state.Watching || shown.Now != Phase::Play || ThirdFor > 0.0f)
		{
			return;
		}

		NextStat -= dt;

		if (NextStat > 0.0f)
		{
			return;
		}

		NextStat = 26.0f;
		const TeamStats& a = match.Stats(0);
		const TeamStats& b = match.Stats(1);

		struct Fact
		{
			const char* Label;
			std::string Left, Right;
			bool Worth;
		};

		const float ball = a.Possession + b.Possession;
		const std::array<Fact, 5> facts{ {
			{ "SHOTS", std::to_string(a.Shots), std::to_string(b.Shots), a.Shots + b.Shots > 1 },
			{ "POSSESSION", Kit::Number(ball > 0 ? 100.0f * a.Possession / ball : 50.0f) + "%", Kit::Number(ball > 0 ? 100.0f * b.Possession / ball : 50.0f) + "%", ball > 10.0f },
			{ "TACKLES WON", std::to_string(a.Tackles), std::to_string(b.Tackles), a.Tackles + b.Tackles > 2 },
			{ "BIG HITS", std::to_string(a.BigHits), std::to_string(b.BigHits), a.BigHits + b.BigHits > 2 },
			{ "EXPECTED GOALS", Kit::Number(a.ExpectedGoals, 2), Kit::Number(b.ExpectedGoals, 2), a.ExpectedGoals + b.ExpectedGoals > 0.4f },
		} };

		for (std::size_t tries = 0; tries < facts.size(); ++tries)
		{
			const Fact& fact = facts[static_cast<std::size_t>(StatTurn++) % facts.size()];

			if (!fact.Worth)
			{
				continue;
			}

			view.SetText("What/Text", fact.Label);

			for (const std::size_t i : { std::size_t{ 0 }, std::size_t{ 1 } })
			{
				const std::string plate = i == 0 ? "Fact/Left" : "Fact/Right";
				Paint(view, plate, Art::Piece::Slant, Colours[i]);
				PaintCrest(view, plate + "/Crest", Teams[i]);
				view.SetText(plate + "/Number", i == 0 ? fact.Left : fact.Right);
				view.SetTextColor(plate + "/Number", Rgb(Kit::OnColour(Colours[i])));
			}

			ShowThird("Fact", 4.5f);
			break;
		}
	}

	// --- Half time and full time. -----------------------------------------------------------

	void StrikersHud::Parts::UpdateBoard(const Match& match, const MatchSnapshot& shown, const HudState& state)
	{
		const bool want = !state.Replay && (shown.Now == Phase::HalfTime || shown.Now == Phase::SuddenDeathBreak || shown.Now == Phase::FullTime) && shown.PhaseTime > 1.1f && CalloutFor <= 0.0f;

		if (want == BoardUp && (!want || BoardPhase == shown.Now))
		{
			return;
		}

		BoardUp = want;
		BoardPhase = shown.Now;
		Board->SetVisible(want);

		if (want)
		{
			UiView& view = Board->GetView();
			view.SetText("Title/Text", shown.Now == Phase::FullTime ? "FULL TIME" : shown.Now == Phase::HalfTime ? "HALF TIME" : "NEXT GOAL WINS");
			Boards::FillScore(view, Teams, match.Score(), 980.0f);
			Boards::FillGoals(view, Teams, match.Goals(), 5, false);
			Boards::FillStats(view, Teams, { match.Stats(0), match.Stats(1) }, 940.0f, 7);
			view.Show();
		}
	}

	// --- All of it. -------------------------------------------------------------------------

	void StrikersHud::Build(Engine::Scene& scene, const Match& match)
	{
		Destroy(scene);

		if (auto* render = scene.GetRenderServices(); !render || !render->Ui)
		{
			return;
		}

		parts = std::make_unique<Parts>();
		Parts& p = *parts;
		const MatchSetup& setup = match.Setup();
		p.Teams = setup.Teams;
		p.Colours = Kit::MatchColours(setup.Teams[0], setup.Teams[1]);
		p.Rules = setup.Rules;
		const Session& session = CurrentSession();
		p.Person = setup.Controls[0] == Control::Person ? 0 : setup.Controls[1] == Control::Person ? 1 : -1;

		// Coached, or on autopilot: still somebody's.
		if (p.Person < 0 && session.Mode != PlayMode::Watch)
		{
			p.Person = session.Mode == PlayMode::Cup ? (setup.Teams[0] == session.Cup.Player() ? 0 : setup.Teams[1] == session.Cup.Player() ? 1 : -1) : session.PlayerAway ? 1 : 0;
		}

		p.SetUp(scene, match.Field());
	}

	void StrikersHud::Destroy(Engine::Scene&) { parts.reset(); }

	void StrikersHud::Update(Engine::Scene& scene, const Match& match, const MatchSnapshot& shown, const HudState& state, float realDt)
	{
		if (!parts)
		{
			return;
		}

		Parts& p = *parts;
		UiView& hud = p.Hud->GetView();
		p.Drawn.Update();
		p.Hud->SetVisible(!state.Paused);

		if (state.Paused)
		{
			for (UiPage* page : p.Pages()) // The wipe waits as well.
			{
				page->SetVisible(false);
			}

			return;
		}

		p.Third->SetVisible(p.ThirdFor > 0.0f);
		p.Board->SetVisible(p.BoardUp);
		p.Callouts->SetVisible(p.CalloutUp);
		p.Super->SetVisible(p.MeterOn);
		p.Song->SetVisible(p.SongUp);
		p.Replay->SetVisible(p.InReplay || p.Replay->GetView().IsMoving());

		// Inside the picture where that is narrower or lower than the window.
		const glm::vec2 bars = Engine::GameGraphics::PictureInset(scene);

		for (UiPage* page : p.Pages())
		{
			SetInset(*page, bars);
		}

		p.Rules = match.Setup().Rules;
		p.Time += realDt;
		p.UpdateReplay(match, state, realDt);

		if (!state.Replay)
		{
			p.UpdateArena(state.Arena);
			p.UpdateBug(match, shown, realDt);
			p.UpdateBag(0, shown, state);
			p.UpdateBag(1, shown, state);
			p.UpdateMarkers(shown, state);
			p.UpdateMap(shown, state);
			p.UpdateThird(match, shown, state, realDt);

			if (const bool was = p.BoardUp; p.UpdateBoard(match, shown, state), p.BoardUp && !was)
			{
				Kit::PlayUi(scene, "board_slam");
			}

			// Gauges have no business in a walk-on or under the board, nor beside the super strike;
			// nor has a score before there is a match.
			const float gauges = p.BoardUp || shown.Now == Phase::WalkOn || shown.Super.On ? 0.0f : 1.0f;
			hud.SetVisible("Score", !p.Training && shown.Now != Phase::WalkOn);
			p.BugOpacity = std::clamp(p.BugOpacity + (p.BoardUp ? -realDt : realDt) / 0.12f, 0.0f, 1.0f);
			hud.SetOpacity("Score", p.BugOpacity);
			const auto follow = [&](const std::string& name, float& now, float wanted)
			{
				now += (wanted - now) * std::min(1.0f, realDt * 14.0f);
				now = std::abs(wanted - now) < 0.004f ? wanted : now;
				hud.SetOpacity(name, now);
			};
			follow(p.Bags[0].Name, p.Bags[0].Opacity, gauges);
			follow(p.Bags[1].Name, p.Bags[1].Opacity, gauges);
			follow("Map", p.MapOpacity, state.Near ? 0.0f : gauges);
		}

		p.UpdateMeter(shown, state);
		p.UpdateCallouts(state, realDt);
		p.UpdateHints(match, shown, state, realDt);
		p.UpdateStrip(state);
		// The board makes room for the channels, whichever of them came first.
		p.Board->GetView().SetOffset("Board", { 0.0f, p.StripUp ? -44.0f : 0.0f });
		p.Was = shown.Now;

		// The song, for a few seconds after it began.
		const bool song = !state.Song.empty() && state.SongAge < 5.0f && !state.Replay;

		if (song != p.SongUp || (song && p.SongShown != state.Song))
		{
			p.SongUp = song;
			p.SongShown = state.Song;
			p.Song->SetVisible(song);

			if (song)
			{
				const std::string name = Kit::Upper(state.Song);
				p.Song->GetView().SetText("Name", name.size() > 44 ? name.substr(0, 42) + "..." : name);
				p.Song->GetView().Show();
			}
		}

		if (p.WipeFor >= 0.0f)
		{
			p.WipeFor += realDt;
			p.Wipe->SetVisible(true);

			if (p.WipeFor >= WipeSeconds && p.Covered)
			{
				p.Wipe->GetView().Hide();
				const auto then = std::exchange(p.Covered, nullptr);
				then();

				if (!parts)
				{
					return; // It took all of this away.
				}
			}
			else if (p.WipeFor >= WipeSeconds * 2.0f + 0.1f)
			{
				p.WipeFor = -1.0f;
				p.Wipe->SetVisible(false);
			}
		}

		for (UiPage* page : p.Pages())
		{
			page->Update(realDt);
		}
	}

	void StrikersHud::Wipe(std::function<void()> covered)
	{
		if (!parts)
		{
			covered(); // Nobody looks.
			return;
		}

		Parts& p = *parts;
		p.Covered = std::move(covered);
		p.WipeFor = 0.0f;
		UiView& view = p.Wipe->GetView();
		Paint(view, "Home", Art::Piece::Slant, p.Colours[0]);
		Paint(view, "Away", Art::Piece::Slant, p.Colours[1]);
		const int club = p.Teams[static_cast<std::size_t>(std::clamp(p.Lately, 0, 1))];
		Paint(view, "Ink/Emblem", Art::Mascot(club), Kit::CrestColours(club)[1]);
		p.Wipe->SetVisible(true);
		view.Show();
	}

	bool StrikersHud::Wiping() const { return parts && parts->WipeFor >= 0.0f; }

	void StrikersHud::OnEvent(const MatchEvent& event, const Match& match)
	{
		if (!parts || !parts->Hud)
		{
			return;
		}

		Parts& p = *parts;
		const auto name = [&](int player) { return player >= 0 && player < MaxPlayers ? p.NameOf(player) : std::string(); };
		const auto colour = [&](int team) { return team >= 0 ? p.Colours[static_cast<std::size_t>(team & 1)] : Kit::Paper; };
		const bool mine = event.Team >= 0 && event.Team == p.Person;

		switch (event.Kind)
		{
		case MatchEventKind::Pass:
		case MatchEventKind::PerfectPass:
		case MatchEventKind::Lob:
			if (mine)
			{
				Learn(Lesson::Attack);
			}

			break;
		case MatchEventKind::Shot:
			if (mine)
			{
				Learn(Lesson::Shoot);
			}

			break;
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
		{
			p.Lately = event.Team;
			const auto& goals = match.Goals();
			const bool own = !goals.empty() && goals.back().Own;
			const bool super = !goals.empty() && goals.back().Super;
			const int worth = static_cast<int>(event.Value + 0.5f);
			int count = 0;

			for (const GoalRecord& goal : goals)
			{
				count += !goal.Own && event.Player >= 0 && goal.Player == event.Player ? 1 : 0;
			}

			std::string small = name(event.Player);
			small += own ? "" : count == 2 ? "  THE SECOND" : count == 3 ? "  HAT-TRICK" : count > 3 ? "  NUMBER " + std::to_string(count) : "";
			small += worth > 1 ? "  COUNTS " + std::to_string(worth) : "";
			p.Say({ own ? "OWN GOAL" : super ? "SUPER GOAL" : "GOAL", small, colour(event.Team), CardColor::None, 2.4f, 9, true });
			break;
		}
		case MatchEventKind::Save:
			if (event.Value > 0.45f)
			{
				p.Say({ event.Value > 0.8f ? "WHAT A SAVE" : "SAVED", name(event.Player), colour(event.Team), CardColor::None, 1.3f, 3 });
			}

			break;
		case MatchEventKind::PostHit:
		{
			const Pitch pitch = match.Field();
			const bool bar = event.Position.y > pitch.GoalHeight * 0.85f;
			p.Say({ bar ? "OFF THE BAR" : "OFF THE POST", event.Player >= 0 ? name(event.Player) + "  SO CLOSE" : "SO CLOSE", Kit::Amber, CardColor::None, 1.5f, 5 });
			break;
		}
		case MatchEventKind::HypeFull:
			// Only what the one who plays can do something with.
			if (mine)
			{
				p.Say({ "SUPER STRIKE READY", "HOLD SHOOT NEAR THEIR GOAL", colour(event.Team), CardColor::None, 1.9f, 5 });
			}

			break;
		case MatchEventKind::AbilityReady:
			if (mine)
			{
				const TeamInfo& team = GetTeam(p.Teams[static_cast<std::size_t>(event.Team & 1)]);
				p.Say({ Kit::Upper(team.AbilityName), Kit::Upper(team.Captain) + " IS READY", colour(event.Team), CardColor::None, 1.6f, 4 });
			}

			break;
		case MatchEventKind::Skill:
			if (mine)
			{
				Learn(Lesson::Skill);
			}

			break;
		case MatchEventKind::SkillBeat:
			if (static_cast<SkillMove>(event.Variant) == SkillMove::Nutmeg)
			{
				p.Say({ "PANNA", name(event.Player) + (event.Other >= 0 ? "  THROUGH " + name(event.Other) : ""), colour(event.Team), CardColor::None, 1.4f, 4 });
			}
			else if (event.Variant != 0)
			{
				p.Say({ Kit::Upper(SkillName(static_cast<SkillMove>(event.Variant))), "", colour(event.Team), CardColor::None, 1.0f, 2 });
			}

			break;
		case MatchEventKind::Tackle:
			if (mine)
			{
				Learn(Lesson::Defend);
			}

			break;
		case MatchEventKind::BigHit:
			if (mine)
			{
				Learn(Lesson::Defend);
			}

			if (event.Value > 0.6f)
			{
				p.Say({ "BIG HIT", name(event.Player) + (event.Other >= 0 ? "  ON  " + name(event.Other) : ""), colour(event.Team), CardColor::None, 1.0f, 2 });
			}

			break;
		case MatchEventKind::Card:
		{
			const auto card = static_cast<CardColor>(event.Variant);
			p.Lately = event.Team;
			p.Say({ card == CardColor::Red ? "SENT OFF" : card == CardColor::Blue ? "SIN BIN" : "BOOKED", name(event.Player), Kit::Paper, card, 2.0f, 6 });
			break;
		}
		case MatchEventKind::Offside:
			p.Say({ "OFFSIDE", name(event.Player), Kit::Paper, CardColor::None, 1.2f, 4 });
			break;
		case MatchEventKind::SetPiece:
			if (static_cast<Restart>(event.Variant) == Restart::Penalty)
			{
				p.Say({ "PENALTY", Kit::Upper(GetTeam(p.Teams[static_cast<std::size_t>(std::max<int>(event.Team, 0) & 1)]).Name), colour(event.Team), CardColor::None, 1.8f, 7 });
			}

			break;
		case MatchEventKind::PowerUsed:
			if (mine)
			{
				Learn(Lesson::Power);
			}

			p.Say({ Kit::Upper(PowerName(static_cast<PowerUp>(event.Variant))), "", colour(event.Team), CardColor::None, 1.0f, 2 });
			break;
		case MatchEventKind::Ability:
			if (mine)
			{
				Learn(Lesson::Ability);
			}

			if (event.Team >= 0)
			{
				p.Say({ Kit::Upper(GetTeam(p.Teams[static_cast<std::size_t>(event.Team & 1)]).AbilityName), name(event.Player), colour(event.Team), CardColor::None, 1.3f, 4 });
			}

			break;
		case MatchEventKind::KeeperRush:
			p.Say({ "KEEPER'S UP", name(event.Player), colour(event.Team), CardColor::None, 1.4f, 5 });
			break;
		case MatchEventKind::SinBinOver:
			p.Say({ "BACK ON", name(event.Player), colour(event.Team), CardColor::None, 1.1f, 3 });
			break;
		case MatchEventKind::HalfTime:
			p.Say({ "HALF TIME", "", Kit::Lime, CardColor::None, 1.5f, 8 });
			break;
		case MatchEventKind::SuddenDeath:
			p.Say({ "SUDDEN DEATH", "NEXT GOAL WINS", Kit::Red, CardColor::None, 2.4f, 9, true });
			break;
		case MatchEventKind::FullTime:
			p.Say({ "FULL TIME", "", Kit::Lime, CardColor::None, 2.0f, 8 });
			break;
		case MatchEventKind::ClockWarning:
			if (event.Value > 9.0f)
			{
				p.Say({ Kit::Number(event.Value) + " SECONDS", "", Kit::Amber, CardColor::None, 1.2f, 4 });
			}

			break;
		default:
			break;
		}
	}

} // namespace SuperStrikers
