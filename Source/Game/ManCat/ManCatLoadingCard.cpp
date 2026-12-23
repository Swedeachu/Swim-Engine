#include "Game/ManCat/ManCatLoadingCard.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"
#include "Game/ManCat/ManCatUi.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iterator>
#include <random>

namespace Game::ManCat::LoadingCard
{

	namespace
	{

		using namespace Swim::UI;

		constexpr std::int32_t Order = 80; // Below the engine's own (90).
		constexpr float TipSeconds = 6.5f;
		constexpr float BarWidth = 140.0f;

		struct Tip
		{
			const char* Kind;
			const char* Title;
			const char* Text;
		};

		constexpr Tip Tips[] = {
			{ "COMBAT", "FREEFLOW", "Look at a thug and strike: Man Cat flies to him. Look at the next one and strike again. Keep the beat and the combo climbs." },
			{ "COMBAT", "COUNTER", "Lines flash over a thug about to swing. Right click (or Y) to parry, then strike straight back for a riposte that drops him." },
			{ "COMBAT", "CRITICAL STRIKE", "Strike again just as a blow lands. Critical strikes double the hit and the combo." },
			{ "COMBAT", "CAPE STUN", "Ninjas block what they can see coming. Stun them with the cape (X, or Shift in a fight)." },
			{ "COMBAT", "BEATDOWN", "Mash strike on a stunned thug, eight or more a second, and Man Cat pins him with a flurry that ends in a knockout." },
			{ "COMBAT", "CHAIRS", "A thug lifting a chair means it is coming your way. Counter it to send it straight back." },
			{ "COMBAT", "SPECIAL MOVES", "A long combo charges E, Q, R and T. Caterang Storm takes out everyone already on the floor." },
			{ "GADGETS", "QUICKFIRE", "Double-tap a gadget key to fire it at the nearest thug without stopping the fight." },
			{ "GADGETS", "EXPLOSIVE GEL", "Gadget 3 sticks a gel charge to the floor. Look at it until it glows, then double-tap 3 to blow it and everyone near it." },
			{ "GADGETS", "THE ZAPPER", "A ball of current that locks a thug in a seizure, then jumps to two more nearby." },
			{ "GADGETS", "ICE GRENADE", "Frozen thugs shatter at the next blow. Out cold, no getting up." },
			{ "TRAVEL", "GRAPNEL BOOST", "Hold F (or tap Space) while the grapnel reels you in: Man Cat launches high over the edge straight into a glide." },
			{ "TRAVEL", "DIVE AND PULL UP", "Gliding, W pitches down to build speed and S pulls up to trade it for height. Shift dives steep. Pull out of a fast dive to swoop." },
			{ "TRAVEL", "THE STORM", "Nothing flies past the storm wall over the sea. It turns every glide back to the city." },
			{ "DETECTIVE", "CAT VISION", "Press C. Red is armed, amber unarmed, blue is down for good. Chairs glow green." },
		};

		struct Card
		{
			std::shared_ptr<UiDocument> Document;
			std::uint32_t Overlay = 0;
			UiNodeId Root{};
			UiNodeId Emblem{};
			UiNodeId Fill{};
			UiNodeId TipKind{};
			UiNodeId TipTitle{};
			UiNodeId TipText{};
			std::array<UiNodeId, 2> Eyes{};
			int Tip = 0;
			float TipTime = 0.0f;
			float Time = 0.0f;
			float Bar = 0.0f;
			float Shown = 0.0f; // The engine's cover.
			bool Held = false;
			std::chrono::steady_clock::time_point Last;
		};

		// Never destroyed: at the very end the UI system it draws with is gone already.
		Card& State()
		{
			static Card& card = *new Card;
			return card;
		}

		// The same, for this UI: one built for another (the device was rebuilt) is gone with it.
		Card& State(const Engine::UiRuntime& ui)
		{
			static std::uint64_t serial = 0;
			Card& card = State();

			if (std::exchange(serial, ui.GetSerial()) != ui.GetSerial())
			{
				card.Document.reset();
				card.Shown = 0.0f; // The cover that was up went too.
			}

			return card;
		}

		void SetOpacity(UiDocument& document, UiNodeId node, float opacity)
		{
			auto style = document.GetStyle(node);
			style.Opacity = std::clamp(opacity, 0.0f, 1.0f);
			document.SetStyle(node, style);
		}

