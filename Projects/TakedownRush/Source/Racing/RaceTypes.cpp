#include "Racing/RaceTypes.h"

#include "Racing/CarFiles.h"
#include "Racing/RaceFiles.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace TakedownRush
{

	namespace
	{

		constexpr int PaintTotal = PaintCount + WonPaintCount;

		// What the files say, with the names the views in it point at. It never changes once it is in
		// use: threads read it while another one is made.
		struct Garage
		{
			std::array<CarAsset, CarTypeCount> CarFiles;
			std::array<CarType, CarTypeCount> Cars{};
			std::array<PaintAsset, PaintTotal> Paints;
			std::array<CarHandling, CarTypeCount> Handling;
			std::array<int, CarTypeCount> CarPaints{};
		};

		std::unique_ptr<Garage> ReadGarage(std::string& wrong)
		{
			auto garage = std::make_unique<Garage>();
			Engine::DataAssets& data = GetRaceData();
			const auto complain = [&](const std::string& what) { wrong += (wrong.empty() ? "" : "; ") + what; };
			std::array<std::string, PaintTotal> paintPaths;
			std::array<std::string, CarTypeCount> carPaths;
			const auto readAll = [&]<typename T, std::size_t Count>(const char* folder, std::array<T, Count>& into, std::array<std::string, Count>& paths)
			{
				for (const auto& asset : data.LoadFolder<T>(folder))
				{
					const int number = Engine::GetFileNumber(asset.GetPath());

					if (number < 0 || number >= static_cast<int>(Count) || !paths[static_cast<std::size_t>(number)].empty())
					{
						complain(asset.GetPath() + ": a file here begins with a number of its own from 0 to " + std::to_string(Count - 1));
						continue;
					}

					paths[static_cast<std::size_t>(number)] = asset.GetPath();

					if (const auto object = asset.Get())
					{
						into[static_cast<std::size_t>(number)] = *object;
					}

					if (const std::string error = asset.GetError(); !error.empty())
					{
						complain(error);
					}
				}

				if (const auto missing = std::count(paths.begin(), paths.end(), std::string()); missing > 0)
				{
					complain(std::to_string(missing) + " files are missing in Assets/" + folder);
				}
			};
			readAll("Cars", garage->CarFiles, carPaths);
			readAll("Paints", garage->Paints, paintPaths);

			for (std::size_t i = 0; i < garage->Cars.size(); ++i)
			{
				const CarAsset& car = garage->CarFiles[i];
				garage->Cars[i] = { car.Name.c_str(), car.Tagline.c_str(), car.Style, car.Stats, car.EnginePitch };
				const auto handling = data.LoadNow(car.Tuning);

				if (const auto object = handling.Get())
				{
					garage->Handling[i] = *object;
				}

				if (const std::string error = handling ? handling.GetError() : carPaths[i].empty() ? std::string() : carPaths[i] + ": it has no Tuning"; !error.empty())
				{
					complain(error);
				}

				const auto paint = std::find(paintPaths.begin(), paintPaths.end(), car.Paint.Path);

				if (paint != paintPaths.end() && !car.Paint.Path.empty())
				{
					garage->CarPaints[i] = static_cast<int>(paint - paintPaths.begin());
				}
				else if (!carPaths[i].empty())
				{
					complain(carPaths[i] + ": its Paint is none of the garage's");
				}
			}

			return garage;
		}

		struct Garages
		{
			std::mutex Lock;
			std::atomic<const Garage*> Current = nullptr;
			std::atomic<std::uint64_t> Version = 0; // Of the files (GetRaceFilesVersion).
			std::uint64_t Revision = 0;				// Of the data assets.
			std::vector<std::unique_ptr<Garage>> All; // Somebody may still have a name of an old one.
		};

		Garages& AllGarages()
		{
			static Garages garages;
			return garages;
		}

		std::string Reload()
		{
			Garages& garages = AllGarages();
			const std::lock_guard lock(garages.Lock);
			const std::uint64_t version = GetRaceFilesVersion();
			std::string wrong;
			garages.Revision = GetRaceData().GetRevision();
			garages.All.push_back(ReadGarage(wrong));
			garages.Current = garages.All.back().get();
			garages.Version = version;
			return wrong;
		}

		const Garage& GetGarage()
		{
			Garages& garages = AllGarages();

			if (garages.Version.load() != GetRaceFilesVersion())
			{
				if (const std::string wrong = Reload(); !wrong.empty() && GetRaceFiles()) // Without any it is read again once there are.
				{
					std::cerr << "[Racing] " << wrong << '\n';
				}
			}

			return *garages.Current.load();
		}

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

	const CarHandling& GetCarHandling(int car)
	{
		return GetGarage().Handling[static_cast<std::size_t>(std::clamp(car, 0, CarTypeCount - 1))];
	}

	int GetCarPaint(int index)
	{
		return GetGarage().CarPaints[static_cast<std::size_t>(std::clamp(index, 0, CarTypeCount - 1))];
	}

	std::string ReloadCars()
	{
		GetRaceData().Reload();
		return Reload();
	}

	bool FollowCars()
	{
		if (AllGarages().Current.load() && AllGarages().Revision == GetRaceData().GetRevision())
		{
			return false;
		}

		if (const std::string wrong = Reload(); !wrong.empty() && GetRaceFiles())
		{
			std::cerr << "[Racing] " << wrong << '\n';
		}

		return true;
	}

	const CarType& GetCarType(int index)
	{
		return GetGarage().Cars[static_cast<std::size_t>(std::clamp(index, 0, CarTypeCount - 1))];
	}

	glm::vec3 GetPaint(int index)
	{
		return GetGarage().Paints[static_cast<std::size_t>(std::clamp(index, 0, PaintTotal - 1))].Color;
	}

	const char* PaintName(int index)
	{
		return GetGarage().Paints[static_cast<std::size_t>(std::clamp(index, 0, PaintTotal - 1))].Name.c_str();
	}

	namespace
	{

		const PaintAsset& PaintOf(const CarLook& look) { return GetGarage().Paints[static_cast<std::size_t>(std::clamp(look.Paint, 0, PaintTotal - 1))]; }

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

	float BodyClearance(BodyStyle style)
	{
		switch (style)
		{
		case BodyStyle::Monster:
			return 0.8f;
		case BodyStyle::Bus:
		case BodyStyle::Truck:
			return 0.32f;
		case BodyStyle::Pickup:
		case BodyStyle::Van:
			return 0.26f;
		case BodyStyle::Rally:
			return 0.2f;
		case BodyStyle::Super:
			return 0.12f;
		default:
			return 0.15f;
		}
	}

	std::vector<glm::vec3> WheelPositions(BodyStyle style)
	{
		const glm::vec3 he = BodyHalfExtents(style);
		const float r = BodyWheelRadius(style);
		const float y = -he.y - BodyClearance(style) + r;
		float track = he.x * 0.86f;
		float frontTrack = -1.0f;
		float front = -he.z * 0.66f;
		float rear = he.z * 0.66f;

		switch (style)
		{
		case BodyStyle::Monster:
			track = he.x + 0.05f;
			front = -he.z * 0.6f;
			rear = he.z * 0.62f;
			break;
		case BodyStyle::HotRod:
			// Front wheels tucked in a little: they stand free beside the narrow nose on the beam
			// axle (see Character), the fat rears fill their fenders.
			track = he.x * 0.92f;
			frontTrack = he.x * 0.82f;
			front = -he.z * 0.84f; // Out at the nose, the grille between them;
			rear = he.z * 0.6f;
			break;
		case BodyStyle::Bus:
			front = -he.z * 0.72f;
			rear = he.z * 0.6f;
			break;
		case BodyStyle::Truck:
			front = -he.z * 0.78f;
			rear = he.z * 0.74f;
			break;
		case BodyStyle::Super:
			front = -he.z * 0.64f;
			rear = he.z * 0.62f;
			break;
		default:
			break;
		}

		if (frontTrack < 0.0f)
		{
			frontTrack = track;
		}

		return { { -frontTrack, y, front }, { frontTrack, y, front }, { -track, y, rear }, { track, y, rear } };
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

	CarTuning MakeTuning(const CarStats& stats, BodyStyle style, int car)
	{
		CarTuning t;
		const auto s = [](float v)
		{
			return std::clamp(v, 0.0f, 10.0f);
		};
		const CarHandling& h = GetCarHandling(car);
		t.TopSpeed = h.TopSpeed + s(stats.Speed) * h.TopSpeedPerPoint;
		t.BoostSpeed = t.TopSpeed + h.BoostSpeed + s(stats.Boost) * h.BoostSpeedPerPoint;
		t.Accel = h.Acceleration + s(stats.Acceleration) * h.AccelerationPerPoint;
		t.BoostAccel = h.BoostAcceleration + s(stats.Boost) * h.BoostAccelerationPerPoint;
		t.Grip = h.Grip + s(stats.Handling) * h.GripPerPoint;
		t.TurnRate = h.TurnRate + s(stats.Handling) * h.TurnRatePerPoint;
		t.HalfExtents = BodyHalfExtents(style);
		t.WheelRadius = BodyWheelRadius(style);
		t.RideHeight = t.HalfExtents.y + BodyClearance(style);
		const float volume = t.HalfExtents.x * t.HalfExtents.z;
		t.Mass = h.MassPerArea * volume * (h.MassShare + s(stats.Strength) * h.MassSharePerPoint);
		t.TakedownPower = h.TakedownPower + s(stats.Strength) * h.TakedownPowerPerPoint;
		t.BoostFill = h.BoostFill + s(stats.Boost) * h.BoostFillPerPoint;
		t.BoostDrain = h.BoostDrain - s(stats.Boost) * h.BoostDrainPerPoint;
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

} // namespace TakedownRush
