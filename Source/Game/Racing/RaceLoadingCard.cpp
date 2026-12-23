#include "Game/Racing/RaceLoadingCard.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/RaceFonts.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/Track.h"
#include "Game/ScreenSwipe.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <iterator>
#include <random>
#include <vector>

namespace Game::Racing::LoadingCard
{

	namespace
	{

		using namespace Swim::UI;

		constexpr std::uint32_t Yellow = 0xffd21f;
		constexpr std::uint32_t Orange = 0xff7a12;
		constexpr std::uint32_t White = 0xf4f1ea;
		constexpr std::uint32_t Grey = 0xa9a49a;
		constexpr std::uint32_t Dark = 0x0b0a09;
		constexpr std::uint32_t Gold = 0xf2c14e;
		constexpr std::int32_t Order = 80; // Below the engine's own (90).
		constexpr float TipSeconds = 6.0f;
		constexpr float BarWidth = 560.0f;
		constexpr float BarHeight = 22.0f;
		constexpr float StripeAspect = 4.0f; // The tape's texture is 4 : 1.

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

		struct Card
		{
			std::shared_ptr<UiDocument> Document;
			std::uint32_t Overlay = 0;
			std::string Key; // What it was built for.
			UiNodeId Root{};
			UiNodeId TipTitle{};
			UiNodeId TipText{};
			UiNodeId Status{};
			UiNodeId Fill{};
			std::vector<std::pair<UiNodeId, float>> Tapes; // Hazard tape and its repeats.
			int Tip = 0;
			float TipTime = 0.0f;
			float Time = 0.0f;
			float Bar = 0.0f;
			float Shown = 0.0f;	   // The engine's cover.
			float HeldOpacity = 1.0f;
			bool Held = false;
			bool Swiped = false; // The engine's cover has nothing to do: a swipe hides the switch.
			bool Hidden = false; // Nothing to see behind it yet.
			float Backing = 0.0f;
			UiNodeId Back{};
			bool Going = false; // The bar is full, about to switch.
			std::chrono::steady_clock::time_point Last;
		};

		std::uint32_t hazardTexture = 0;
		std::uint32_t hazardSampler = 0;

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
				card.Tapes.clear();
				hazardTexture = 0;
			}

