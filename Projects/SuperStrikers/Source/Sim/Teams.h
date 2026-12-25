#pragma once

#include "Sim/MatchTypes.h"

#include <array>
#include <cstdint>
#include <string>

// The twelve clubs of Super Strikers: who captains them, who runs beside the captain, how good
// they are, how they like to play and whose ground they call home.
namespace SuperStrikers
{

	// 0..100. Outfield numbers; a keeper reads Reflexes, Reach and Handling.
	struct Attributes
	{
		float Pace = 60.0f;
		float Agility = 60.0f; // Acceleration, turning.
		float Shooting = 60.0f;
		float Passing = 60.0f;
		float Technique = 60.0f; // First touch, skill moves, keeping it close.
		float Defending = 60.0f;
		float Strength = 60.0f;
		float Stamina = 60.0f;
		float Aggression = 50.0f; // How soon they tackle, and how hard.
		float Reflexes = 60.0f;
		float Reach = 60.0f;
		float Handling = 60.0f;

		bool operator==(const Attributes&) const = default;
	};

	// How a side plays when nobody tells it otherwise, 0..1 each.
	struct Style
	{
		float Press = 0.5f;		// How high and how many chase the ball.
		float Width = 0.5f;
		float Directness = 0.5f; // Through balls and lobs before patience.
		float Tempo = 0.5f;		// How soon the ball is moved on.
		float Risk = 0.5f;		// How many go forward.
		float Flair = 0.5f;		// Skill moves.
		float Violence = 0.5f;	// Big hits off the ball.
		float LongShots = 0.5f;

		bool operator==(const Style&) const = default;
	};

	enum class StadiumId : std::uint8_t
	{
		Scrapyard,	 // Walls of crushed cars, a crane, a wall of old televisions.
		Docks,		 // Containers and a freighter in the rain, the pitch on a screen across its hull.
		Rooftop,	 // Between neon towers, billboards showing the match.
		Foundry,	 // Rivers of molten steel, sparks, heat.
		Colosseum,	 // The final's ground: a sunken concrete bowl under a four-sided hanging screen.
	};

	struct TeamInfo
	{
		const char* Name;
		const char* Short;	  // Three letters.
		const char* Captain;
		const char* Epithet;  // One line about the captain.
		const char* Minion;	  // What the others are called.
		const char* Motto;
		glm::vec3 Primary;	  // sRGB 0..1.
		glm::vec3 Secondary;
		glm::vec3 Accent;	  // Glows: the super strike, the captain's move.
		StadiumId Home;
		AbilityKind Ability;
		const char* AbilityName;
		const char* AbilityText;
		Attributes CaptainStats;
		Attributes MinionStats;
		Attributes KeeperStats;
		Style Play;
	};

	const TeamInfo& GetTeam(int team);

	// Both sides may have the same captain. The away side is then the club's evil twin: a team
	// number of its own, past the twelve, that GetTeam answers with other names and the opposite
	// colours. Only a match has twins in it; what is picked and saved are clubs.
	constexpr bool IsEvil(int team) { return team >= TeamCount; }
	constexpr int ClubOf(int team) { return team % TeamCount; }
	constexpr int EvilOf(int club) { return ClubOf(club) + TeamCount; }
	constexpr int ClampTeam(int team) { return team < 0 ? 0 : team < 2 * TeamCount ? team : 2 * TeamCount - 1; }

	// Who plays when these two were picked.
	constexpr std::array<int, 2> SidesOf(int home, int away) { return { home, home == away ? EvilOf(away) : away }; }

	// 0..100 in attack, defence, speed and flair, and all told: what the team screen shows.
	struct TeamRating
	{
		int Attack = 0;
		int Defence = 0;
		int Speed = 0;
		int Flair = 0;
		int Overall = 0;
	};

	TeamRating RateTeam(int team);

	const char* PowerName(PowerUp power);
	const char* PowerText(PowerUp power);
	const char* SkillName(SkillMove move);
	const char* RestartName(Restart restart);

	struct StadiumInfo
	{
		const char* Name;
		const char* Place;
		const char* Text;
		bool Screens; // Shows the live match on screens of its own.
	};

	const StadiumInfo& GetStadium(int stadium);

	// Everything GetTeam and GetStadium answer from. Files of the project (GameFiles.h) say what is
	// in it; the simulation only asks for it, from any thread.
	struct League
	{
		std::array<TeamInfo, TeamCount> Teams{};
		std::array<StadiumInfo, StadiumCount> Stadiums{};

		struct Twin
		{
			std::string Name;
			std::string Captain;
			std::string Minion;
			TeamInfo Info{};
		};

		std::array<Twin, TeamCount> Evil; // Made by AddEvilTwins.
	};

	// Once the clubs are in it, and it lies where it stays: the twins point into it.
	void AddEvilTwins(League& league);

	using LeagueReader = const League& (*)();

	void SetLeagueReader(LeagueReader read);

	// A keeper has these three of their own; the rest is the same for all.
	Attributes KeeperOf(float reflexes, float reach, float handling);

} // namespace SuperStrikers
