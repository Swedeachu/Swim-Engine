#include "Racing/RaceLoadingCard.h"

#include "Engine/Runtime/LoadingCard.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Racing/CourseFile.h"
#include "Racing/RaceTypes.h"
#include "Racing/Track.h"
#include "Engine/Runtime/ScreenSwipe.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <string>

namespace TakedownRush::LoadingCard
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
			{ "TAKEDOWNS", "Slam a rival into a wall or into traffic to wreck them and fill your boost." },
			{ "BOOST", "Save boost for the straights. Burn it into a corner and you are a wreck." },
			{ "DRIFTING", "Tap drift as you turn in and hold the slide round. Drifting earns boost." },
			{ "DRIFT ASSIST", "Drift assist helps the car round corners. Set it from OFF to STRONG in the event settings." },
			{ "NEAR MISSES", "Skim past traffic without touching it for a burst of boost." },
			{ "ONCOMING", "The wrong side of the road pays out boost the whole time you survive it." },
			{ "TRAFFIC CHECKS", "Cars going your way can be shunted aside. Oncoming ones cannot." },
			{ "REVENGE", "The rival who wrecked you last is marked. Take them out to settle it." },
			{ "SHORTCUTS", "Watch the barriers: some tracks hide a quicker way round." },
			{ "SOUNDTRACK", "LB and RB step back and forward through your music." },
			{ "LOOK BACK", "Hold Q or click the right stick to see who is closing in." },
			{ "CAMERA", "Press C or Back to change the camera." },
		};

		class RaceCard : public Engine::LoadingCard
		{

		  public:

			RaceCard() : LoadingCard(static_cast<int>(std::size(Tips)), TipSeconds, 6.0f) {}

			void CoverWith(Engine::UiRuntime& ui, const std::string& scene, float shown)
			{
				Check(ui);
				swiped = shown > 0.0f && (swiped || Engine::ScreenSwipe::Active());
				Cover(ui, scene, swiped ? 0.0f : shown);
			}

			void SetBacking(bool value)
			{
				backing = hidden || !value ? backing : 1.0f; // Down at once, up slowly.
				hidden = value;
			}

			void SetGoing(bool value) { going = value; }

		  protected:

			std::string GetKey(const std::string& scene) override
			{
				const Session& session = CurrentSession();
				return scene != "RacingMenu" ? std::to_string(session.Track + session.Route * TrackCount) + EventName(session) : "title";
			}

			void Build(Engine::UiRuntime& ui, const std::string& scene) override
			{
				const bool course = scene != "RacingMenu"; // The menu has its own heading there.
				const Session& session = CurrentSession();
				Engine::UiView& card = UsePrefab(ui, "Assets/Ui/LoadingCard.swimprefab");
				going = false;
				card.SetVisible("Heading", course);

				if (course)
				{
					const TrackTheme& theme = GetTrackTheme(session.Track);
					std::string road = GetCourse(session.Track + session.Route * TrackCount).RouteName;
					std::transform(road.begin(), road.end(), road.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
					card.SetText("Heading/Event", EventName(session) + "  -  " + theme.Region);
					card.SetText("Heading/Track", theme.Name);
					card.SetText("Heading/Road", road);
				}

				// Between the races of a Grand Prix: the points so far.
				const GrandPrix& cup = session.Cup;
				const bool table = course && cup.On && !cup.Table.empty();
				card.SetVisible("Standings", table);

				if (table)
				{
					card.Repeat("Driver", cup.Table.size());

					for (std::size_t place = 0; place < cup.Table.size(); ++place)
					{
						const bool own = cup.Table[place] == 0;
						const GrandPrix::Driver& driver = cup.Drivers[static_cast<std::size_t>(cup.Table[place])];
						Engine::UiView& row = card.GetRow("Driver", place);
						const std::string in = own ? "Own/" : "Other/";
						row.SetVisible("Own", own);
						row.SetVisible("Other", !own);
						row.SetText(in + "Place", Ordinal(static_cast<int>(place) + 1));
						row.SetText(in + "Name", driver.Name);
						row.SetText(in + "Points", std::to_string(driver.Points));
					}
				}
			}

			void ShowTip(Engine::UiRuntime&, int tip) override
			{
				GetView()->SetText("Tip/Title", Tips[tip].Title);
				GetView()->SetText("Tip/Text", Tips[tip].Text);
				GetView()->Play("Tip");
			}

			void Animate(Engine::UiRuntime&, float dt, float) override
			{
				backing = std::clamp(backing + (hidden ? dt : -dt) * 4.0f, 0.0f, 1.0f);
				GetView()->SetOpacity("Backing", backing);
				GetView()->SetValue("Bar", GetBar());
				GetView()->SetOpacity("Status", going && std::fmod(GetTime(), 0.5f) > 0.32f ? 0.35f : 1.0f);
			}

			void Removed() override
			{
				swiped = false;
				hidden = false;
				going = false;
				backing = 0.0f;
			}

		  private:

			bool swiped = false; // The engine's cover has nothing to do: a swipe hides the switch.
			bool hidden = false; // Nothing to see behind it yet.
			bool going = false;	 // The bar is full, about to switch.
			float backing = 0.0f;

		};

		// Never destroyed: at the very end the UI system it draws with is gone already.
		RaceCard& Card()
		{
			static RaceCard& card = *new RaceCard;
			return card;
		}

	} // namespace

	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown) { Card().CoverWith(ui, scene, shown); }

	void Hold(Engine::UiRuntime& ui, bool held, const std::string& scene) { Card().Hold(ui, held, scene); }

	void Update(Engine::Scene& scene, float dt, float progress, bool ready, float opacity)
	{
		Card().SetGoing(ready);
		Card().Update(scene, dt, progress, opacity);
	}

	void SetBacking(bool hidden) { Card().SetBacking(hidden); }

} // namespace TakedownRush::LoadingCard
