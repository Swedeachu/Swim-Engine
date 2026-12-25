#include "GameFiles.h"

#include "Art/CastBody.h"
#include "Art/GoalNets.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <algorithm>
#include <atomic>
#include <iostream>
#include <mutex>

namespace SuperStrikers
{

	using Engine::FieldFlags;

	namespace
	{

		// What the files say, and the views of it the game reads. It never changes once it is in use:
		// threads read it while another one is made.
		struct Books
		{
			std::array<ClubAsset, TeamCount> Clubs;
			std::array<GroundAsset, StadiumCount> Grounds;
			League Views;
			std::uint64_t Version = 1;
		};

		struct State
		{
			std::mutex Lock;
			std::shared_ptr<const Engine::ProjectFiles> Files;
			std::atomic<const Books*> Current = nullptr;
			std::atomic<bool> Stale = true;
			std::vector<std::unique_ptr<Books>> All; // Somebody may still have a name of an old one.
		};

		State& Shared()
		{
			static State state;
			return state;
		}

		using Edited = std::function<std::optional<Engine::ValueObject>(const std::string&)>;

		std::unique_ptr<Books> Read(const Engine::ProjectFiles* files, const Edited& edited, std::string& wrong)
		{
			struct Known : Engine::TypeRegistry
			{
				Known() { RegisterFileTypes(*this); }
			};

			static const Known types;
			auto books = std::make_unique<Books>();
			const auto complain = [&](const std::string& what) { wrong += (wrong.empty() ? "" : "; ") + what; };
			const auto readAll = [&](const char* folder, const char* ending, const char* type, auto& into)
			{
				std::vector<bool> found(into.size(), false);

				for (const std::string& path : files ? files->List(folder, ending) : std::vector<std::string>())
				{
					const int number = Engine::GetFileNumber(path);

					if (number < 0 || number >= static_cast<int>(into.size()) || found[static_cast<std::size_t>(number)])
					{
						complain(path + ": a file here begins with a number of its own from 0 to " + std::to_string(into.size() - 1));
						continue;
					}

					found[static_cast<std::size_t>(number)] = true;
					void* object = &into[static_cast<std::size_t>(number)];
					std::string error;

					if (const auto fields = edited ? edited(path.substr(7)) : std::nullopt) // Without "Assets/".
					{
						types.Find(type)->Write(object, *fields);
					}
					else if (!files->ReadAsset(path, types, type, object, &error))
					{
						complain(path + ": " + error);
					}
				}

				if (const auto missing = std::count(found.begin(), found.end(), false); missing > 0)
				{
					complain(std::to_string(missing) + " files are missing in " + folder);
				}
			};
			readAll("Assets/Clubs", ".swimdata", "Club", books->Clubs);
			readAll("Assets/Grounds", ".swimdata", "Ground", books->Grounds);

			for (std::size_t i = 0; i < books->Clubs.size(); ++i)
			{
				const ClubAsset& c = books->Clubs[i];
				books->Views.Teams[i] = { c.Name.c_str(), c.Short.c_str(), c.Captain.c_str(), c.Epithet.c_str(), c.Minion.c_str(), c.Motto.c_str(), c.Primary, c.Secondary, c.Accent,
					c.Home, c.Ability, c.AbilityName.c_str(), c.AbilityText.c_str(), c.CaptainStats, c.MinionStats, KeeperOf(c.Reflexes, c.Reach, c.Handling), c.Play };
			}

			AddEvilTwins(books->Views);

			for (std::size_t i = 0; i < books->Grounds.size(); ++i)
			{
				const GroundAsset& g = books->Grounds[i];
				books->Views.Stadiums[i] = { g.Name.c_str(), g.Place.c_str(), g.Text.c_str(), g.Screens };
			}

			return books;
		}

		std::string Reload(State& state, const Edited& edited)
		{
			const std::lock_guard lock(state.Lock);
			std::string wrong;
			auto books = Read(state.Files.get(), edited, wrong);
			const Books* last = state.Current.load();
			state.Stale = false;

			if (last && last->Clubs == books->Clubs && last->Grounds == books->Grounds)
			{
				return wrong;
			}

			books->Version = last ? last->Version + 1 : 1;
			state.All.push_back(std::move(books));
			state.Current = state.All.back().get();
			return wrong;
		}

