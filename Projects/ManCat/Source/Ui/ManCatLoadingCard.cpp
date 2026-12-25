#include "Ui/ManCatLoadingCard.h"

#include "Engine/Runtime/LoadingCard.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Project/DataAssets.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Ui/ManCatUi.h"

#include <cmath>
#include <memory>

namespace ManCat::LoadingCard
{

	namespace
	{

		constexpr float TipSeconds = 6.5f;

		class CatCard : public Engine::LoadingCard
		{

		  public:

			CatCard() : LoadingCard(0, TipSeconds, 5.0f) {}

		  protected:

			void Build(Engine::UiRuntime& ui, const std::string&) override
			{
				UsePrefab(ui, "Assets/Ui/LoadingCard.swimprefab");
				Engine::SceneContent* content = ui.GetLibrary()->GetContent();
				tips = content ? content->GetData().LoadNow<LoadingTips>("Loading Tips.swimdata").Get() : nullptr;
				SetTipCount(tips ? static_cast<int>(tips->Tips.size()) : 0);
			}

			void ShowTip(Engine::UiRuntime&, int tip) override
			{
				const LoadingTip& shown = tips->Tips[static_cast<std::size_t>(tip)];
				GetView()->SetText("Tip/Kind", Ui::Tracked(shown.Kind));
				GetView()->SetText("Tip/Title", shown.Title);
				GetView()->SetText("Tip/Text", shown.Text);
				GetView()->Play("Tip");
			}

			void Animate(Engine::UiRuntime&, float, float) override
			{
				GetView()->SetValue("Bar", GetBar());
				// The eyes blink now and then.
				const bool blink = std::fmod(GetTime(), 3.1f) > 2.95f;
				GetView()->SetVisible("Eyes", !blink);
				GetView()->SetVisible("Eyes Shut", blink);
			}

		  private:

			std::shared_ptr<const LoadingTips> tips; // As they were when the card went up.

		};

		// Never destroyed: at the very end the UI system it draws with is gone already.
		CatCard& Card()
		{
			static CatCard& card = *new CatCard;
			return card;
		}

	} // namespace

	void RegisterTypes(Engine::TypeRegistry& types)
	{
		types.Struct<LoadingTip>("Loading Tip")
			.Field("Title", &LoadingTip::Title)
			.Field("Kind", &LoadingTip::Kind, { .Tooltip = "The small line over it: COMBAT, TRAVEL..." })
			.Field("Text", &LoadingTip::Text);
		types.Data<LoadingTips>("Loading Tips", { .Tooltip = "What the loading screen tells, one at a time." }).Field("Tips", &LoadingTips::Tips);
	}

	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown) { Card().Cover(ui, scene, shown); }

	void Hold(Engine::UiRuntime& ui, bool held) { Card().Hold(ui, held, {}); }

	void Update(Engine::Scene& scene, float dt, float progress) { Card().Update(scene, dt, progress); }

} // namespace ManCat::LoadingCard
