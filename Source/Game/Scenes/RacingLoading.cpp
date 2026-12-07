#include "Game/Scenes/RacingLoading.h"

#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/DemoMenu.h"
#include "Game/Racing/PreparedTrack.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/RaceFonts.h"
#include "Game/Racing/RaceTypes.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>

namespace Game
{

	using namespace Racing;
	using namespace Swim::UI;

	namespace
	{

		constexpr std::uint32_t Yellow = 0xffd21f;
		constexpr std::uint32_t White = 0xf4f1ea;
		constexpr std::uint32_t Grey = 0xa9a49a;
		constexpr std::uint32_t Dark = 0x0b0a09;
		constexpr std::uint32_t Gold = 0xf2c14e;
		constexpr float LeastSeconds = 3.6f; // Long enough to see a shot, short enough not to wait.
		constexpr float TipSeconds = 6.0f;
		constexpr float BarWidth = 560.0f;
		constexpr float BarHeight = 22.0f;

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

	} // namespace

	int RacingLoading::Init()
	{
		ApplyVolume(*this);
		look.Enter(*this);
		time = tipTime = shown = 0.0f;
		ready = leaving = false;
		hazardIndex = 0;
		pendingArt.clear();
		random.seed(static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count() & 0xffffffff));

		Session& session = CurrentSession();
		session.Track = std::clamp(session.Track, 0, TrackCount - 1);
		const int index = session.Track;
		building = std::async(std::launch::async,
			[index]
			{
				auto track = std::make_unique<Track>();
				track->Generate(GetTrackTheme(index));
				return track;
			});