		int RandomTip()
		{
			static std::mt19937 random{ std::random_device{}() };
			return static_cast<int>(random() % std::size(Tips));
		}

		void ShowTip(Card& card, const Ui::FontSet& type, int index)
		{
			card.Tip = index % static_cast<int>(std::size(Tips));
			card.TipTime = 0.0f;
			Ui::SetText(*card.Document, card.TipKind, type.Small, Ui::Tracked(Tips[card.Tip].Kind), 15.0f);
			Ui::SetText(*card.Document, card.TipTitle, type.Display, Tips[card.Tip].Title, 42.0f);
			Ui::SetText(*card.Document, card.TipText, type.Small, Tips[card.Tip].Text, 22.0f);
		}

		void Remove(Card& card, Engine::UiRuntime& ui)
		{
			if (card.Document)
			{
				ui.RemoveOverlay(card.Overlay);
				ui.SetSceneOpacity(1.0f);
			}

			card = Card{};
		}

		void Build(Card& card, Engine::UiRuntime& ui)
		{
			const Ui::FontSet& type = Ui::GetFonts(ui);
			card.Document = ui.CreateDocument();
			UiDocument& document = *card.Document;
			UiStyle page;
			page.Width = page.Height = UiLength::Percent(1.0f);
			card.Root = CreateStyledNode(document, document.GetRoot(), page);
			// Letterbox bars and a shade low down, so the tip reads over the reel.
			UiStyle shade;
			shade.Absolute = true;
			shade.AnchorMin = { 0.0f, 0.5f };
			shade.AnchorMax = { 1.0f, 1.0f };
			shade.Background = UiSrgbHex(0x000000, 0.0f);
			shade.BackgroundEnd = UiSrgbHex(0x000000, 0.82f);
			shade.Gradient = UiGradient::Vertical;
			CreateStyledNode(document, card.Root, shade);

			for (const float edge : { 0.0f, 1.0f })
			{
				UiStyle bar;
				bar.Absolute = true;
				bar.AnchorMin = { 0.0f, edge };
				bar.AnchorMax = { 1.0f, edge };
				bar.Pivot = { 0.0f, edge };
				bar.Height = UiLength::Pixels(64.0f);
				bar.Background = UiSrgbHex(0x000000, 1.0f);
				CreateStyledNode(document, card.Root, bar);
			}

			// The emblem: two cat ears over a pair of eyes, faint and breathing, bottom right.
			UiStyle mark = Ui::Pin(1.0f, 1.0f, 1.0f, 1.0f, -120.0f, -110.0f);
			mark.AlignItems = UiAlign::Center;
			mark.Gap = 10.0f;
			card.Emblem = CreateStyledNode(document, card.Root, mark);
			UiStyle ears;
			ears.Flow = UiFlow::Row;
			ears.Gap = 34.0f;
			const UiNodeId earRow = CreateStyledNode(document, card.Emblem, ears);

			for (int i = 0; i < 2; ++i)
			{
				UiStyle ear;
				ear.Width = UiLength::Pixels(16.0f);
				ear.Height = UiLength::Pixels(26.0f);
				ear.CornerRadius = 3.0f;
				ear.Background = UiSrgbHex(Ui::Cyan, 0.9f);
				CreateStyledNode(document, earRow, ear);
			}

			UiStyle eyes;
			eyes.Flow = UiFlow::Row;
			eyes.Gap = 10.0f;
			const UiNodeId eyeRow = CreateStyledNode(document, card.Emblem, eyes);

			for (int i = 0; i < 3; ++i)
			{
				UiStyle dot;
				dot.Width = UiLength::Pixels(i == 1 ? 8.0f : 22.0f);
				dot.Height = UiLength::Pixels(8.0f);
				dot.CornerRadius = 4.0f;
				dot.Background = UiSrgbHex(i == 1 ? Ui::Dim : Ui::Cyan, 1.0f);
				const UiNodeId node = CreateStyledNode(document, eyeRow, dot);

				if (i != 1)
				{
					card.Eyes[static_cast<std::size_t>(i / 2)] = node;
				}
			}

			Ui::Label(document, card.Emblem, type.Small, Ui::Tracked("LOADING"), 13.0f, Ui::Grey);
			UiStyle trough;
			trough.Width = UiLength::Pixels(BarWidth);
			trough.Height = UiLength::Pixels(2.0f);
			trough.Background = UiSrgbHex(Ui::White, 0.12f);
			const UiNodeId bar = CreateStyledNode(document, card.Emblem, trough);
			UiStyle fill;
			fill.Width = UiLength::Pixels(0.0f);
			fill.Height = UiLength::Percent(1.0f);
			fill.Background = UiSrgbHex(Ui::Cyan, 1.0f);
			card.Fill = CreateStyledNode(document, bar, fill);

			// The tip, low on the left.
			UiStyle tipBox = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 120.0f, -110.0f);
			tipBox.Gap = 8.0f;
			const UiNodeId box = CreateStyledNode(document, card.Root, tipBox);
			card.TipKind = Ui::Label(document, box, type.Small, " ", 15.0f, Ui::Cyan);
			card.TipTitle = Ui::Label(document, box, type.Display, " ", 42.0f, Ui::White);
			Ui::Rule(document, box, 380.0f, Ui::Cyan, 0.7f);
			UiStyle text;
			text.Width = UiLength::Pixels(760.0f);
			text.TextWrap = Swim::Text::TextWrap::Word;
			text.LineSpacing = 1.15f;
			card.TipText = Ui::Label(document, box, type.Small, " ", 22.0f, Ui::Grey, text);
			ShowTip(card, type, RandomTip());
			card.Last = std::chrono::steady_clock::now();
			card.Overlay = ui.AddOverlay(card.Document, Order, 1080.0f, 1600.0f);
			ui.SetOverlayVisible(card.Overlay, true);
		}

