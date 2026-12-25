#include "Play/ManCatGame.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "City/CityScene.h"

#include "Play/ManCatAutopilot.h"
#include "Ui/ManCatUi.h"

#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

// The HUD, in the spirit of the modern caped-crusader games: almost nothing on screen out of
// a fight (health, the objective, the gadget strip), and in a fight a big combo counter that
// glows when freeflow kicks in, its timer draining under it, the special moves lighting up
// as the meter fills, CRITICAL flashing on a rhythm strike, and an electric signal over every
// thug about to swing. How it looks is Assets/Ui/Hud.swimprefab; this says what is in it.
namespace ManCat
{

	namespace
	{

		using namespace Swim::UI;

		constexpr const char* SpecialNames[] = { "TAKEDOWN", "STORM", "WHIRL", "NINE LIVES" };
		constexpr const char* SpecialKeys[] = { "E", "Q", "R", "T" };
		constexpr const char* GadgetNames[] = { "CATERANG", "CLAW", "GEL", "ZAPPER", "ICE" };

		glm::vec4 Colour(std::uint32_t hex, float alpha = 1.0f)
		{
			const UiColor c = UiSrgbHex(hex, alpha);
			return { c.R, c.G, c.B, c.A };
		}

		void Show(Engine::UiView& view, std::string_view name, bool visible, float opacity = 1.0f)
		{
			view.SetVisible(name, visible);
			view.SetOpacity(name, std::clamp(opacity, 0.0f, 1.0f));
		}

	} // namespace

	void ManCatGame::BuildHud()
	{
		hud = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/Hud.swimprefab");
		Engine::UiView& view = hud->GetView();
		view.Repeat("Special", 4);

		for (std::size_t i = 0; i < 4; ++i)
		{
			Engine::UiView& chip = view.GetRow("Special", i);
			chip.SetText("Charging/Key", SpecialKeys[i]);
			chip.SetText("Ready/Key", SpecialKeys[i]);
			chip.SetText("Name", SpecialNames[i]);
		}

		view.Repeat("Gadget", 5);

		for (std::size_t i = 0; i < 5; ++i)
		{
			view.GetRow("Gadget", i).SetText("Key", std::to_string(i + 1));
		}

		view.Repeat("Rating/Row", 7);
		view.Repeat("Signal", 0);
		helpTime = 12.0f;
	}

