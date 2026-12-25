#include "CourseBuilder.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "Racing/CourseScene.h"
#include "Racing/GarageScene.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceFonts.h"
#include "Racing/RaceLoadingCard.h"
#include "Racing/Making.h"
#include "Scenes/RacingMenu.h"
#include "Scenes/RacingPodium.h"
#include "Scenes/RacingRace.h"
#include "Scenes/RacingTour.h"

// What the editor and a program of the game see of it: its kinds of components, scenes and
// commands (Docs/TakedownRushTracks.md).
SWIM_GAME(TakedownRush)
{
	Swim::Jobs::ResumeWork();
	TakedownRush::RegisterCourseTypes(types);
	TakedownRush::RegisterCarTypes(types);
	TakedownRush::RegisterGarageTypes(types);
	TakedownRush::RegisterRaceLook(types);
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<TakedownRush::CourseRace>(context);
			}

			return std::make_unique<TakedownRush::CoursePreview>(context);
		});
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<TakedownRush::GaragePlay>(context);
			}

			return std::make_unique<TakedownRush::GaragePreview>(context);
		});
	types.SceneClass<TakedownRush::RacingMenu>("RacingMenu", TakedownRush::LoadingCard::Cover);
	types.SceneClass<TakedownRush::RacingRace>("RacingRace", TakedownRush::LoadingCard::Cover);
	types.SceneClass<TakedownRush::RacingPodium>("RacingPodium", TakedownRush::LoadingCard::Cover);
	types.SceneClass<TakedownRush::RacingTour>("RacingTour");
	types.Commands(
		[](Swim::Commands::CommandRegistry& commands)
		{
			TakedownRush::RegisterRaceCommands(commands);
		});
	types.AtEnd(
		[](bool forGood)
		{
			Engine::SharedMusic().Stop(0.0f);

			if (forGood)
			{
				Swim::Jobs::StopWork();
			}
		});
}
