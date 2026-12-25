#include "Ui/StrikersLoadingCard.h"

#include "Engine/Runtime/LoadingCard.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "StrikersSession.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersLook.h"

#include <array>
#include <cmath>
#include <iterator>
#include <string>

namespace SuperStrikers::LoadingCard
{

	namespace
	{

		constexpr float TipSeconds = 6.0f;

		struct Tip
		{
			const char* Title;
			const char* Text;
		};

		constexpr Tip Tips[] = {
			{ "HYPE", "Goals are not all that counts. Skill moves, tackles and perfect passes fill your side's hype." },
			{ "SUPER STRIKES", "With full hype, hold the shot near their goal. Stop the needle in the green, twice." },
			{ "HOT BALL", "Pass it quickly from foot to foot and the ball heats up. A hot ball is a hard one to hold." },
			{ "THROUGH BALLS", "Play it where the runner is going, not where the runner is." },
			{ "BEAT YOUR MAN", "A skill move works when the tackle is on its way. Too early and it is just dancing." },
			{ "OFF THE BOARDS", "The walls never lose the ball. Play a pass off them round a defender." },
			{ "SLIDES", "A slide that misses leaves you on the ground. Stay on your feet until you are sure." },
			{ "CAPTAIN'S MOVE", "Every captain has one of their own. It comes back sooner when you play well." },
			{ "POWER-UPS", "Earned, not found: win tackles, beat a player, make the keeper work." },
			{ "THE KEEPER", "Send your keeper out when somebody is through alone. Not a moment later." },
			{ "SLIDERS", "Everything in the game can be turned while you play: pause and open SLIDERS." },
			{ "WEATHER", "Rain makes the ball skid, snow slows it down and the wind takes the high ones." },
		};

		// Assets/Ui/LoadingCard.swimprefab: the two sides of a match, or the game's name.
		class Card : public Engine::LoadingCard
		{

		  public:

			Card() : LoadingCard(static_cast<int>(std::size(Tips)), TipSeconds, 6.0f) {}

			void CoverWith(Engine::UiRuntime& ui, const std::string& scene, float shown)
			{
				Check(ui);
				swiped = shown > 0.0f && (swiped || Engine::ScreenSwipe::Active());
				Cover(ui, held.empty() ? scene : held, swiped ? 0.0f : shown);
			}

			void HoldFor(Engine::UiRuntime& ui, bool value, const std::string& scene)
			{
				held = value ? scene : std::string();
				Hold(ui, value, scene);
			}

			void SetGoing(bool value) { going = value; }

		  protected:

			std::string GetKey(const std::string& scene) override
			{
				if (scene != "StrikersMatch")
				{
					return "title";
				}

				const Session& session = CurrentSession();
				const MatchSetup setup = MakeSetup(session);
				return std::to_string(setup.Teams[0]) + "-" + std::to_string(setup.Teams[1]) + "-" + std::to_string(setup.Stadium) + "-" + std::to_string(static_cast<int>(session.Mode)) + "-" +
					std::to_string(session.CupFixture);
			}

			void Build(Engine::UiRuntime& ui, const std::string& scene) override
			{
				Engine::UiView& card = UsePrefab(ui, "Assets/Ui/LoadingCard.swimprefab");
				const Session& session = CurrentSession();
				const bool match = scene == "StrikersMatch" && session.Mode != PlayMode::Arena;
				going = painted = false;
				card.SetVisible("Title", !match);
				card.SetVisible("Versus", match);

				if (!match)
				{
					return;
				}

				const MatchSetup setup = MakeSetup(session);
				const auto& fixtures = session.Cup.Fixtures();
				const bool cup = session.Mode == PlayMode::Cup && session.CupFixture >= 0 && session.CupFixture < static_cast<int>(fixtures.size());
				const auto colours = Kit::MatchColours(setup.Teams[0], setup.Teams[1]);
				teams = setup.Teams;

				for (std::size_t i = 0; i < 2; ++i)
				{
					const std::string side = Sides[i];
					const TeamInfo& team = GetTeam(teams[i]);
					card.SetBackground(side, Rgb(colours[i]));
					card.SetText(side + "/Captain/Text", Kit::Upper(team.Captain));
					card.SetText(side + "/Club/Text", Kit::Upper(team.Name));
				}

				const StadiumInfo& ground = GetStadium(setup.Stadium);
				card.SetText("Ground/Text", Kit::Upper(ground.Name));
				card.SetText("Place/Text", cup ? session.Cup.RoundName(fixtures[static_cast<std::size_t>(session.CupFixture)].Round) : Kit::Upper(ground.Place));
			}

			void ShowTip(Engine::UiRuntime&, int tip) override
			{
				GetView()->SetText("Tip/Title", Tips[tip].Title);
				GetView()->SetText("Tip/Text", Tips[tip].Text);
				GetView()->Play("Tip");
			}

			void Animate(Engine::UiRuntime&, float, float) override
			{
				Engine::UiView& card = *GetView();
				painted = painted || (PaintCrest(card, "Home/Crest", teams[0]) && PaintCrest(card, "Away/Crest", teams[1]));
				card.SetValue("Bar", GetBar());
				card.SetOpacity("Status", going && std::fmod(GetTime(), 0.4f) > 0.25f ? 0.35f : 1.0f);
			}

			void Removed() override { swiped = going = false; }

		  private:

			static constexpr const char* Sides[] = { "Home", "Away" };

			std::array<int, 2> teams{};
			std::string held;	  // The scene it is held for.
			bool swiped = false;  // The engine's cover has nothing to do: a swipe hides the switch.
			bool going = false;	  // The bar is full, about to switch.
			bool painted = false; // The crests: their art was there.

		};

		// Never destroyed: at the very end the UI system it draws with is gone already.
		Card& Shown()
		{
			static Card& card = *new Card;
			return card;
		}

	} // namespace

	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown) { Shown().CoverWith(ui, scene, shown); }

	void Hold(Engine::UiRuntime& ui, bool held, const std::string& scene) { Shown().HoldFor(ui, held, scene); }

	void Update(Engine::Scene& scene, float dt, float progress, bool ready, float opacity)
	{
		Art::Update(scene);
		Shown().SetGoing(ready);
		Shown().Update(scene, dt, progress, opacity);
	}

} // namespace SuperStrikers::LoadingCard