		void Animate(Card& card, Engine::UiRuntime& ui)
		{
			UiDocument& document = *card.Document;
			const auto now = std::chrono::steady_clock::now();
			// A long frame (a scene switching) does not make it leap.
			const float dt = std::min(std::chrono::duration<float>(now - card.Last).count(), 0.05f);
			card.Last = now;
			card.Time += dt;
			card.TipTime += dt;

			if (card.TipTime > TipSeconds)
			{
				ShowTip(card, Ui::GetFonts(ui), card.Tip + 1 + RandomTip() % (static_cast<int>(std::size(Tips)) - 1));
			}

			const float opacity = card.Held ? 1.0f : card.Shown;
			SetOpacity(document, card.Root, opacity);
			// The scene shows behind it, but not the scene's menus and gauges: gone before it is half there.
			ui.SetSceneOpacity(std::clamp(1.0f - opacity * 2.0f, 0.0f, 1.0f));
			auto fill = document.GetStyle(card.Fill);
			fill.Width = UiLength::Pixels(BarWidth * std::clamp(card.Bar, 0.0f, 1.0f));
			document.SetStyle(card.Fill, fill);
			// The eyes blink now and then; the emblem breathes.
			const bool blink = std::fmod(card.Time, 3.1f) > 2.95f;

			for (const UiNodeId node : card.Eyes)
			{
				auto eye = document.GetStyle(node);
				eye.Height = UiLength::Pixels(blink ? 1.5f : 8.0f);
				document.SetStyle(node, eye);
			}

			SetOpacity(document, card.Emblem, 0.6f + 0.35f * std::sin(card.Time * 1.7f));
		}

	} // namespace

	void Cover(Engine::UiRuntime& ui, const std::string&, float shown)
	{
		Card& card = State(ui);
		card.Shown = shown;

		if (shown <= 0.0f && !card.Held)
		{
			Remove(card, ui);
			return;
		}

		if (!card.Document)
		{
			Build(card, ui);
		}

		if (!card.Held)
		{
			Animate(card, ui);
		}
	}

	void Hold(Engine::UiRuntime& ui, bool held)
	{
		Card& card = State(ui);
		card.Held = held;

		if (held)
		{

			if (!card.Document)
			{
				Build(card, ui);
			}
		}
		else if (card.Shown <= 0.0f)
		{
			Remove(card, ui);
		}
	}

	void Update(Engine::Scene& scene, float dt, float progress)
	{
		Card& card = State();
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui || !card.Document)
		{
			return;
		}

		card.Bar += (progress - card.Bar) * (1.0f - std::exp(-dt * 5.0f));
		Animate(card, *render->Ui);
	}

} // namespace Game::ManCat::LoadingCard
