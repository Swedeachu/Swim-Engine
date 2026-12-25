#pragma once

#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Reflection/Value.h"
#include "Sim/Teams.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine
{
	class SceneDocument;
	class TypeRegistry;
} // namespace Engine

// The clubs and grounds as files of the project (what the cast looks like: Art/CastBody.h):
//
//   Assets/Clubs/<0-11>_<name>.swimdata      a club: its people, colours, numbers and style
//   Assets/Grounds/<0-4>_<name>.swimdata   what a ground is called, and its light and colours
//   Scenes/<0-4>_<name>.swimscene            a ground to look at and to put things on (GroundScene.h)
//
// The number is the place in the menu; for a ground also which of the five builders makes it.
namespace SuperStrikers
{

	struct ClubAsset
	{
		std::string Name = "New Club";
		std::string Short = "NEW";
		std::string Captain;
		std::string Epithet;
		std::string Minion;
		std::string Motto;
		glm::vec3 Primary{ 0.8f, 0.2f, 0.2f };
		glm::vec3 Secondary{ 0.1f };
		glm::vec3 Accent{ 1.0f };
		StadiumId Home = StadiumId::Scrapyard;
		AbilityKind Ability = AbilityKind::RamRaid;
		std::string AbilityName;
		std::string AbilityText;
		Attributes CaptainStats;
		Attributes MinionStats;
		float Reflexes = 75.0f; // The keeper's.
		float Reach = 75.0f;
		float Handling = 75.0f;
		Style Play;

		bool operator==(const ClubAsset&) const = default;
	};

	// What the look of a ground is about, apart from the hour (MatchLook).
	struct GroundMood
	{
		glm::vec3 City{ 0.05f };	 // The glow on the night sky.
		glm::vec3 Haze{ 0.6f };		 // Its dust, by day.
		glm::vec3 Inside{ 0.0f };	 // Fill under a roof.
		float Dust = 1.5f;			 // Of the haze.
		float Temperature = 0.0f;	 // Of the grade.
		float Saturation = 1.0f;
		glm::vec3 Shadow{ 0.0f };
		glm::vec3 Highlight{ 0.0f };
		int Seed = 11;				 // Of the clouds.

		bool operator==(const GroundMood&) const = default;
	};

	struct GroundAsset
	{
		std::string Name = "NEW GROUND";
		std::string Place;
		std::string Text;
		bool Screens = false;
		GroundMood Mood;

		bool operator==(const GroundAsset&) const = default;
	};

	// Null before SetGameFiles.
	std::shared_ptr<const Engine::ProjectFiles> GetGameFiles();

	// Reads from there from now on: clubs and grounds are read again when next asked for.
	void SetGameFiles(std::shared_ptr<const Engine::ProjectFiles> files);

	void RegisterFileTypes(Engine::TypeRegistry& types);

	// Reads clubs and grounds again. `edited` may know newer fields of a file than are saved (its
	// path under Assets). What was wrong, or "". While no match runs.
	std::string ReloadClubs(const std::function<std::optional<Engine::ValueObject>(const std::string& path)>& edited = {});

	const GroundMood& GetGroundMood(int stadium);

	// Raised when a club or ground really is another one: what is made of their colours is made again.
	std::uint64_t GetClubsVersion();

} // namespace SuperStrikers
