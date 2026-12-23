#include "Game/ManCat/ManCatGame.h"

#include "Game/ManCat/ManCatAutopilot.h"
#include "Game/ManCat/ManCatUi.h"

#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

// The HUD, in the spirit of the modern caped-crusader games: almost nothing on screen out of
// a fight (health, the objective, the gadget strip), and in a fight a big combo counter that
// glows when freeflow kicks in, its timer draining under it, the special moves lighting up
// as the meter fills, CRITICAL flashing on a rhythm strike, and an electric signal over every
// thug about to swing. Cat Vision adds its colour key and tags. Authored at 1080p.
namespace Game::ManCat
{

	namespace
	{

		using namespace Swim::UI;

		constexpr const char* SpecialNames[] = { "TAKEDOWN", "STORM", "WHIRL", "NINE LIVES" };
		constexpr const char* SpecialKeys[] = { "E", "Q", "R", "T" };
		constexpr int SpecialCosts[] = { 5, 8, 6, 12 };
		constexpr const char* GadgetNames[] = { "CATERANG", "CLAW", "GEL", "ZAPPER", "ICE" };

		UiStyle Sized(float w, float h)
		{
			UiStyle style;
			style.Width = UiLength::Pixels(w);
			style.Height = UiLength::Pixels(h);
			return style;
		}

		void Show(UiDocument& document, UiNodeId node, bool visible, float opacity = 1.0f)
		{
			if (!document.Contains(node))
			{
				return;
			}

			UiStyle style = document.GetStyle(node);

			if (style.Visible != visible || std::abs(style.Opacity - opacity) > 0.004f)
			{
				style.Visible = visible;
				style.Opacity = std::clamp(opacity, 0.0f, 1.0f);
				document.SetStyle(node, style);
			}
		}

	} // namespace

	void ManCatGame::BuildHud()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		auto& ui = *render->Ui;
		const Ui::FontSet& type = Ui::GetFonts(ui);
		hud = ui.CreateDocument();
		UiDocument& doc = *hud;
		nodes = HudNodes{};

		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		nodes.Root = CreateStyledNode(doc, doc.GetRoot(), page);
		const UiNodeId root = nodes.Root;

		// --- Top left: the emblem line, health, lives and XP. ---
		{
			UiStyle block = Ui::Pin(0.0f, 0.0f, 0.0f, 0.0f, 54.0f, 44.0f);
			block.Gap = 6.0f;
			const UiNodeId top = CreateStyledNode(doc, root, block);
			UiStyle row;
			row.Flow = UiFlow::Row;
			row.Gap = 12.0f;
			row.AlignItems = UiAlign::Center;
			const UiNodeId title = CreateStyledNode(doc, top, row);
			Ui::Label(doc, title, type.Label, Ui::Tracked("MAN CAT"), 15.0f, Ui::Cyan);
			nodes.Lives = Ui::Label(doc, title, type.Small, "9 LIVES", 14.0f, Ui::Grey);
			UiStyle bar = Sized(380.0f, 9.0f);
			bar.Background = UiSrgbHex(Ui::Ink, 0.65f);
			bar.BorderWidth = 1.0f;
			bar.BorderColor = UiSrgbHex(Ui::White, 0.25f);
			nodes.Health = CreateStyledNode(doc, top, bar);
			UiStyle fill = Sized(378.0f, 7.0f);
			fill.Margin = { 1.0f, 1.0f, 1.0f, 1.0f };
			fill.Background = UiSrgbHex(Ui::White, 0.95f);
			fill.BackgroundEnd = UiSrgbHex(Ui::Ice, 0.9f);
			fill.Gradient = UiGradient::Horizontal;
			nodes.HealthFill = CreateStyledNode(doc, nodes.Health, fill);
			nodes.Xp = Ui::Label(doc, top, type.Small, "0 XP", 14.0f, Ui::Grey);
		}

