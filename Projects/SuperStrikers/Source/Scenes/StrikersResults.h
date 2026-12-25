#pragma once

#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Scene/Scene.h"
#include "StrikersGraphics.h"
#include "StrikersAudio.h"
#include "StrikersInput.h"
#include "Ui/StrikersGlyphs.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersRows.h"
#include "Ui/StrikersShowcase.h"

#include <memory>
#include <string>

namespace SuperStrikers
{

	// After a Super Strikers match (SuperStrikers::CurrentSession().Result...): the score, who got the
	// goals, both sides' numbers, the player of the match in person, and what to do next.
	class StrikersResults : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void Build();
		void Leave(const std::string& command);
		void ToMenu(const char* page);

		Engine::GameGraphics::Look look{ SuperStrikers::GraphicsSettings() };
		SuperStrikers::StrikersInput input;
		SuperStrikers::StrikersMusic music;
		SuperStrikers::Showcase showcase;
		std::unique_ptr<Engine::UiPage> page;
		SuperStrikers::RowList list;
		SuperStrikers::PromptRow legend;
		int clickedPrompt = -1;
		int shownFor = 0;
		bool artThere = false; // When the page was filled.
		bool leaving = false;

	};

} // namespace SuperStrikers
