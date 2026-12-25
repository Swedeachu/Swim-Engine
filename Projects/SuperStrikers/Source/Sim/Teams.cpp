#include "Sim/Teams.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <string>

namespace SuperStrikers
{

	namespace
	{

		// Until somebody says where the clubs come from: twelve of the same.
		const League& Nobody()
		{
			static League league;
			static const bool made = []
			{
				league.Teams.fill({ "Nobody", "NOB", "Nobody", "", "Nobodies", "", glm::vec3(0.5f), glm::vec3(0.2f), glm::vec3(1.0f), StadiumId::Scrapyard, AbilityKind::RamRaid, "", "",
					Attributes{}, Attributes{}, KeeperOf(75.0f, 75.0f, 75.0f), Style{} });
				league.Stadiums.fill({ "NOWHERE", "", "", false });
				AddEvilTwins(league);
				return true;
			}();
			(void)made;
			return league;
		}

		std::atomic<LeagueReader> reader = nullptr;

		const League& Book()
		{
			const LeagueReader read = reader.load(std::memory_order_acquire);
			return read ? read() : Nobody();
		}

		constexpr const char* PowerNames[] = { "", "NITRO BOOTS", "GREASE SLICK", "POWDER KEG", "SEEKER CANS", "FREEZE FIZZ", "IRON HIDE", "MAGNET GLOVE", "WRECKING BALL" };

		constexpr const char* PowerTexts[] = { "", "The whole side runs hot for a while.", "Slippery puddles under the other lot.", "Roll it upfield and look away.",
			"Three spray cans with a grudge.", "Shake, pop, freeze.", "Nothing moves you. You move everything.", "The ball comes when called.",
			"Off the crane, once across the pitch." };

		constexpr const char* SkillNames[] = { "", "STEP OVER", "BODY FEINT", "DRAG BACK", "ROULETTE", "ELASTICO", "HEEL FLICK", "RAINBOW", "NUTMEG", "BALL ROLL", "FAKE SHOT",
			"HEEL TO HEEL", "SCOOP", "WALL POP", "AROUND THE WORLD", "SOMBRERO" };

		constexpr const char* RestartNames[] = { "", "KICK OFF", "THROW IN", "KICK IN", "CORNER", "GOAL KICK", "FREE KICK", "PENALTY", "KEEPER'S BALL" };

		// --- Evil twins ---

