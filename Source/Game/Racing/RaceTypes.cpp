#include "Game/Racing/RaceTypes.h"

#include "Game/Racing/CarModel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace Game::Racing
{

	namespace
	{

		constexpr CarType Types[CarTypeCount] = {
			{ "Striker", "Light hatch. Flicks into corners, fills boost fast.", BodyStyle::Hatch, { 5, 8, 8, 3, 6 }, { 1.0f, 0.82f, 0.05f },
				1.18f },
			{ "Vandal GT", "Street coupe with a short temper.", BodyStyle::Coupe, { 6, 7, 7, 4, 6 }, { 0.86f, 0.06f, 0.08f }, 1.08f },
			{ "Thunderhorse", "Big-block muscle. Leans on everything.", BodyStyle::Muscle, { 7, 6, 4, 8, 5 }, { 1.0f, 0.42f, 0.02f },
				0.82f },
			{ "Phantom X", "Wedge supercar. Untouchable flat out.", BodyStyle::Super, { 9, 7, 6, 3, 5 }, { 0.08f, 0.35f, 1.0f }, 1.25f },
			{ "Deuce Rod", "Chopped hot rod with a supercharger whine.", BodyStyle::HotRod, { 7, 8, 4, 5, 6 }, { 0.55f, 0.08f, 0.62f },
				0.95f },
			{ "Crusher", "Monster truck. Drives over the argument.", BodyStyle::Monster, { 4, 5, 4, 10, 7 }, { 0.25f, 0.85f, 0.12f },
				0.72f },
			{ "Hauler", "Lifted pickup. Built to shove.", BodyStyle::Pickup, { 5, 5, 5, 9, 6 }, { 0.02f, 0.62f, 0.66f }, 0.8f },
			{ "Dirt Devil", "Rally hatch that lives sideways.", BodyStyle::Rally, { 6, 7, 9, 5, 3 }, { 0.95f, 0.95f, 0.97f }, 1.15f },
			{ "Sovereign", "Grand tourer. Long legs, long boost.", BodyStyle::GrandTourer, { 8, 5, 7, 5, 5 }, { 0.72f, 0.75f, 0.8f },
				1.0f },
			{ "Interceptor", "Pursuit sedan. Heavy, fast, mean.", BodyStyle::Interceptor, { 7, 6, 6, 7, 4 }, { 0.06f, 0.06f, 0.08f },
				0.9f },
		};

		struct PaintDef
		{
			const char* Name;
			glm::vec3 Color;
			PaintFinish Finish = PaintFinish::Gloss;
			RimColor Rims = RimColor::Silver;
		};

		constexpr PaintDef Paints[PaintCount + WonPaintCount] = {
			{ "Signal Yellow", { 1.0f, 0.82f, 0.05f }, PaintFinish::Gloss, RimColor::Black },
			{ "Race Red", { 0.86f, 0.06f, 0.08f }, PaintFinish::Candy, RimColor::Gunmetal },
			{ "Burnt Orange", { 1.0f, 0.42f, 0.02f }, PaintFinish::Metallic, RimColor::Black },
			{ "Hyper Blue", { 0.08f, 0.35f, 1.0f }, PaintFinish::Metallic, RimColor::Gold },
			{ "Grape", { 0.55f, 0.08f, 0.62f }, PaintFinish::Candy, RimColor::Silver },
			{ "Toxic Green", { 0.25f, 0.85f, 0.12f }, PaintFinish::Pearl, RimColor::Black },
			{ "Teal", { 0.02f, 0.62f, 0.66f }, PaintFinish::Metallic, RimColor::Bronze },
			{ "Pearl White", { 0.95f, 0.95f, 0.97f }, PaintFinish::Pearl, RimColor::Gold },
			{ "Gunmetal", { 0.3f, 0.32f, 0.36f }, PaintFinish::Satin, RimColor::Accent },
			{ "Midnight", { 0.06f, 0.06f, 0.08f }, PaintFinish::Gloss, RimColor::Silver },
			{ "Hot Pink", { 1.0f, 0.18f, 0.55f }, PaintFinish::Pearl, RimColor::Silver },
			{ "Gold", { 0.95f, 0.66f, 0.15f }, PaintFinish::Chrome, RimColor::Black },
			{ "Sunset Coral", { 1.0f, 0.36f, 0.27f }, PaintFinish::Pearl, RimColor::Silver },
			{ "Storm Slate", { 0.16f, 0.26f, 0.36f }, PaintFinish::Satin, RimColor::Silver },
			{ "Canyon Copper", { 0.72f, 0.3f, 0.1f }, PaintFinish::Metallic, RimColor::Bronze },
			{ "Glacier Ice", { 0.62f, 0.88f, 0.98f }, PaintFinish::Pearl, RimColor::Silver },
			{ "Lantern Crimson", { 0.6f, 0.01f, 0.05f }, PaintFinish::Candy, RimColor::Gold },
			{ "Lagoon", { 0.0f, 0.78f, 0.7f }, PaintFinish::Shift, RimColor::Gunmetal },
			{ "Hazard Rust", { 0.85f, 0.5f, 0.0f }, PaintFinish::Matte, RimColor::Black },
			{ "Ranger Green", { 0.1f, 0.3f, 0.12f }, PaintFinish::Matte, RimColor::Bronze },
			{ "Vino Rosso", { 0.36f, 0.03f, 0.14f }, PaintFinish::Candy, RimColor::Gold },
			{ "Neon Violet", { 0.48f, 0.12f, 1.0f }, PaintFinish::Shift, RimColor::Black },
		};

		bool mph = false;

	} // namespace

	const char* ModeName(GameMode mode)
	{
		switch (mode)
		{
		case GameMode::Race:
			return "RACE";
		case GameMode::RoadRage:
			return "ROAD RAGE";
		case GameMode::Eliminator:
			return "ELIMINATOR";
		}

		return "RACE";
	}

	std::string EventName(const Session& session)
	{
		const GrandPrix& cup = session.Cup;

		if (!cup.On)
		{
			return ModeName(session.Mode);
		}

		const int races = static_cast<int>(cup.Rounds.size());
		return "GRAND PRIX  -  RACE " + std::to_string(std::min(cup.Current + 1, races)) + " OF " + std::to_string(races);
	}

	float& CarStats::operator[](int index)
	{
		switch (index)
		{
		case 0:
			return Speed;
		case 1:
			return Acceleration;
		case 2:
			return Handling;
		case 3:
			return Strength;
		default:
			return Boost;
		}
	}

	float CarStats::operator[](int index) const
	{
		return const_cast<CarStats&>(*this)[index];
	}

	const char* CarStats::Name(int index)
	{
		constexpr const char* Names[Count] = { "SPEED", "ACCEL", "HANDLING", "STRENGTH", "BOOST" };
		return Names[std::clamp(index, 0, Count - 1)];
	}

	const CarType& GetCarType(int index)
	{
		return Types[std::clamp(index, 0, CarTypeCount - 1)];
	}

	glm::vec3 GetPaint(int index)
	{
		return Paints[std::clamp(index, 0, PaintCount + WonPaintCount - 1)].Color;
	}

	const char* PaintName(int index)
	{
		return Paints[std::clamp(index, 0, PaintCount + WonPaintCount - 1)].Name;
	}

	namespace
	{

		const PaintDef& PaintOf(const CarLook& look) { return Paints[std::clamp(look.Paint, 0, PaintCount + WonPaintCount - 1)]; }

	} // namespace

	PaintFinish FinishOf(const CarLook& look)
	{
		return look.Finish >= 0 && look.Finish < static_cast<int>(PaintFinish::Count) ? static_cast<PaintFinish>(look.Finish) : PaintOf(look).Finish;
	}

	RimColor RimsOf(const CarLook& look)
	{
		return look.Rims >= 0 && look.Rims < static_cast<int>(RimColor::Count) ? static_cast<RimColor>(look.Rims) : PaintOf(look).Rims;
	}

	glm::vec3 AccentColorOf(const CarLook& look)
	{
		if (look.AccentPaint >= 0)
		{
			return GetPaint(look.AccentPaint);
		}

		const float luminance = glm::dot(GetPaint(look.Paint), glm::vec3(0.3f, 0.59f, 0.11f));
		return luminance > 0.45f ? glm::vec3(0.035f, 0.035f, 0.04f) : glm::vec3(0.92f, 0.92f, 0.9f);
	}

	std::string LookKey(const CarLook& look)
	{
		return "paint" + std::to_string(look.Paint) + "-" + std::to_string(look.Finish) + "-" + std::to_string(static_cast<int>(look.Accents)) + "-" +
			std::to_string(look.AccentPaint) + "-" + std::to_string(look.Rims);
	}

	const char* FinishName(PaintFinish finish)
	{
		constexpr const char* names[] = { "Gloss", "Metallic", "Pearl", "Candy", "Satin", "Matte", "Chrome", "Colour Shift" };
		static_assert(std::size(names) == static_cast<std::size_t>(PaintFinish::Count));
		return names[std::min(static_cast<std::size_t>(finish), std::size(names) - 1)];
	}

	const char* AccentsName(CarAccents accents)
	{
		constexpr const char* names[] = { "Factory", "None", "Racing Stripes", "Side Flash", "Two-Tone", "Stripes and Flash" };
		static_assert(std::size(names) == static_cast<std::size_t>(CarAccents::Count));
		return names[std::min(static_cast<std::size_t>(accents), std::size(names) - 1)];
	}

	const char* RimName(RimColor rims)
	{
		constexpr const char* names[] = { "Silver", "Gunmetal", "Black", "Gold", "Bronze", "Body Colour", "Accent Colour" };
		static_assert(std::size(names) == static_cast<std::size_t>(RimColor::Count));
		return names[std::min(static_cast<std::size_t>(rims), std::size(names) - 1)];
	}

	glm::vec3 BodyHalfExtents(BodyStyle style)
	{
		switch (style)
		{
		case BodyStyle::Hatch:
			return { 0.86f, 0.52f, 1.95f };
		case BodyStyle::Coupe:
			return { 0.92f, 0.48f, 2.2f };
		case BodyStyle::Muscle:
			return { 0.97f, 0.5f, 2.4f };
		case BodyStyle::Super:
			return { 1.0f, 0.42f, 2.3f };
		case BodyStyle::HotRod:
			return { 0.9f, 0.5f, 2.1f };
		case BodyStyle::Monster:
			return { 1.3f, 0.7f, 2.4f };
		case BodyStyle::Pickup:
			return { 1.0f, 0.62f, 2.65f };
		case BodyStyle::Rally:
			return { 0.9f, 0.52f, 2.05f };
		case BodyStyle::GrandTourer:
			return { 0.98f, 0.47f, 2.35f };
		case BodyStyle::Interceptor:
			return { 0.95f, 0.55f, 2.45f };
		case BodyStyle::Sedan:
		case BodyStyle::Taxi:
			return { 0.92f, 0.6f, 2.3f };
		case BodyStyle::Van:
			return { 1.0f, 0.95f, 2.5f };
		case BodyStyle::Bus:
			return { 1.3f, 1.45f, 5.6f };
		case BodyStyle::Truck:
			return { 1.25f, 1.55f, 5.2f };
		default:
			return { 0.95f, 0.55f, 2.2f };
		}
	}

	float BodyWheelRadius(BodyStyle style)
	{
		switch (style)
		{
		case BodyStyle::Monster:
			return 0.9f;
		case BodyStyle::Pickup:
			return 0.46f;
		case BodyStyle::HotRod:
			return 0.42f;
		case BodyStyle::Bus:
		case BodyStyle::Truck:
			return 0.55f;
		case BodyStyle::Van:
			return 0.4f;
		case BodyStyle::Hatch:
		case BodyStyle::Rally:
			return 0.33f;
		default:
			return 0.36f;
		}
	}

	CarTuning MakeTuning(const CarStats& stats, BodyStyle style)
	{
		CarTuning t;
		const auto s = [](float v)
		{
			return std::clamp(v, 0.0f, 10.0f);
		};
		t.TopSpeed = 52.0f + s(stats.Speed) * 3.0f;
		t.BoostSpeed = t.TopSpeed + 10.0f + s(stats.Boost) * 1.6f;
		t.Accel = 9.0f + s(stats.Acceleration) * 1.4f;
		t.BoostAccel = 10.0f + s(stats.Boost) * 0.9f;
		t.Grip = 5.0f + s(stats.Handling) * 0.9f;
		t.TurnRate = 1.35f + s(stats.Handling) * 0.12f;
		t.HalfExtents = BodyHalfExtents(style);
		t.WheelRadius = BodyWheelRadius(style);
		t.RideHeight = t.HalfExtents.y + BodyClearance(style);
		const float volume = t.HalfExtents.x * t.HalfExtents.z;
		t.Mass = 780.0f * volume * (0.8f + s(stats.Strength) * 0.06f);
		t.TakedownPower = 0.6f + s(stats.Strength) * 0.09f;
		t.BoostFill = 0.85f + s(stats.Boost) * 0.07f;
		t.BoostDrain = 0.225f - s(stats.Boost) * 0.008f; // A full bar burns for five or six seconds.
		return t;
	}

	Session& CurrentSession()
	{
		static Session session;
		return session;
	}

	bool UseMph()
	{
		return mph;
	}

	void SetUseMph(bool value)
	{
		mph = value;
	}

	std::string FormatTime(float seconds)
	{
		seconds = std::max(seconds, 0.0f);
		const int minutes = static_cast<int>(seconds / 60.0f);
		const float rest = seconds - static_cast<float>(minutes) * 60.0f;
		char buffer[32];
		std::snprintf(buffer, sizeof(buffer), "%d:%05.2f", minutes, rest);
		return buffer;
	}

	std::string Ordinal(int place)
	{
		const char* suffix = "TH";
		const int lastTwo = place % 100;

		if (lastTwo < 11 || lastTwo > 13)
		{
			switch (place % 10)
			{
			case 1:
				suffix = "ST";
				break;
			case 2:
				suffix = "ND";
				break;
			case 3:
				suffix = "RD";
				break;
			default:
				break;
			}
		}

		return std::to_string(place) + suffix;
	}

} // namespace Game::Racing
