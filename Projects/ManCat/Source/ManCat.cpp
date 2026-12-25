#include "City/CityScene.h"
#include "City/ManCatLook.h"
#include "City/TitleScene.h"
#include "Scenes/ManCatScenes.h"
#include "Ui/ManCatLoadingCard.h"
#include "Ui/ManCatUi.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Project/GameModule.h"

// What the editor and a program of the game see of it (Docs/ManCat.md).
SWIM_GAME(ManCat)
{
	Swim::Jobs::ResumeWork();
	ManCat::RegisterCityTypes(types);
	ManCat::RegisterTitleTypes(types);
	ManCat::Ui::RegisterFonts(types);
	ManCat::LoadingCard::RegisterTypes(types);
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<ManCat::CityPlay>(context);
			}

			return std::make_unique<ManCat::CityPreview>(context);
		});
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<ManCat::TitlePlay>(context);
			}

			return std::make_unique<ManCat::TitlePreview>(context);
		});
	types.SceneClass<ManCat::ManCatOpening>("ManCatOpening", ManCat::LoadingCard::Cover);
	types.SceneClass<ManCat::ManCatLoading>("ManCatLoading", ManCat::LoadingCard::Cover);
	types.SceneClass<ManCat::ManCatMenu>("ManCatMenu", ManCat::LoadingCard::Cover);
	types.SceneClass<ManCat::ManCatGame>("ManCat", ManCat::LoadingCard::Cover);
	types.Commands(
		[](Swim::Commands::CommandRegistry& commands)
		{
			Engine::GameGraphics::RegisterCommands(commands, ManCat::GraphicsSettings());
			ManCat::RegisterCommands(commands);
		});
	types.AtEnd(
		[](bool forGood)
		{
			ManCat::SetPlayedCity(nullptr);
			ManCat::SetPlayedTitle(nullptr);

			if (forGood)
			{
				Swim::Jobs::StopWork();
			}
		});
}
