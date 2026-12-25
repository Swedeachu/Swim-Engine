#include "Art/CastLab.h"
#include "Art/StadiumLab.h"
#include "Art/StrikersNetLab.h"
#include "GameFiles.h"
#include "GroundScene.h"
#include "Scenes/StrikersMatch.h"
#include "Scenes/StrikersMenu.h"
#include "Scenes/StrikersResults.h"
#include "StrikersCommands.h"
#include "StrikersGraphics.h"
#include "Ui/MenuStage.h"
#include "Ui/StrikersLoadingCard.h"
#include "Ui/StrikersLook.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "Engine/Systems/Project/GameModule.h"

// What the editor and a program of the game see of it: its kinds of files and components, its
// scenes and commands (Docs/SuperStrikers.md).
SWIM_GAME(SuperStrikers)
{
	Swim::Jobs::ResumeWork();
	SuperStrikers::RegisterFileTypes(types);
	SuperStrikers::RegisterGroundTypes(types);
	SuperStrikers::RegisterStrikersLook(types);
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<SuperStrikers::GroundMatch>(context);
			}

			return std::make_unique<SuperStrikers::GroundPreview>(context);
		});
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<SuperStrikers::MenuPlay>(context);
			}

			return std::make_unique<SuperStrikers::MenuPreview>(context);
		});
	types.SceneClass<SuperStrikers::StrikersMenu>("StrikersMenu", SuperStrikers::LoadingCard::Cover);
	types.SceneClass<SuperStrikers::StrikersMatch>("StrikersMatch", SuperStrikers::LoadingCard::Cover);
	types.SceneClass<SuperStrikers::StrikersResults>("StrikersResults", SuperStrikers::LoadingCard::Cover);
	types.SceneClass<SuperStrikers::StrikersNetLab>("StrikersNetLab");
	types.SceneClass<SuperStrikers::StadiumLab>("StrikersStadiumLab");
	types.SceneClass<SuperStrikers::CastLab>("StrikersCastLab");
	types.Commands(
		[](Swim::Commands::CommandRegistry& commands)
		{
			Engine::GameGraphics::RegisterCommands(commands, SuperStrikers::GraphicsSettings());
			Engine::SharedMusic().SetDefaultFolder("", Engine::UserMusicFolder());
			SuperStrikers::RegisterCommands(commands);
		});
	types.AtEnd(
		[](bool forGood)
		{
			Engine::SharedMusic().Stop(0.0f);
			SuperStrikers::ForgetGroundScenes();
			SuperStrikers::ForgetMenuScene();

			if (forGood)
			{
				Swim::Jobs::StopWork();
			}
		});
}