		const Books& GetBooks()
		{
			State& state = Shared();

			if (state.Stale.load())
			{
				if (const std::string wrong = Reload(state, {}); !wrong.empty() && GetGameFiles()) // Without any it is read again once there are.
				{
					std::cerr << "[Strikers] " << wrong << '\n';
				}
			}

			return *state.Current.load();
		}

		[[maybe_unused]] const bool reader = []
		{
			SetLeagueReader([]() -> const League& { return GetBooks().Views; });
			return true;
		}();

		// The numbers of a captain or of the ones beside them.
		template <typename Builder> void AddStats(Builder& club, const std::string& who, Attributes ClubAsset::*stats)
		{
			const auto add = [&](const char* name, float Attributes::*what, const char* tip)
			{
				club.Field(who + name, [stats, what](ClubAsset& c) -> float& { return (c.*stats).*what; }, { .Tooltip = tip, .Min = 0.0, .Max = 100.0, .Step = 1.0, .Flags = FieldFlags::Slider });
			};
			add("Pace", &Attributes::Pace, "Top speed.");
			add("Agility", &Attributes::Agility, "Getting going, and turning.");
			add("Shooting", &Attributes::Shooting, "Power and aim.");
			add("Passing", &Attributes::Passing, "How close passes come to where they were meant.");
			add("Technique", &Attributes::Technique, "First touch, skill moves, keeping it close.");
			add("Defending", &Attributes::Defending, "Tackles and where they stand.");
			add("Strength", &Attributes::Strength, "Who wins when two shoulders meet.");
			add("Stamina", &Attributes::Stamina, "How long they can sprint.");
			add("Aggression", &Attributes::Aggression, "How soon they tackle, and how hard.");
		}

	} // namespace

	std::shared_ptr<const Engine::ProjectFiles> GetGameFiles()
	{
		State& state = Shared();
		const std::lock_guard lock(state.Lock);
		return state.Files;
	}

	void SetGameFiles(std::shared_ptr<const Engine::ProjectFiles> files)
	{
		State& state = Shared();
		const std::lock_guard lock(state.Lock);
		state.Files = std::move(files);
		state.Stale = true;
	}

	std::string ReloadClubs(const Edited& edited) { return Reload(Shared(), edited); }

	const GroundMood& GetGroundMood(int stadium) { return GetBooks().Grounds[static_cast<std::size_t>(std::clamp(stadium, 0, StadiumCount - 1))].Mood; }

	std::uint64_t GetClubsVersion() { return GetBooks().Version; }