	void ManCatGame::UpdateHud(float realDt)
	{
		auto* render = GetRenderServices();

		if (!hud || !render || !render->Ui)
		{
			return;
		}

		Engine::UiView& view = hud->GetView();
		hud->SetVisible(!GetSession().HideHud);
		hud->Update(realDt);
		const Player& p = player;
		const bool fighting = InFight();
		helpTime = std::max(0.0f, helpTime - realDt);
		char text[128];

		// Health.
		{
			const float health = std::clamp(p.Health / GetLevel().Rules.Health, 0.0f, 1.0f);
			const bool low = health < 0.3f;
			view.SetVisible("Health", !low);
			view.SetVisible("Low Health", low);
			view.SetValue("Health", health);
			view.SetValue("Low Health", health);
			view.SetText("Lives", std::to_string(p.Lives) + " LIVES");
			view.SetText("Xp", std::to_string(p.Xp) + " XP");
		}

		// The combo: big, pulsing on each hit, gold in a long freeflow.
		{
			const bool showCombo = p.Combo > 0 || fighting;
			view.SetVisible("Combo", showCombo);

			if (showCombo)
			{
				const std::uint32_t colour = p.Combo >= 15 ? Ui::Gold : (p.Freeflow ? Ui::White : Ui::Grey);
				view.SetText("Combo/Number", std::to_string(p.Combo) + "x");
				view.SetTextColor("Combo/Number", Colour(colour, p.Combo > 0 ? 1.0f : 0.45f));

				if (comboPulse > 0.8f && !comboHit)
				{
					view.Play("Hit");
				}

				comboHit = comboPulse > 0.8f;
				Show(view, "Critical", critFlash > 0.0f, critFlash * 1.5f);
				view.SetVisible("Freeflow", p.Freeflow);
				view.SetValue("Timer", std::clamp(p.ComboTimer / 2.2f, 0.0f, 1.0f));
				view.SetBackground("Timer/Fill", Colour(p.Freeflow ? Ui::Cyan : Ui::Grey));

				for (int i = 0; i < 4; ++i)
				{
					const float charge = std::clamp(float(p.Meter) / float(std::max(1, GetSpecialCost(i + 1))), 0.0f, 1.0f);
					Engine::UiView& chip = view.GetRow("Special", std::size_t(i));
					chip.SetVisible("Charging", charge < 1.0f);
					chip.SetVisible("Ready", charge >= 1.0f);
					chip.SetValue("Charging/Meter", charge);
				}
			}
		}

		// The objective and the autopilot tag.
		std::snprintf(text, sizeof(text), "ARENAS CLEARED %d/%d", clearedCount, int(city->Arenas.size()));
		view.SetText("Objective", text);
		view.SetVisible("Autopilot", autopilot != nullptr);

		// Gadgets.
		for (int i = 0; i < 5; ++i)
		{
			const bool selected = int(p.Selected) == i + 1;
			const float cooldowns[] = { 0.6f, 2.5f, 4.0f, 3.0f, 5.0f };
			Engine::UiView& chip = view.GetRow("Gadget", std::size_t(i));
			chip.SetVisible("Idle", !selected);
			chip.SetVisible("Chosen", selected);
			chip.SetValue("Cooldown", std::clamp(p.Cooldown[std::size_t(i + 1)] / cooldowns[i], 0.0f, 1.0f));
			chip.SetOpacity("Icon", selected ? 1.0f : 0.5f);

			static constexpr const char* Icons[] = { "Caterang", "Claw", "Gel", "Zapper", "Ice" };
			auto* content = GetContent();

			if (gadgetIcons[std::size_t(i + 1)] == 0 && content)
			{
				if (const auto picture = content->GetPicture("Textures/Icons/" + std::string(Icons[i]) + ".png"))
				{
					gadgetIcons[std::size_t(i + 1)] = picture->Texture;
					UiImage image;
					image.Texture = picture->Texture;
					image.Sampler = picture->Sampler;
					image.Size = { 36.0f, 36.0f };
					image.Tint = { 0.75f, 0.95f, 1.0f, 1.0f };
					chip.SetImage("Icon", image);
				}
			}
		}

		view.SetText("Tool", p.Aiming ? std::string("AIM  ") + GadgetNames[int(p.Selected) - 1] : GadgetNames[int(p.Selected) - 1]);
		view.SetVisible("Reticle", p.Aiming);

		// Messages.
		view.SetText(messageBig ? "Big Message" : "Message", messageText);
		Show(view, "Message", messageTime > 0.0f && !messageBig, messageTime * 2.5f);
		Show(view, "Big Message", messageTime > 0.0f && messageBig, messageTime * 2.5f);

		// Context hints (the grapnel when a ledge is in reach, the counter when a signal shows).
		std::string hint;

		if (p.Mode == PlayerMode::Perch)
		{
			hint = "MOVE OR JUMP TO DROP   F GRAPPLE";
		}
		else if (p.Mode == PlayerMode::Glide)
		{
			hint = p.Dive > 0.3f ? "RELEASE SHIFT TO PULL UP" : "HOLD SHIFT TO DIVE BOMB   F GRAPPLE";
		}
		else if (p.Mode == PlayerMode::Grapple && !p.Boost)
		{
			hint = "DOUBLE-TAP SPACE TO BOOST";
		}
		else if (fighting && p.Combo >= 5 && p.Meter >= 5)
		{
			hint = "SPECIAL READY   E  Q  R  T";
		}

		view.SetText("Hint", hint);
		view.SetVisible("Hint", !hint.empty());

		// The arena banner on arrival.
		const bool arenaShow = arenaBanner > 0.0f && activeArena >= 0;

		if (arenaShow)
		{
			view.SetText("Arena/Name", Ui::Tracked(arenaText));
			int hostiles = 0;
			int armed = 0;

			for (const Enemy& e : enemies)
			{
				if (e.Arena == activeArena && e.Alive())
				{
					++hostiles;
					armed += e.Armed ? 1 : 0;
				}
			}

			std::snprintf(text, sizeof(text), "%d HOSTILES   %d ARMED", hostiles, armed);
			view.SetText("Hostiles", text);
		}

		Show(view, "Arena", arenaShow, arenaBanner * 2.0f);
		view.SetOffset("Arena", { 0.0f, -20.0f * std::max(0.0f, arenaBanner - 3.0f) });

		// The fight rating.
		if (bannerTime > 0.0f)
		{
			std::vector<ClipId> unique = p.FightMoves;
			std::sort(unique.begin(), unique.end());
			unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
			std::snprintf(text, sizeof(text), "+%d XP", std::max(0, p.FightXp + p.FightCounters * 25 + p.FightCrits * 20 + p.FightSpecials * 60 +
															  p.FightGadgets * 15 + p.BestCombo * 15 + int(unique.size()) * 30 - p.FightDamage * 3));
			view.SetText("Reward", text);
			const std::pair<const char*, int> rows[] = { { "BEST COMBO", p.BestCombo }, { "HITS", p.FightHits }, { "COUNTERS", p.FightCounters },
				{ "CRITICAL STRIKES", p.FightCrits }, { "SPECIAL MOVES", p.FightSpecials }, { "GADGETS", p.FightGadgets }, { "MOVE VARIETY", int(unique.size()) } };

			for (std::size_t i = 0; i < std::size(rows); ++i)
			{
				Engine::UiView& row = view.GetRow("Rating/Row", i);
				row.SetText("Name", rows[i].first);
				row.SetText("Count", std::to_string(rows[i].second));
			}
		}

		Show(view, "Rating", bannerTime > 0.0f, bannerTime * 1.5f);
		Show(view, "Vision", visionBlend > 0.05f, visionBlend);
		Show(view, "Controls", showHelp || helpTime > 0.0f, showHelp ? 1.0f : helpTime);

		// Markers in the world: the grapple point, the counter signals, Cat Vision tags.
		auto* cameras = GetCameraSystem();

		if (!cameras || cameras->GetSurfaceWidth() == 0)
		{
			return;
		}

		UiDocument& doc = *hud->GetDocument();
		const UiRect bounds = doc.GetBounds(doc.GetRoot());
		const float toLogical = bounds.Width / float(cameras->GetSurfaceWidth());
		const float surfaceWidth = float(cameras->GetSurfaceWidth());
		const float surfaceHeight = float(cameras->GetSurfaceHeight());
		const auto project = [&](const glm::vec3& at) -> std::optional<glm::vec2>
		{
			if (const auto screen = cameras->WorldToScreen(at); screen && screen->z > 0.3f && screen->x > 0.0f && screen->x < surfaceWidth &&
				screen->y > 0.0f && screen->y < surfaceHeight)
			{
				return glm::vec2(screen->x * toLogical, screen->y * toLogical);
			}

			return std::nullopt;
		};

		{
			bool show = false;

			if (ledge && !fighting && p.Mode != PlayerMode::Dead && p.Mode != PlayerMode::Grapple)
			{
				if (const auto at = project(ledge->Point))
				{
					view.SetOffset("Ledge", *at);
					show = true;
				}
			}

			view.SetVisible("Ledge", show);
		}

		// The signals: three bars over a thug about to swing (cyan), amber for a bat, white for
		// a ninja's quick strike, green over a chair in the air.
		struct Signal
		{
			glm::vec2 At;
			std::uint32_t Colour;
			float Urgency;
		};
		std::vector<Signal> signals;
		const auto signal = [&](const glm::vec3& at, std::uint32_t colour, float urgency)
		{
			if (const auto screen = project(at))
			{
				signals.push_back({ *screen, colour, urgency });
			}
		};

		for (const Enemy& e : enemies)
		{
			const bool windup = e.State == EnemyState::Windup || e.State == EnemyState::Attack;

			if ((windup || e.State == EnemyState::ChairWindup) && glm::length(e.Position - p.Position) < 25.0f)
			{
				const float urgency = e.State == EnemyState::Attack ? 1.0f : std::clamp(1.0f - e.Timer / std::max(0.1f, e.Windup), 0.0f, 1.0f);
				const std::uint32_t colour = e.State == EnemyState::ChairWindup ? Ui::Green
					: e.Kind == Look::BatThug								 ? Ui::Amber
					: e.Kind == Look::Ninja									 ? Ui::Ice
																			 : Ui::Cyan;
				signal(JointWorld(e, Head) + glm::vec3(0.0f, 0.45f, 0.0f), colour, urgency);
			}
		}

		for (const Chair& chair : chairs)
		{
			if (chair.Status == Chair::State::Thrown && glm::length(chair.Velocity) > 5.0f)
			{
				signal(chair.Position + glm::vec3(0.0f, 0.6f, 0.0f), Ui::Green, 1.0f);
			}
		}

		// Those of before stay for the next ones, unseen.
		signalCount = std::max(signalCount, signals.size());
		view.Repeat("Signal", signalCount);

		for (std::size_t i = 0; i < signalCount; ++i)
		{
			Engine::UiView& mark = view.GetRow("Signal", i);
			mark.SetVisible("", i < signals.size());

			if (i < signals.size())
			{
				const Signal& one = signals[i];
				mark.SetOffset("", one.At);
				const glm::vec4 colour = Colour(one.Colour, 0.75f + 0.25f * one.Urgency);

				for (const char* bar : { "Left", "Middle", "Right" })
				{
					mark.SetBackground(bar, colour);
				}

				// Larger as the blow comes.
				if (const UiNodeId bars = mark.Find("Bars"))
				{
					UiStyle style = doc.GetStyle(bars);
					style.Scale = 1.0f + 0.35f * one.Urgency;
					doc.SetStyle(bars, style);
				}
			}
		}
	}

} // namespace ManCat