			return card;
		}

		void SetOpacity(UiDocument& document, UiNodeId node, float opacity)
		{
			auto style = document.GetStyle(node);
			style.Opacity = std::clamp(opacity, 0.0f, 1.0f);
			document.SetStyle(node, style);
		}

		void Tape(UiDocument& document, UiNodeId node, float repeat)
		{
			if (hazardTexture == 0)
			{
				return;
			}

			UiImage image;
			image.Texture = hazardTexture;
			image.Sampler = hazardSampler;
			image.Size = { 1.0f, 1.0f };
			image.Uv = { 0.0f, 0.0f, std::max(repeat, 0.01f), 1.0f }; // Stripes keep their shape; the sampler repeats.
			document.SetImage(node, image);
		}

		void ShowTip(Card& card, const RaceFontSet& fonts, int index)
		{
			card.Tip = index % static_cast<int>(std::size(Tips));
			card.TipTime = 0.0f;
			SetArcadeText(*card.Document, card.TipTitle, Tips[card.Tip].Title, fonts.Display, 40.0f);
			SetArcadeText(*card.Document, card.TipText, Tips[card.Tip].Text, fonts.Label, 24.0f, false);
		}

		int RandomTip()
		{
			static std::mt19937 random{ std::random_device{}() };
			return static_cast<int>(random() % std::size(Tips));
		}

		void Drop(Card& card, Engine::UiRuntime& ui)
		{
			if (card.Document)
			{
				ui.RemoveOverlay(card.Overlay);
				ui.SetSceneOpacity(1.0f);
			}

			card = Card{};
		}

		void Build(Card& card, Engine::UiRuntime& ui, bool course, const std::string& key)
		{
			const RaceFontSet& fonts = RaceFonts(ui);
			card.Key = key;
			card.Document = ui.CreateDocument();
			UiDocument& document = *card.Document;
			UiStyle page;
			page.Width = page.Height = UiLength::Percent(1.0f);
			card.Root = CreateStyledNode(document, document.GetRoot(), page);
			UiStyle back = page;
			back.Absolute = true;
			back.Background = UiSrgbHex(Dark);
			back.Opacity = card.Backing;
			card.Back = CreateStyledNode(document, card.Root, back);

			// Top left: where we are going.
			const Session& session = CurrentSession();
			const TrackTheme& theme = GetTrackTheme(session.Track);
			UiStyle head;
			head.Absolute = true;
			head.Offset = { 72.0f, 54.0f };
			head.Padding = { 26, 14, 40, 18 };
			head.Background = UiSrgbHex(Dark, 0.8f);
			head.BackgroundEnd = UiSrgbHex(Dark, 0.0f);
			head.Gradient = UiGradient::Horizontal;

			UiStyle small;
			small.TextColor = UiSrgbHex(Gold);
			UiStyle big;
			big.TextColor = UiSrgbHex(White);

			// The menu has its own heading there.
			if (course)
			{
				const UiNodeId heading = CreateStyledNode(document, card.Root, head);
				ArcadeLabel(document, heading, fonts.Label, EventName(session) + "  -  " + theme.Region, 24.0f, small);
				ArcadeLabel(document, heading, fonts.Display, theme.Name, 66.0f, big);
				std::string road = GetCourse(session.Track + session.Route * TrackCount).RouteName;
				std::transform(road.begin(), road.end(), road.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
				UiStyle way;
				way.TextColor = UiSrgbHex(Orange);
				ArcadeLabel(document, heading, fonts.Label, road, 30.0f, way);
			}

			// Between the races of a Grand Prix: the points so far, top right.
			if (const GrandPrix& cup = session.Cup; course && cup.On && !cup.Table.empty())
			{
				UiStyle board;
				board.Absolute = true;
				board.AnchorMin = board.AnchorMax = board.Pivot = { 1.0f, 0.0f };
				board.Offset = { -72.0f, 54.0f };
				board.Padding = { 26, 16, 26, 18 };
				board.Gap = 4.0f;
				board.Background = UiSrgbHex(Dark, 0.82f);
				board.BorderWidth = 2.0f;
				board.BorderColor = UiSrgbHex(Orange);
				const UiNodeId table = CreateStyledNode(document, card.Root, board);
				ArcadeLabel(document, table, fonts.Label, "STANDINGS", 28.0f, big);
				int place = 1;

				for (const int car : cup.Table)
				{
					const GrandPrix::Driver& driver = cup.Drivers[static_cast<std::size_t>(car)];
					UiStyle row;
					row.Flow = UiFlow::Row;
					row.Padding = { 8, 2, 8, 2 };
					row.Background = UiSrgbHex(Orange, car == 0 ? 0.35f : 0.0f);
					const UiNodeId line = CreateStyledNode(document, table, row);
					UiStyle cell;
					cell.TextColor = UiSrgbHex(car == 0 ? White : Grey);
					cell.Width = UiLength::Pixels(64.0f);
					ArcadeLabel(document, line, fonts.Label, Ordinal(place++), 24.0f, cell);
					cell.Width = UiLength::Pixels(140.0f);
					ArcadeLabel(document, line, fonts.Label, driver.Name, 24.0f, cell);
					cell.TextColor = UiSrgbHex(Yellow);
					cell.Width = UiLength::Pixels(50.0f);
					ArcadeLabel(document, line, fonts.Label, std::to_string(driver.Points), 24.0f, cell);
				}
			}

			// The band along the bottom.
			UiStyle band;
			band.Absolute = true;
			band.AnchorMin = { 0.0f, 1.0f };
			band.AnchorMax = { 1.0f, 1.0f };
			band.Pivot = { 0.0f, 1.0f };
			band.Height = UiLength::Pixels(210.0f);
			band.Background = UiSrgbHex(Dark, 0.9f);
			const UiNodeId strip = CreateStyledNode(document, card.Root, band);
			UiStyle tape;
			tape.Absolute = true;
			tape.AnchorMin = { 0.0f, 0.0f };
			tape.AnchorMax = { 1.0f, 0.0f };
			tape.Pivot = { 0.0f, 1.0f };
			tape.Height = UiLength::Pixels(14.0f);
			tape.Background = UiSrgbHex(Yellow);
			card.Tapes.emplace_back(CreateStyledNode(document, strip, tape), 1920.0f / (14.0f * StripeAspect));

			UiStyle tips;
			tips.Absolute = true;
			tips.Offset = { 80.0f, 34.0f };
			tips.Gap = 6.0f;
			const UiNodeId tipBox = CreateStyledNode(document, strip, tips);
			UiStyle label;
			label.TextColor = UiSrgbHex(Grey);
			ArcadeLabel(document, tipBox, fonts.Small, "DRIVING TIP", 18.0f, label);
			UiStyle title;
			title.TextColor = UiSrgbHex(Yellow);
			card.TipTitle = ArcadeLabel(document, tipBox, fonts.Display, " ", 40.0f, title);
			UiStyle text;
			text.TextColor = UiSrgbHex(White);
			card.TipText = ArcadeLabel(document, tipBox, fonts.Label, " ", 24.0f, text, false);

			UiStyle loader;
			loader.Absolute = true;
			loader.AnchorMin = loader.AnchorMax = loader.Pivot = { 1.0f, 1.0f };
			loader.Offset = { -80.0f, -46.0f };
			loader.Gap = 8.0f;
			loader.AlignItems = UiAlign::End;
			const UiNodeId load = CreateStyledNode(document, strip, loader);
			UiStyle word;
			word.TextColor = UiSrgbHex(White);
			card.Status = ArcadeLabel(document, load, fonts.Display, "LOADING", 34.0f, word);
			UiStyle trough;
			trough.Width = UiLength::Pixels(BarWidth);
			trough.Height = UiLength::Pixels(BarHeight);
			trough.Background = UiSrgbHex(0x1c1a17);
			trough.Padding = { 3, 3, 3, 3 };
			const UiNodeId bar = CreateStyledNode(document, load, trough);
			UiStyle fill;
			fill.Width = UiLength::Pixels(0.0f);
			fill.Height = UiLength::Percent(1.0f);
			fill.Background = UiSrgbHex(Yellow);
			card.Fill = CreateStyledNode(document, bar, fill);
			ShowTip(card, fonts, RandomTip());
			card.Last = std::chrono::steady_clock::now();
			card.Overlay = ui.AddOverlay(card.Document, Order, 1080.0f, 1600.0f);
			ui.SetOverlayVisible(card.Overlay, true);
			SetArt(hazardTexture, hazardSampler);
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
				ShowTip(card, RaceFonts(ui), card.Tip + 1 + RandomTip() % (static_cast<int>(std::size(Tips)) - 1));
			}

			const float opacity = card.Held ? std::max(card.Shown, card.HeldOpacity) : card.Shown;
			SetOpacity(document, card.Root, opacity);
			card.Backing = std::clamp(card.Backing + (card.Hidden ? dt : -dt) * 4.0f, 0.0f, 1.0f);
			SetOpacity(document, card.Back, card.Backing);
			// The scene shows behind it, but not the scene's menus and gauges: gone before it is half there.
			ui.SetSceneOpacity(std::clamp(1.0f - opacity * 2.0f, 0.0f, 1.0f));
			const float width = (BarWidth - 6.0f) * std::clamp(card.Bar, 0.0f, 1.0f);
			auto fill = document.GetStyle(card.Fill);
			fill.Width = UiLength::Pixels(width);
			document.SetStyle(card.Fill, fill);
			Tape(document, card.Fill, width / ((BarHeight - 6.0f) * StripeAspect));
			SetOpacity(document, card.Status, card.Going && std::fmod(card.Time, 0.5f) > 0.32f ? 0.35f : 1.0f);
		}

		// Makes the card there is the one for this scene.
		void Ensure(Card& card, Engine::UiRuntime& ui, const std::string& scene)
		{
			const bool course = scene != "RacingMenu";
			const Session& session = CurrentSession();
			const std::string key = course ? std::to_string(session.Track + session.Route * TrackCount) + EventName(session) : "title";

			if (card.Document && card.Key == key)
			{
				return;
			}

			const Card before = card;
			Drop(card, ui);
			card.Held = before.Held;
			card.Shown = before.Shown;
			card.Swiped = before.Swiped;
			card.Hidden = before.Hidden;
			card.Backing = before.Backing;
			Build(card, ui, course, key);
		}

	} // namespace

	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown)
	{
		Card& card = State(ui);
		card.Swiped = shown > 0.0f && (card.Swiped || ScreenSwipe::Active());
		shown = card.Swiped ? 0.0f : shown;
		card.Shown = shown;

		if (shown <= 0.0f && !card.Held)
		{
			Drop(card, ui);
			return;
		}

		Ensure(card, ui, scene);

		if (!card.Held)
		{
			Animate(card, ui);
		}
	}

	void Hold(Engine::UiRuntime& ui, bool held, const std::string& scene)
	{
		Card& card = State(ui);

		if (held)
		{
			card.Held = true;
			card.HeldOpacity = 1.0f;
			Ensure(card, ui, scene);
			return;
		}

		card.Held = false;

		if (card.Shown <= 0.0f)
		{
			Drop(card, ui);
		}
	}

	void Update(Engine::Scene& scene, float dt, float progress, bool ready, float opacity)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		Card& card = State(*render->Ui);

		if (!card.Document)
		{
			return;
		}

		if (hazardTexture == 0 && render->Meshes && render->Materials)
		{
			if (const auto hazard = render->Meshes->FindTexture(HazardTextureName); hazard && render->Meshes->IsResident(hazard))
			{
				SetArt(render->Meshes->GetBindlessIndex(hazard), render->Materials->GetSamplerIndex(false));
			}
		}

		card.HeldOpacity = opacity;
		card.Going = ready;
		card.Bar += (progress - card.Bar) * (1.0f - std::exp(-dt * 6.0f));
		Animate(card, *render->Ui);
	}

	void SetBacking(bool hidden)
	{
		Card& card = State();
		card.Backing = card.Hidden || !hidden ? card.Backing : 1.0f; // Down at once, up slowly.
		card.Hidden = hidden;
	}

	void SetArt(std::uint32_t hazard, std::uint32_t sampler)
	{
		hazardTexture = hazard;
		hazardSampler = sampler;
		Card& card = State();

		if (!card.Document)
		{
			return;
		}

		for (const auto& [node, repeat] : card.Tapes)
		{
			Tape(*card.Document, node, repeat);
		}
	}

} // namespace Game::Racing::LoadingCard