	void RegisterFileTypes(Engine::TypeRegistry& types)
	{
		const auto habit = [](const char* tip) { return Engine::FieldOptions{ .Tooltip = tip, .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider }; };
		auto club = types.Data<ClubAsset>("Club", { .Category = "Strikers", .Tooltip = "A club. The number its file begins with is its place in the menu, and whose figures it plays with.", .Tint = 0xf2a65f });
		club.Field("Name", &ClubAsset::Name)
			.Field("Short", &ClubAsset::Short, { .Tooltip = "Three letters, for the scoreboard." })
			.Field("Captain", &ClubAsset::Captain)
			.Field("Epithet", &ClubAsset::Epithet, { .Tooltip = "One line about the captain." })
			.Field("Minion", &ClubAsset::Minion, { .Tooltip = "What the others are called." })
			.Field("Motto", &ClubAsset::Motto)
			.Field("Primary", &ClubAsset::Primary, { .Flags = FieldFlags::Color })
			.Field("Secondary", &ClubAsset::Secondary, { .Flags = FieldFlags::Color })
			.Field("Accent", &ClubAsset::Accent, { .Tooltip = "Glows: the super strike, the captain's move.", .Flags = FieldFlags::Color })
			.Field("Home", &ClubAsset::Home, { .Tooltip = "Whose ground they call home.", .Choices = { "Scrapyard", "Docks", "Rooftop", "Foundry", "Colosseum" } })
			.Field("Ability", &ClubAsset::Ability, { .Tooltip = "The captain's move.",
				.Choices = { "Ram Raid", "Undertow", "Ghost Step", "Grave Chill", "Hot Foot", "War Drum", "Ice Wall", "Arc Lash", "Dust Devil", "Royal Flight", "Mud Bath", "Zero G" } })
			.Field("AbilityName", &ClubAsset::AbilityName)
			.Field("AbilityText", &ClubAsset::AbilityText);
		AddStats(club, "Captain", &ClubAsset::CaptainStats);
		AddStats(club, "Minion", &ClubAsset::MinionStats);
		club.Field("KeeperReflexes", &ClubAsset::Reflexes, { .Min = 0.0, .Max = 100.0, .Step = 1.0, .Flags = FieldFlags::Slider })
			.Field("KeeperReach", &ClubAsset::Reach, { .Min = 0.0, .Max = 100.0, .Step = 1.0, .Flags = FieldFlags::Slider })
			.Field("KeeperHandling", &ClubAsset::Handling, { .Min = 0.0, .Max = 100.0, .Step = 1.0, .Flags = FieldFlags::Slider })
			.Field("Press", [](ClubAsset& c) -> float& { return c.Play.Press; }, habit("How high and how many chase the ball."))
			.Field("Width", [](ClubAsset& c) -> float& { return c.Play.Width; }, habit("How far apart they play."))
			.Field("Directness", [](ClubAsset& c) -> float& { return c.Play.Directness; }, habit("Through balls and lobs before patience."))
			.Field("Tempo", [](ClubAsset& c) -> float& { return c.Play.Tempo; }, habit("How soon the ball is moved on."))
			.Field("Risk", [](ClubAsset& c) -> float& { return c.Play.Risk; }, habit("How many go forward."))
			.Field("Flair", [](ClubAsset& c) -> float& { return c.Play.Flair; }, habit("Skill moves."))
			.Field("Violence", [](ClubAsset& c) -> float& { return c.Play.Violence; }, habit("Big hits off the ball."))
			.Field("LongShots", [](ClubAsset& c) -> float& { return c.Play.LongShots; }, habit("Shots from far out."));
		types.Data<GroundAsset>("Ground", { .Category = "Strikers", .Tooltip = "A ground: what the menu says of it, and its light and colours. The number its file begins with says which one.", .Tint = 0x7fd08a })
			.Field("Name", &GroundAsset::Name)
			.Field("Place", &GroundAsset::Place)
			.Field("Text", &GroundAsset::Text)
			.Field("Screens", &GroundAsset::Screens, { .Tooltip = "The menu says that it shows the live match on screens of its own." })
			.Field("CityGlow", [](GroundAsset& g) -> glm::vec3& { return g.Mood.City; }, { .Tooltip = "On the night sky.", .Flags = FieldFlags::Color })
			.Field("DayHaze", [](GroundAsset& g) -> glm::vec3& { return g.Mood.Haze; }, { .Tooltip = "Its dust, by day.", .Flags = FieldFlags::Color })
			.Field("Inside", [](GroundAsset& g) -> glm::vec3& { return g.Mood.Inside; }, { .Tooltip = "The fill under a roof.", .Flags = FieldFlags::Color })
			.Field("Dust", [](GroundAsset& g) -> float& { return g.Mood.Dust; }, { .Tooltip = "How thick the haze is.", .Min = 0.0 })
			.Field("Temperature", [](GroundAsset& g) -> float& { return g.Mood.Temperature; }, { .Tooltip = "Of the grade: warmer above 0.", .Min = -1.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Saturation", [](GroundAsset& g) -> float& { return g.Mood.Saturation; }, { .Min = 0.0, .Max = 2.0, .Flags = FieldFlags::Slider })
			.Field("ShadowTint", [](GroundAsset& g) -> glm::vec3& { return g.Mood.Shadow; }, { .Tooltip = "Added to the dark parts of the picture.", .Step = 0.001 })
			.Field("HighlightTint", [](GroundAsset& g) -> glm::vec3& { return g.Mood.Highlight; }, { .Tooltip = "Added to the bright parts of the picture.", .Step = 0.001 })
			.Field("CloudSeed", [](GroundAsset& g) -> int& { return g.Mood.Seed; }, { .Tooltip = "Another number, other clouds.", .Min = 0 });
		Art::RegisterBodyType(types);
		RegisterNetType(types);
	}

} // namespace SuperStrikers