		float Light(const glm::vec3& c) { return glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f)); }

		// Loud, and that many degrees round the colour circle. What has no colour turns from red.
		// Unless it glows it is also clearly lighter or darker, for whoever sees colours badly.
		glm::vec3 Turned(const glm::vec3& c, float degrees, bool glows)
		{
			const float high = std::max({ c.x, c.y, c.z });
			const float low = std::min({ c.x, c.y, c.z });
			const float wide = high - low;
			const bool grey = wide < 0.12f;
			float hue = 0.0f;

			if (!grey)
			{
				hue = high == c.x ? (c.y - c.z) / wide : high == c.y ? 2.0f + (c.z - c.x) / wide : 4.0f + (c.x - c.y) / wide;
			}

			hue += (grey ? degrees - 180.0f : degrees) / 60.0f + 12.0f;
			const float saturation = std::max(grey ? 0.0f : wide / high, 0.78f);
			const float value = glows ? 1.0f : std::max(high, 0.8f);
			const auto channel = [&](float from)
			{
				const float k = std::fmod(from + hue, 6.0f);
				return value * (1.0f - saturation * std::clamp(std::min(k, 4.0f - k), 0.0f, 1.0f));
			};
			glm::vec3 turned(channel(5.0f), channel(3.0f), channel(1.0f));
			const glm::vec3 to(Light(c) > 0.5f ? 0.02f : 1.0f);

			for (int i = 0; i < 20 && !glows && std::abs(Light(turned) - Light(c)) < 0.2f; ++i)
			{
				turned = glm::mix(turned, to, 0.08f);
			}

			return turned;
		}

		// The nearest to straight across the circle that is as far as asked from all of these.
		glm::vec3 Opposite(const glm::vec3& c, std::initializer_list<glm::vec3> from, float apart, bool glows)
		{
			glm::vec3 best(0.0f);
			float most = -1.0f;

			for (const float degrees : { 180.0f, 155.0f, 205.0f, 130.0f, 230.0f, 105.0f, 255.0f })
			{
				const glm::vec3 turned = Turned(c, degrees, glows);
				float least = 10.0f;

				for (const glm::vec3& other : from)
				{
					least = std::min(least, glm::length(turned - other));
				}

				if (least >= apart)
				{
					return turned;
				}

				if (least > most)
				{
					most = least;
					best = turned;
				}
			}

			return best;
		}

	} // namespace

	Attributes KeeperOf(float reflexes, float reach, float handling)
	{
		return { 58.0f, 66.0f, 40.0f, 58.0f, 52.0f, 60.0f, 72.0f, 80.0f, 40.0f, reflexes, reach, handling };
	}

	void SetLeagueReader(LeagueReader read) { reader.store(read, std::memory_order_release); }

	const TeamInfo& GetTeam(int team)
	{
		const League& book = Book();
		const int known = ClampTeam(team);
		const auto club = static_cast<std::size_t>(ClubOf(known));
		return IsEvil(known) ? book.Evil[club].Info : book.Teams[club];
	}

	void AddEvilTwins(League& league)
	{
		for (std::size_t i = 0; i < league.Teams.size(); ++i)
		{
			const TeamInfo& good = league.Teams[i];
			League::Twin& twin = league.Evil[i];
			// By one word: "Evil Rams". Some clubs share their last one.
			const std::string name = good.Name;
			const std::string last = name.substr(name.rfind(' ') + 1);
			twin.Name = "Evil " + (last == "FC" || last == "United" || last == "Rovers" ? name.substr(0, name.find(' ')) : last);
			twin.Captain = std::string("Evil ") + good.Captain;
			twin.Minion = std::string("Evil ") + good.Minion;
			TeamInfo& evil = twin.Info;
			evil = good;
			evil.Name = twin.Name.c_str();
			evil.Short = "EVL";
			evil.Captain = twin.Captain.c_str();
			evil.Minion = twin.Minion.c_str();
			// The shirt also keeps away from the other keeper, who wears the accent; and the other way round.
			evil.Primary = Opposite(good.Primary, { good.Primary, good.Accent }, 0.6f, false);
			evil.Secondary = Light(evil.Primary) > 0.3f ? glm::vec3(0.08f, 0.07f, 0.09f) : glm::vec3(0.94f, 0.92f, 0.88f);
			evil.Accent = Opposite(good.Accent, { good.Accent, good.Primary, evil.Primary }, 0.5f, true);
		}
	}

	TeamRating RateTeam(int team)
	{
		const TeamInfo& info = GetTeam(team);
		const Attributes& c = info.CaptainStats;
		const Attributes& m = info.MinionStats;
		const Attributes& k = info.KeeperStats;
		const auto both = [&](float Attributes::*what) { return 0.4f * (c.*what) + 0.6f * (m.*what); };
		TeamRating rating;
		rating.Attack = static_cast<int>(0.6f * both(&Attributes::Shooting) + 0.4f * both(&Attributes::Passing) + 6.5f);
		rating.Defence = static_cast<int>(0.45f * both(&Attributes::Defending) + 0.2f * both(&Attributes::Strength) + 0.35f * (k.Reflexes + k.Reach + k.Handling) / 3.0f + 3.5f);
		rating.Speed = static_cast<int>(0.6f * both(&Attributes::Pace) + 0.4f * both(&Attributes::Agility) + 4.5f);
		rating.Flair = static_cast<int>(0.7f * both(&Attributes::Technique) + 30.0f * info.Play.Flair + 2.5f);
		rating.Overall = (rating.Attack + rating.Defence + rating.Speed + rating.Flair + 2) / 4;
		return rating;
	}

	const char* PowerName(PowerUp power) { return PowerNames[static_cast<std::size_t>(power) % static_cast<std::size_t>(PowerUp::Count)]; }

	const char* PowerText(PowerUp power) { return PowerTexts[static_cast<std::size_t>(power) % static_cast<std::size_t>(PowerUp::Count)]; }

	const char* SkillName(SkillMove move) { return SkillNames[static_cast<std::size_t>(move) % static_cast<std::size_t>(SkillMove::Count)]; }

	const char* RestartName(Restart restart) { return RestartNames[static_cast<std::size_t>(restart)]; }

	const StadiumInfo& GetStadium(int stadium) { return Book().Stadiums[static_cast<std::size_t>(std::clamp(stadium, 0, StadiumCount - 1))]; }

} // namespace SuperStrikers