		reel.Build(*this, Showreel::Mode::Loading, glm::vec3(0.0f), session.CarType, session.Paint, index);
		BuildUi();
		ShowTip(static_cast<int>(random() % std::size(Tips)));
		Music().Attach(*this);
		return 0;
	}

	void RacingLoading::Art(UiNodeId node, float repeat)
	{
		if (hazardIndex == 0)
		{
			pendingArt.emplace_back(node, repeat);
			return;
		}

		if (!document || !document->Contains(node))
		{
			return;
		}

		UiImage image;
		image.Texture = hazardIndex;
		image.Sampler = artSampler;
		image.Size = { 1.0f, 1.0f };
		image.Uv = { 0.0f, 0.0f, std::max(repeat, 0.01f), 1.0f }; // Stripes keep their shape; the sampler repeats.
		image.Tint = { 1.0f, 1.0f, 1.0f, 1.0f };
		document->SetImage(node, image);
	}

	void RacingLoading::BuildUi()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		auto& ui = *render->Ui;
		const RaceFontSet& fonts = RaceFonts(ui);
		document = ui.CreateDocument();

		if (render->Meshes)
		{
			EnsureRaceArt(*render->Meshes);
		}

		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		const UiNodeId root = CreateStyledNode(*document, document->GetRoot(), page);
		const Session& session = CurrentSession();
		const TrackTheme& theme = GetTrackTheme(session.Track);

		// Top left: where we are going.
		UiStyle head;
		head.Absolute = true;
		head.AnchorMin = head.AnchorMax = head.Pivot = { 0.0f, 0.0f };
		head.Offset = { 72.0f, 54.0f };
		head.Gap = 0.0f;
		head.Padding = { 26, 14, 40, 18 };
		head.Background = UiSrgbHex(Dark, 0.8f);
		head.BackgroundEnd = UiSrgbHex(Dark, 0.0f);
		head.Gradient = UiGradient::Horizontal;
		const UiNodeId heading = CreateStyledNode(*document, root, head);
		UiStyle small;
		small.TextColor = UiSrgbHex(Gold);
		ArcadeLabel(*document, heading, fonts.Label, std::string(ModeName(session.Mode)) + "  -  " + theme.Region, 24.0f, small);
		UiStyle big;
		big.TextColor = UiSrgbHex(White);
		ArcadeLabel(*document, heading, fonts.Display, theme.Name, 66.0f, big);

		// The band along the bottom.
		UiStyle band;
		band.Absolute = true;
		band.AnchorMin = { 0.0f, 1.0f };
		band.AnchorMax = { 1.0f, 1.0f };
		band.Pivot = { 0.0f, 1.0f };
		band.Height = UiLength::Pixels(210.0f);
		band.Background = UiSrgbHex(Dark, 0.9f);
		const UiNodeId strip = CreateStyledNode(*document, root, band);
		UiStyle tape;
		tape.Absolute = true;
		tape.AnchorMin = { 0.0f, 0.0f };
		tape.AnchorMax = { 1.0f, 0.0f };
		tape.Pivot = { 0.0f, 1.0f };
		tape.Height = UiLength::Pixels(14.0f);
		tape.Background = UiSrgbHex(Yellow);
		Art(CreateStyledNode(*document, strip, tape), 1920.0f / (14.0f * 4.0f));

		UiStyle tips;
		tips.Absolute = true;
		tips.AnchorMin = tips.AnchorMax = tips.Pivot = { 0.0f, 0.0f };
		tips.Offset = { 80.0f, 34.0f };
		tips.Gap = 6.0f;
		const UiNodeId tipBox = CreateStyledNode(*document, strip, tips);
		UiStyle label;
		label.TextColor = UiSrgbHex(Grey);
		ArcadeLabel(*document, tipBox, fonts.Small, "DRIVING TIP", 18.0f, label);
		UiStyle title;
		title.TextColor = UiSrgbHex(Yellow);
		tipTitle = ArcadeLabel(*document, tipBox, fonts.Display, " ", 40.0f, title);
		UiStyle text;
		text.TextColor = UiSrgbHex(White);
		tipText = ArcadeLabel(*document, tipBox, fonts.Label, " ", 24.0f, text, false);

		UiStyle loader;
		loader.Absolute = true;
		loader.AnchorMin = loader.AnchorMax = loader.Pivot = { 1.0f, 1.0f };
		loader.Offset = { -80.0f, -46.0f };
		loader.Gap = 8.0f;
		loader.AlignItems = UiAlign::End;
		const UiNodeId load = CreateStyledNode(*document, strip, loader);
		UiStyle word;
		word.TextColor = UiSrgbHex(White);
		status = ArcadeLabel(*document, load, fonts.Display, "LOADING", 34.0f, word);
		UiStyle trough;
		trough.Width = UiLength::Pixels(BarWidth);
		trough.Height = UiLength::Pixels(BarHeight);
		trough.Background = UiSrgbHex(0x1c1a17);
		trough.Padding = { 3, 3, 3, 3 };
		const UiNodeId bar = CreateStyledNode(*document, load, trough);
		UiStyle fillStyle;
		fillStyle.Width = UiLength::Pixels(0.0f);
		fillStyle.Height = UiLength::Percent(1.0f);
		fillStyle.Background = UiSrgbHex(Yellow);
		fill = CreateStyledNode(*document, bar, fillStyle);
		Art(fill, 0.01f);

		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.ReferenceHeight = 1080.0f;
		AddComponent<Engine::UiCanvas>(CreateEntity("Racing loading"), canvas);
	}

	void RacingLoading::ShowTip(int index)
	{
		tip = index % static_cast<int>(std::size(Tips));
		tipTime = 0.0f;

		if (!document)
		{
			return;
		}

		const RaceFontSet& fonts = RaceFonts(*GetRenderServices()->Ui);
		SetArcadeText(*document, tipTitle, Tips[tip].Title, fonts.Display, 40.0f);
		SetArcadeText(*document, tipText, Tips[tip].Text, fonts.Label, 24.0f, false);
	}

	void RacingLoading::Update(double dt)
	{
		(void)dt;
		const float realDt = std::min(static_cast<float>(GetTime().RealDelta), 0.05f);
		time += realDt;
		tipTime += realDt;
		Music().Update();
		input.Poll(*this, realDt);
		reel.Update(*this, realDt, true);

		if (input.Pressed(Pad::Skip))
		{
			Music().Skip();
		}

		if (input.Pressed(Pad::SongPrev))
		{
			Music().Previous();
		}

		// The art, once its texture is on the GPU.
		if (auto* render = GetRenderServices(); render && render->Meshes && render->Materials && hazardIndex == 0)
		{
			if (const auto hazard = render->Meshes->FindTexture(HazardTextureName); hazard && render->Meshes->IsResident(hazard))
			{
				hazardIndex = render->Meshes->GetBindlessIndex(hazard);
				artSampler = render->Materials->GetSamplerIndex(false);
				const auto pending = std::move(pendingArt);
				pendingArt.clear();

				for (const auto& [node, repeat] : pending)
				{
					Art(node, repeat);
				}
			}
		}

		if (tipTime > TipSeconds)
		{
			ShowTip(tip + 1 + static_cast<int>(random() % (std::size(Tips) - 1)));
		}

		if (!ready && building.valid() && building.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		{
			StorePreparedTrack(CurrentSession().Track, building.get());
			ready = true;
		}

		// The bar: time, held short of the end until the track is built.
		const float target = std::min(time / LeastSeconds, ready ? 1.0f : 0.9f);
		shown += (target - shown) * (1.0f - std::exp(-realDt * 6.0f));

		if (document)
		{
			auto style = document->GetStyle(fill);
			const float width = (BarWidth - 6.0f) * std::clamp(shown, 0.0f, 1.0f);
			style.Width = UiLength::Pixels(width);
			document->SetStyle(fill, style);

			if (hazardIndex != 0)
			{
				Art(fill, width / ((BarHeight - 6.0f) * 4.0f));
			}

			if (ready && time >= LeastSeconds)
			{
				// Blinks once the race is about to start.
				auto word = document->GetStyle(status);
				word.Opacity = std::fmod(time, 0.5f) < 0.32f ? 1.0f : 0.35f;
				document->SetStyle(status, word);
			}
		}

		if (!leaving && ready && time >= LeastSeconds)
		{
			leaving = true;
			Engine::LoadingScreen::PlainNext(); // A plain fade: this was the loading screen.
			DispatchCommand(std::string("load RacingRace ") + ModeName(CurrentSession().Mode));
		}
	}

	int RacingLoading::Exit()
	{
		if (building.valid())
		{
			building.wait(); // Never leave the thread running into the next scene.

			if (!ready)
			{
				StorePreparedTrack(CurrentSession().Track, building.get());
			}
		}

		reel.Destroy(*this);
		document.reset();
		look.Leave(*this);
		return 0;
	}

} // namespace Game