		// --- The combo block, under the health. ---
		{
			UiStyle block = Ui::Pin(0.0f, 0.0f, 0.0f, 0.0f, 50.0f, 150.0f);
			block.Gap = 2.0f;
			nodes.ComboBlock = CreateStyledNode(doc, root, block);
			UiStyle row;
			row.Flow = UiFlow::Row;
			row.AlignItems = UiAlign::End;
			row.Gap = 14.0f;
			const UiNodeId line = CreateStyledNode(doc, nodes.ComboBlock, row);
			nodes.Combo = Ui::Label(doc, line, type.Display, "0", 84.0f, Ui::White);
			UiStyle side;
			side.Gap = 0.0f;
			side.Margin = { 0.0f, 0.0f, 0.0f, 14.0f };
			const UiNodeId labels = CreateStyledNode(doc, line, side);
			nodes.Crit = Ui::Label(doc, labels, type.Label, Ui::Tracked("CRITICAL"), 22.0f, Ui::Gold);
			nodes.ComboLabel = Ui::Label(doc, labels, type.Label, Ui::Tracked("COMBO"), 18.0f, Ui::Grey);
			nodes.Freeflow = Ui::Label(doc, labels, type.Small, Ui::Tracked("FREEFLOW"), 14.0f, Ui::Cyan);
			UiStyle timer = Sized(260.0f, 3.0f);
			timer.Background = UiSrgbHex(Ui::White, 0.12f);
			nodes.ComboBar = CreateStyledNode(doc, nodes.ComboBlock, timer);
			UiStyle timerFill = Sized(260.0f, 3.0f);
			timerFill.Background = UiSrgbHex(Ui::Cyan, 1.0f);
			nodes.ComboBarFill = CreateStyledNode(doc, nodes.ComboBar, timerFill);

			// The special moves: a chip each, filling with the meter, lit when ready.
			UiStyle chips;
			chips.Flow = UiFlow::Row;
			chips.Gap = 6.0f;
			chips.Margin = { 0.0f, 12.0f, 0.0f, 0.0f };
			nodes.Specials = CreateStyledNode(doc, nodes.ComboBlock, chips);

			for (int i = 0; i < 4; ++i)
			{
				UiStyle chip = Sized(92.0f, 44.0f);
				chip.Background = UiSrgbHex(Ui::Ink, 0.7f);
				chip.BorderWidth = 1.0f;
				chip.BorderColor = UiSrgbHex(Ui::White, 0.15f);
				chip.Clip = true;
				nodes.Special[std::size_t(i)] = CreateStyledNode(doc, nodes.Specials, chip);
				UiStyle meter = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
				meter.Width = UiLength::Pixels(0.0f);
				meter.Height = UiLength::Pixels(3.0f);
				meter.Background = UiSrgbHex(Ui::Cyan, 0.9f);
				nodes.SpecialFill[std::size_t(i)] = CreateStyledNode(doc, nodes.Special[std::size_t(i)], meter);
				nodes.SpecialKey[std::size_t(i)] = Ui::Label(doc, nodes.Special[std::size_t(i)], type.Display, SpecialKeys[i], 20.0f, Ui::Dim,
					Ui::Pin(0.0f, 0.0f, 0.0f, 0.0f, 8.0f, 3.0f));
				Ui::Label(doc, nodes.Special[std::size_t(i)], type.Small, SpecialNames[i], 11.0f, Ui::Grey, Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 8.0f, -7.0f));
			}
		}

		// --- Top right: the objective. ---
		{
			UiStyle block = Ui::Pin(1.0f, 0.0f, 1.0f, 0.0f, -54.0f, 44.0f);
			block.AlignItems = UiAlign::End;
			block.Gap = 4.0f;
			const UiNodeId top = CreateStyledNode(doc, root, block);
			Ui::Label(doc, top, type.Small, Ui::Tracked("PORT FELINE"), 13.0f, Ui::Grey);
			nodes.Objective = Ui::Label(doc, top, type.Label, "ARENAS CLEARED 0/5", 19.0f, Ui::White);
			nodes.AutoLabel = Ui::Label(doc, top, type.Label, Ui::Tracked("AUTOPILOT"), 15.0f, Ui::Cyan);
		}

		// --- Bottom right: the gadget strip. ---
		{
			UiStyle block = Ui::Pin(1.0f, 1.0f, 1.0f, 1.0f, -54.0f, -48.0f);
			block.AlignItems = UiAlign::End;
			block.Gap = 6.0f;
			const UiNodeId bottom = CreateStyledNode(doc, root, block);
			nodes.GadgetName = Ui::Label(doc, bottom, type.Label, "CATERANG", 16.0f, Ui::White);
			UiStyle strip;
			strip.Flow = UiFlow::Row;
			strip.Gap = 5.0f;
			nodes.Gadgets = CreateStyledNode(doc, bottom, strip);

			for (int i = 0; i < 5; ++i)
			{
				UiStyle chip = Sized(60.0f, 50.0f);
				chip.Background = UiSrgbHex(Ui::Ink, 0.7f);
				chip.BorderWidth = 1.0f;
				chip.BorderColor = UiSrgbHex(Ui::White, 0.15f);
				chip.Clip = true;
				nodes.Gadget[std::size_t(i)] = CreateStyledNode(doc, nodes.Gadgets, chip);
				UiStyle cool = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f);
				cool.Width = UiLength::Percent(1.0f);
				cool.Height = UiLength::Pixels(0.0f);
				cool.Background = UiSrgbHex(Ui::Red, 0.35f);
				nodes.GadgetFill[std::size_t(i)] = CreateStyledNode(doc, nodes.Gadget[std::size_t(i)], cool);
				char key[4];
				std::snprintf(key, sizeof(key), "%d", i + 1);
				Ui::Label(doc, nodes.Gadget[std::size_t(i)], type.Display, key, 18.0f, Ui::White, Ui::Pin(0.0f, 0.0f, 0.0f, 0.0f, 6.0f, 2.0f));
				// The gadget's icon (its texture is set once it is on the GPU).
				UiStyle icon = Ui::Pin(0.5f, 0.5f, 0.5f, 0.5f, 6.0f, 2.0f);
				icon.Width = icon.Height = UiLength::Pixels(36.0f);
				nodes.GadgetIcon[std::size_t(i)] = CreateStyledNode(doc, nodes.Gadget[std::size_t(i)], icon);
			}
		}

		// --- Centre: messages, hints, the arena banner, the reticle. ---
		{
			UiStyle message = Ui::Pin(0.5f, 0.7f, 0.5f, 0.5f, 0.0f, 0.0f);
			message.TextAlign = Swim::Text::TextAlign::Center;
			nodes.Message = Ui::Label(doc, root, type.Display, "", 30.0f, Ui::White, message);
			UiStyle hint = Ui::Pin(0.5f, 1.0f, 0.5f, 1.0f, 0.0f, -56.0f);
			nodes.Hint = Ui::Label(doc, root, type.Label, "", 16.0f, Ui::Grey, hint);
			nodes.SubMessage = Ui::Label(doc, root, type.Small, "", 15.0f, Ui::Grey, Ui::Pin(0.5f, 0.7f, 0.5f, 0.0f, 0.0f, 26.0f));

			UiStyle banner = Ui::Pin(0.5f, 0.0f, 0.5f, 0.0f, 0.0f, 120.0f);
			banner.AlignItems = UiAlign::Center;
			banner.Gap = 6.0f;
			nodes.Arena = CreateStyledNode(doc, root, banner);
			Ui::Rule(doc, nodes.Arena, 420.0f, Ui::Cyan, 0.8f);
			nodes.BannerText = Ui::Label(doc, nodes.Arena, type.Display, "", 40.0f, Ui::White);
			nodes.ArenaDetail = Ui::Label(doc, nodes.Arena, type.Label, "", 17.0f, Ui::Amber);
			Ui::Rule(doc, nodes.Arena, 420.0f, Ui::Cyan, 0.8f);

			UiStyle reticle = Ui::Pin(0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f);
			reticle.Width = reticle.Height = UiLength::Pixels(30.0f);
			reticle.CornerRadius = 15.0f;
			reticle.BorderWidth = 2.0f;
			reticle.BorderColor = UiSrgbHex(Ui::Cyan, 0.95f);
			nodes.Reticle = CreateStyledNode(doc, root, reticle);
			UiStyle dot = Ui::Pin(0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f);
			dot.Width = dot.Height = UiLength::Pixels(4.0f);
			dot.CornerRadius = 2.0f;
			dot.Background = UiSrgbHex(Ui::White, 1.0f);
			CreateStyledNode(doc, nodes.Reticle, dot);

			UiStyle ledgeMark = Ui::Pin(0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.0f);
			ledgeMark.Width = ledgeMark.Height = UiLength::Pixels(22.0f);
			ledgeMark.CornerRadius = 3.0f;
			ledgeMark.BorderWidth = 2.0f;
			ledgeMark.BorderColor = UiSrgbHex(Ui::Cyan, 0.9f);
			ledgeMark.Background = UiSrgbHex(Ui::Cyan, 0.12f);
			nodes.Ledge = CreateStyledNode(doc, root, ledgeMark);
			Ui::Label(doc, nodes.Ledge, type.Display, "F", 13.0f, Ui::White, Ui::Pin(0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f));
		}

		// --- Right: the fight rating. ---
		{
			UiStyle panel = Ui::Pin(1.0f, 0.5f, 1.0f, 0.5f, -54.0f, -40.0f);
			panel.Width = UiLength::Pixels(380.0f);
			panel.Padding = { 22.0f, 18.0f, 22.0f, 18.0f };
			panel.Gap = 5.0f;
			panel.Background = UiSrgbHex(Ui::Ink, 0.0f);
			panel.BackgroundEnd = UiSrgbHex(Ui::Ink, 0.82f);
			panel.Gradient = UiGradient::Horizontal;
			nodes.Banner = CreateStyledNode(doc, root, panel);
			Ui::Label(doc, nodes.Banner, type.Small, Ui::Tracked("FIGHT COMPLETE"), 14.0f, Ui::Cyan);
			nodes.BannerDetail = Ui::Label(doc, nodes.Banner, type.Display, "", 44.0f, Ui::Gold);
			Ui::Rule(doc, nodes.Banner, 336.0f, Ui::Gold, 0.7f);

			for (auto& line : nodes.BannerLines)
			{
				line = Ui::Label(doc, nodes.Banner, type.Label, "", 17.0f, Ui::White);
			}
		}

		// --- Cat Vision: the mode name and the colour key. ---
		{
			UiStyle block = Ui::Pin(0.5f, 0.0f, 0.5f, 0.0f, 0.0f, 44.0f);
			block.AlignItems = UiAlign::Center;
			block.Gap = 6.0f;
			nodes.Vision = CreateStyledNode(doc, root, block);
			Ui::Label(doc, nodes.Vision, type.Label, Ui::Tracked("CAT VISION"), 18.0f, Ui::Cyan);
		}

		// --- The controls card. ---
		{
			UiStyle panel = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 50.0f, -50.0f);
			panel.Padding = { 18.0f, 14.0f, 18.0f, 14.0f };
			panel.Gap = 3.0f;
			panel.Background = UiSrgbHex(Ui::Ink, 0.78f);
			panel.BorderWidth = 1.0f;
			panel.BorderColor = UiSrgbHex(Ui::Cyan, 0.3f);
			nodes.HelpPanel = CreateStyledNode(doc, root, panel);
			Ui::Label(doc, nodes.HelpPanel, type.Label, Ui::Tracked("CONTROLS"), 14.0f, Ui::Cyan);
			const char* lines[] = { "WASD move   hold SPACE run   SPACE jump", "SPACE in the air: glide   W dive  S pull up   SHIFT steep dive",
				"F grapple   hold F / tap SPACE: grapnel boost", "LMB strike (in rhythm: critical)   mash on a stunned thug: beatdown",
				"RMB / V counter, then LMB riposte   MMB / X cape stun (x3 ultra)   double-tap SPACE hurdle / evade", "wheel / 1-5 gadgets (1-5 aims, double-tap: quickfire)   3 gel, look + double-tap 3: blow",
				"E Q R T specials   C Cat Vision   H hide this card" };

			for (const char* line : lines)
			{
				Ui::Label(doc, nodes.HelpPanel, type.Small, line, 14.0f, Ui::White);
			}
		}

		Engine::UiCanvas canvas;
		canvas.Document = hud;
		canvas.ReferenceHeight = 1080.0f;
		canvas.Interactive = false;
		canvas.Order = 5;
		hudCanvas = CreateEntity("Man Cat HUD");
		AddComponent<Engine::UiCanvas>(hudCanvas, canvas);
		helpTime = 12.0f;
	}

	void ManCatGame::UpdateHud(float realDt)
	{
		auto* render = GetRenderServices();

		if (!hud || !render || !render->Ui)
		{
			return;
		}

		UiDocument& doc = *hud;

		if (UiStyle page = doc.GetStyle(nodes.Root); page.Visible == GetSession().HideHud)
		{
			page.Visible = !page.Visible;
			doc.SetStyle(nodes.Root, page);
		}

		const Ui::FontSet& type = Ui::GetFonts(*render->Ui);
		const Player& p = player;
		const bool fighting = InFight();
		helpTime = std::max(0.0f, helpTime - realDt);
		char text[128];

		// Health.
		{
			auto style = doc.GetStyle(nodes.HealthFill);
			const float health = std::clamp(p.Health / 100.0f, 0.0f, 1.0f);
			style.Width = UiLength::Pixels(378.0f * health);
			const bool low = health < 0.3f;
			const float pulse = low ? 0.6f + 0.4f * std::sin(realTime * 8.0f) : 1.0f;
			style.Background = UiSrgbHex(low ? Ui::Red : Ui::White, 0.95f * pulse);
			style.BackgroundEnd = UiSrgbHex(low ? Ui::Amber : Ui::Ice, 0.9f * pulse);
			doc.SetStyle(nodes.HealthFill, style);
			std::snprintf(text, sizeof(text), "%d LIVES", p.Lives);
			Ui::SetText(doc, nodes.Lives, type.Small, text, 14.0f);
			std::snprintf(text, sizeof(text), "%d XP", p.Xp);
			Ui::SetText(doc, nodes.Xp, type.Small, text, 14.0f);
		}

		// The combo: big, pulsing on each hit, gold in a long freeflow.
		{
			const bool showCombo = p.Combo > 0 || fighting;
			Show(doc, nodes.ComboBlock, showCombo, showCombo ? 1.0f : 0.0f);

			if (showCombo)
			{
				std::snprintf(text, sizeof(text), "%dx", p.Combo);
				Ui::SetText(doc, nodes.Combo, type.Display, text, 84.0f);
				auto style = doc.GetStyle(nodes.Combo);
				style.Scale = 1.0f + 0.22f * comboPulse * comboPulse;
				style.TransformOrigin = { 0.0f, 1.0f };
				const std::uint32_t colour = p.Combo >= 15 ? Ui::Gold : (p.Freeflow ? Ui::White : Ui::Grey);
				style.TextColor = UiSrgbHex(colour, p.Combo > 0 ? 1.0f : 0.45f);
				doc.SetStyle(nodes.Combo, style);
				Show(doc, nodes.Crit, critFlash > 0.0f, std::min(1.0f, critFlash * 1.5f));
				Show(doc, nodes.Freeflow, p.Freeflow, 0.65f + 0.35f * std::sin(realTime * 6.0f));
				auto bar = doc.GetStyle(nodes.ComboBarFill);
				bar.Width = UiLength::Pixels(260.0f * std::clamp(p.ComboTimer / 2.2f, 0.0f, 1.0f));
				bar.Background = UiSrgbHex(p.Freeflow ? Ui::Cyan : Ui::Grey, 1.0f);
				doc.SetStyle(nodes.ComboBarFill, bar);

				for (int i = 0; i < 4; ++i)
				{
					const float charge = std::clamp(float(p.Meter) / float(SpecialCosts[i]), 0.0f, 1.0f);
					const bool ready = charge >= 1.0f;
					auto chip = doc.GetStyle(nodes.Special[std::size_t(i)]);
					const float glow = ready ? 0.7f + 0.3f * std::sin(realTime * 5.0f + float(i)) : 0.15f;
					chip.BorderColor = UiSrgbHex(ready ? Ui::Gold : Ui::White, glow);
					chip.Background = UiSrgbHex(ready ? 0x2a2210 : Ui::Ink, 0.75f);
					doc.SetStyle(nodes.Special[std::size_t(i)], chip);
					auto fill = doc.GetStyle(nodes.SpecialFill[std::size_t(i)]);
					fill.Width = UiLength::Pixels(92.0f * charge);
					fill.Background = UiSrgbHex(ready ? Ui::Gold : Ui::Cyan, 0.9f);
					doc.SetStyle(nodes.SpecialFill[std::size_t(i)], fill);
					Ui::SetColour(doc, nodes.SpecialKey[std::size_t(i)], ready ? Ui::Gold : Ui::Dim);
				}
			}
		}

		// The objective and the autopilot tag.
		std::snprintf(text, sizeof(text), "ARENAS CLEARED %d/%d", clearedCount, int(city->Arenas.size()));
		Ui::SetText(doc, nodes.Objective, type.Label, text, 19.0f);
		Show(doc, nodes.AutoLabel, autopilot != nullptr, 0.6f + 0.4f * std::sin(realTime * 3.0f));

		// Gadgets.
		for (int i = 0; i < 5; ++i)
		{
			const bool selected = int(p.Selected) == i + 1;
			const float cooldowns[] = { 0.6f, 2.5f, 4.0f, 3.0f, 5.0f };
			auto chip = doc.GetStyle(nodes.Gadget[std::size_t(i)]);
			chip.BorderColor = UiSrgbHex(selected ? Ui::Cyan : Ui::White, selected ? 0.95f : 0.15f);
			chip.BorderWidth = selected ? 2.0f : 1.0f;
			doc.SetStyle(nodes.Gadget[std::size_t(i)], chip);
			auto cool = doc.GetStyle(nodes.GadgetFill[std::size_t(i)]);
			cool.Height = UiLength::Pixels(50.0f * std::clamp(p.Cooldown[std::size_t(i + 1)] / cooldowns[i], 0.0f, 1.0f));
			doc.SetStyle(nodes.GadgetFill[std::size_t(i)], cool);

			if (gadgetIcons[std::size_t(i + 1)] == 0 && render->Materials)
			{
				gadgetIcons[std::size_t(i + 1)] = GadgetIconIndex(i + 1);

				if (gadgetIcons[std::size_t(i + 1)] != 0)
				{
					UiImage image;
					image.Texture = gadgetIcons[std::size_t(i + 1)];
					image.Sampler = render->Materials->GetSamplerIndex(false);
					image.Size = { 36.0f, 36.0f };
					image.Tint = { 0.75f, 0.95f, 1.0f, 1.0f };
					doc.SetImage(nodes.GadgetIcon[std::size_t(i)], image);
				}
			}

			Show(doc, nodes.GadgetIcon[std::size_t(i)], true, selected ? 1.0f : 0.5f);
		}

		Ui::SetText(doc, nodes.GadgetName, type.Label, p.Aiming ? std::string("AIM  ") + GadgetNames[int(p.Selected) - 1] : GadgetNames[int(p.Selected) - 1], 16.0f);
		Show(doc, nodes.Reticle, p.Aiming);

		// Messages.
		Ui::SetText(doc, nodes.Message, type.Display, messageText, messageBig ? 46.0f : 28.0f);
		Show(doc, nodes.Message, messageTime > 0.0f, std::min(1.0f, messageTime * 2.5f));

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

		Ui::SetText(doc, nodes.Hint, type.Label, hint, 16.0f);
		Show(doc, nodes.Hint, !hint.empty());

		// The arena banner on arrival.
		const bool arenaShow = arenaBanner > 0.0f && activeArena >= 0;

		if (arenaShow)
		{
			Ui::SetText(doc, nodes.BannerText, type.Display, Ui::Tracked(arenaText), 40.0f);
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
			Ui::SetText(doc, nodes.ArenaDetail, type.Label, text, 17.0f);
		}

		Show(doc, nodes.Arena, arenaShow, std::min(1.0f, arenaBanner * 2.0f));
		{
			auto style = doc.GetStyle(nodes.Arena);
			style.Translate = { 0.0f, -20.0f * std::max(0.0f, arenaBanner - 3.0f) };
			doc.SetStyle(nodes.Arena, style);
		}

		// The fight rating.
		if (bannerTime > 0.0f)
		{
			std::vector<ClipId> unique = p.FightMoves;
			std::sort(unique.begin(), unique.end());
			unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
			std::snprintf(text, sizeof(text), "+%d XP", std::max(0, p.FightXp + p.FightCounters * 25 + p.FightCrits * 20 + p.FightSpecials * 60 +
															  p.FightGadgets * 15 + p.BestCombo * 15 + int(unique.size()) * 30 - p.FightDamage * 3));
			Ui::SetText(doc, nodes.BannerDetail, type.Display, text, 44.0f);
			char line[64];
			const std::pair<const char*, int> rows[] = { { "BEST COMBO", p.BestCombo }, { "HITS", p.FightHits }, { "COUNTERS", p.FightCounters },
				{ "CRITICAL STRIKES", p.FightCrits }, { "SPECIAL MOVES", p.FightSpecials }, { "GADGETS", p.FightGadgets }, { "MOVE VARIETY", int(unique.size()) } };

			for (std::size_t i = 0; i < nodes.BannerLines.size(); ++i)
			{
				std::snprintf(line, sizeof(line), "%-18s %d", rows[i].first, rows[i].second);
				Ui::SetText(doc, nodes.BannerLines[i], type.Label, line, 17.0f);
			}
		}

		Show(doc, nodes.Banner, bannerTime > 0.0f, std::min(1.0f, bannerTime * 1.5f));
		Show(doc, nodes.Vision, visionBlend > 0.05f, visionBlend);
		Show(doc, nodes.HelpPanel, showHelp || helpTime > 0.0f, showHelp ? 1.0f : std::min(1.0f, helpTime));

		// Markers in the world: the grapple point, the counter signals, Cat Vision tags.
		auto* cameras = GetCameraSystem();

		if (!cameras || cameras->GetSurfaceWidth() == 0)
		{
			return;
		}

		const UiRect bounds = doc.GetBounds(nodes.Root);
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
					auto style = doc.GetStyle(nodes.Ledge);
					style.Offset = { at->x, at->y };
					style.Scale = 1.0f + 0.12f * std::sin(realTime * 7.0f);
					doc.SetStyle(nodes.Ledge, style);
					show = true;
				}
			}

			Show(doc, nodes.Ledge, show);
		}

		// The signals: three bars over a thug about to swing (cyan), amber for a bat, white for
		// a ninja's quick strike, green over a chair in the air.
		std::size_t used = 0;
		const auto signal = [&](const glm::vec3& at, std::uint32_t colour, float urgency)
		{
			const auto screen = project(at);

			if (!screen)
			{
				return;
			}

			if (used >= nodes.Counters.size())
			{
				UiStyle holder = Ui::Pin(0.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f);
				holder.Flow = UiFlow::Row;
				holder.Gap = 4.0f;
				holder.AlignItems = UiAlign::End;
				const UiNodeId node = CreateStyledNode(doc, nodes.Root, holder);
				std::array<UiNodeId, 3> bars{};

				for (int b = 0; b < 3; ++b)
				{
					UiStyle bar = Sized(5.0f, b == 1 ? 26.0f : 17.0f);
					bar.Background = UiSrgbHex(Ui::White, 1.0f);
					bars[std::size_t(b)] = CreateStyledNode(doc, node, bar);
				}

				nodes.Counters.push_back(node);
				nodes.CounterBars.push_back(bars);
			}

			const std::array<UiNodeId, 3> bars = nodes.CounterBars[used];
			const UiNodeId node = nodes.Counters[used++];
			auto style = doc.GetStyle(node);
			style.Visible = true;
			style.Offset = { screen->x, screen->y };
			style.Scale = 1.0f + 0.35f * urgency + 0.08f * std::sin(realTime * 30.0f);
			style.Opacity = 1.0f;
			doc.SetStyle(node, style);

			for (const UiNodeId bar : bars)
			{
				auto b = doc.GetStyle(bar);
				b.Background = UiSrgbHex(colour, 0.75f + 0.25f * urgency);
				doc.SetStyle(bar, b);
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

		for (std::size_t i = used; i < nodes.Counters.size(); ++i)
		{
			Show(doc, nodes.Counters[i], false);
		}

		// Cat Vision tags nothing with text: the outlines and colours say it all.
		std::size_t tagged = 0;

		for (std::size_t i = tagged; i < nodes.Tags.size(); ++i)
		{
			Show(doc, nodes.Tags[i], false);
		}
	}

} // namespace Game::ManCat
