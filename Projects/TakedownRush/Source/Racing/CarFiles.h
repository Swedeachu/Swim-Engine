#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Racing/RaceTypes.h"

#include <filesystem>
#include <string>

// The cars, paints and handling numbers: data assets of the project (docs/DataAssets.md of the
// engine; RaceFiles.h registers them):
//
//   Assets/Cars/<0-9>_<name>.swimdata      Car: one of the garage, in the garage's order
//   Assets/Cars/Handling.swimdata          Car Handling: what the five stats mean on the road
//   Assets/Paints/<0-21>_<name>.swimdata   Paint: 0-11 free, then one for each map
namespace TakedownRush
{

	struct CarAsset
	{
		std::string Name = "New Car";
		std::string Tagline;
		BodyStyle Style = BodyStyle::Coupe;
		CarStats Stats;
		float EnginePitch = 1.0f;
		Engine::DataRef<struct PaintAsset> Paint;	// It comes in this one.
		Engine::DataRef<struct CarHandling> Tuning; // What its stats mean on the road.
	};

	struct PaintAsset
	{
		std::string Name = "New Paint";
		glm::vec3 Color{ 0.8f, 0.1f, 0.1f };
		PaintFinish Finish = PaintFinish::Gloss;
		RimColor Rims = RimColor::Silver;
	};

	// Every number of MakeTuning: what a car has with a stat of 0, and what each point adds.
	struct CarHandling
	{
		float TopSpeed = 52.0f;
		float TopSpeedPerPoint = 3.0f;
		float BoostSpeed = 10.0f; // On top of the top speed.
		float BoostSpeedPerPoint = 1.6f;
		float Acceleration = 9.0f;
		float AccelerationPerPoint = 1.4f;
		float BoostAcceleration = 10.0f;
		float BoostAccelerationPerPoint = 0.9f;
		float Grip = 5.0f;
		float GripPerPoint = 0.9f;
		float TurnRate = 1.35f;
		float TurnRatePerPoint = 0.12f;
		float MassPerArea = 780.0f;
		float MassShare = 0.8f;
		float MassSharePerPoint = 0.06f;
		float TakedownPower = 0.6f;
		float TakedownPowerPerPoint = 0.09f;
		float BoostFill = 0.85f;
		float BoostFillPerPoint = 0.07f;
		float BoostDrain = 0.225f; // A full bar burns for five or six seconds.
		float BoostDrainPerPoint = 0.008f;
	};

	const CarHandling& GetCarHandling(int car);

} // namespace TakedownRush
