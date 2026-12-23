#include "Game/Racing/RaceHud.h"
#include "Game/GameGraphics.h"

#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/RaceFonts.h"
#include "Game/Racing/RaceProgress.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Game::Racing
{

	namespace
	{

		using namespace Swim::UI;

		constexpr std::uint32_t Yellow = 0xffd21f;
		constexpr std::uint32_t Orange = 0xff7a12;
		constexpr std::uint32_t Red = 0xff2a1a;
		constexpr std::uint32_t White = 0xf4f1ea;
		constexpr std::uint32_t Grey = 0xa9a49a;
		constexpr std::uint32_t Cyan = 0x38e1ff;
		constexpr std::uint32_t Green = 0x9cff3a;
		constexpr std::uint32_t Magenta = 0xff2fb4;
		constexpr std::uint32_t Gold = 0xf2c14e;
		constexpr std::uint32_t GoldDark = 0xb8862b;

		constexpr const char* GrungeTexture = GrungeTextureName;

		std::uint32_t Hex(const glm::vec3& c)
		{
			const auto ch = [](float v)
			{
				return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
			};
			return (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
		}

		UiStyle Absolute(float ax, float ay, float px, float py, float ox, float oy)
		{
			UiStyle style;
			style.Absolute = true;
			style.AnchorMin = { ax, ay };
			style.AnchorMax = { ax, ay };
			style.Pivot = { px, py };
			style.Offset = { ox, oy };
			return style;
		}

		std::string Fixed1(float v)
		{
			char text[32];
			std::snprintf(text, sizeof(text), "%.1f", v);
			return text;
		}

		const char* CauseText(WreckCause cause)
		{
			switch (cause)
			{
			case WreckCause::Wall:
				return "HIT THE WALL";
			case WreckCause::Traffic:
				return "HEAD-ON";
			case WreckCause::Rolled:
				return "ROLLED IT";
			case WreckCause::OffTrack:
				return "OFF THE ROAD";
			default:
				return "";
			}
		}

	} // namespace

	RaceHud::Node RaceHud::Label(Node parent, const std::string& text, float size, std::uint32_t color, bool useBold, const UiStyle& base)
	{
		UiStyle style = base;
		style.TextColor = UiSrgbHex(color);
		return ArcadeLabel(*document, parent, useBold ? bold : fonts, text, size, style, useBold, true);
	}

	void RaceHud::ApplyGrunge(Node node)
	{
		if (!document || !document->Contains(node) || grungeIndex == 0)
		{
			return;
		}

		UiImage image;
		image.Texture = grungeIndex;
		image.Sampler = grungeSampler;
		image.Size = { 1.0f, 1.0f }; // Stretched over the layer; no intrinsic size.
		image.Tint = { 1.0f, 1.0f, 1.0f, 0.4f };
		document->SetImage(node, image);
	}

	void RaceHud::ApplySign(Node node)
	{
		UiImage image;
		image.Texture = signIndex;
		image.Sampler = grungeSampler;
		image.Size = { 1.0f, 1.0f };
		image.Fit = UiImageFit::Stretch;
		document->SetImage(node, image);
	}

	RaceHud::Node RaceHud::Big(Node parent, const std::string& text, float size, std::uint32_t color, const UiStyle& base)
	{
		UiStyle style = base;
		style.TextColor = UiSrgbHex(color);
		return ArcadeLabel(*document, parent, display, text, size, style, true, true);
	}

	void RaceHud::Build(Engine::Scene& scene, const RaceDirector& race)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		auto& ui = *render->Ui;
		document = ui.CreateDocument();
		const RaceFontSet& type = RaceFonts(ui);
		fonts = type.Small;
		bold = type.Label;
		display = type.Display;
		shouts.clear();
		mapDots.clear();
		tags.clear();
		resultsShown = cupShown = false;
		foundNow = 0;
		resultsBody = resultsTable = resultsRows = {};
		resultsKey.clear();
		resultsRefresh = 0.0f;
		resultsWait = 0.0f;
		inset = glm::vec2(0.0f);

		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		root = CreateStyledNode(*document, document->GetRoot(), page);

		// The art: a grunge panel texture and signs (made once per run).
		if (render->Meshes)
		{
			EnsureRaceArt(*render->Meshes);
		}

		grunge.clear();
		grungeIndex = 0;
		markerIndex = 0;
		signIndex = 0;
		signs.clear();

		// A HUD strip: a worn dark band with thin gold rules above and below, fading out
		// toward the middle of the screen (`fade`: +1 fades right, -1 left, 0 both ends).
		// Returns the padded content box; `outer` gets the band itself (for fading).
		const auto strip = [&](UiStyle style, float fade, Node& outer) -> Node
		{
			UiStyle content;
			content.Padding = style.Padding;
			content.AlignItems = style.AlignItems;
			content.MinSize = style.MinSize;
			style.Padding = {};
			style.Background = UiSrgbHex(0x16130f, fade == 0.0f ? 0.7f : (fade > 0.0f ? 0.82f : 0.3f));
			style.BackgroundEnd = UiSrgbHex(0x16130f, fade == 0.0f ? 0.7f : (fade > 0.0f ? 0.3f : 0.82f));
			style.Gradient = UiGradient::Horizontal;
			outer = CreateStyledNode(*document, root, style);
			UiStyle texture = Absolute(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
			texture.AnchorMax = { 1.0f, 1.0f };
			grunge.push_back(CreateStyledNode(*document, outer, texture));

			for (const float y : { 0.0f, 1.0f })
			{
				UiStyle rule = Absolute(0.0f, y, 0.0f, y, 0.0f, 0.0f);
				rule.AnchorMax = { 1.0f, y };
				rule.Height = UiLength::Pixels(2.0f);
				rule.Background = UiSrgbHex(Gold, fade < 0.0f ? 0.1f : 0.95f);
				rule.BackgroundEnd = UiSrgbHex(Gold, fade > 0.0f ? 0.1f : 0.95f);
				rule.Gradient = UiGradient::Horizontal;
				CreateStyledNode(*document, outer, rule);
			}

			return CreateStyledNode(*document, outer, content);
		};

		UiStyle row;
		row.Flow = UiFlow::Row;
		row.AlignItems = UiAlign::End;
		row.Gap = 8.0f;
		UiStyle stack;
		stack.Gap = 0.0f;
		stack.Padding = { 0, 0, 0, 10 };

		// --- Top left: the lap (or takedown count), race time under it. ---
		UiStyle leftStyle = Absolute(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 34.0f);
		leftStyle.Padding = { 40, 4, 110, 4 };
		leftStyle.MinSize = { 430.0f, 0.0f };
		const Node leftBox = strip(leftStyle, 1.0f, topLeft);
		const Node lapRow = CreateStyledNode(*document, leftBox, row);
		lapBig = Big(lapRow, "1", 86.0f, Gold);
		const Node lapStack = CreateStyledNode(*document, lapRow, stack);
		lapCaption = Big(lapStack, "LAP", 30.0f, Gold);
		lapOf = Big(lapStack, "/3", 40.0f, Gold);
		timeLabel = Label(leftBox, "0:00.00", 24.0f, White, false);
		modeLabel = Label(leftBox, "", 22.0f, Gold);
		lapLabel = modeLabel; // Old name for the same line.
		UiStyle bar;
		bar.Width = UiLength::Pixels(260.0f);
		bar.Height = UiLength::Pixels(12.0f);
		bar.Margin = { 0, 4, 0, 8 };
		bar.Background = UiSrgbHex(0x1b1714, 0.9f);
		bar.Padding = { 2, 2, 2, 2 };
		bar.Visible = race.GetSession().Mode == GameMode::RoadRage && race.GetSession().Totalling;
		damageBar = CreateStyledNode(*document, leftBox, bar);
		UiStyle fill;
		fill.Width = UiLength::Percent(0.0f);
		fill.Height = UiLength::Percent(1.0f);
		fill.Background = UiSrgbHex(0xff3a10);
		fill.BackgroundEnd = UiSrgbHex(0x8a0c00);
		fill.Gradient = UiGradient::Horizontal;
		damageFill = CreateStyledNode(*document, damageBar, fill);

		// --- Top right: position. ---
		UiStyle rightStyle = Absolute(1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 34.0f);
		rightStyle.Padding = { 110, 4, 40, 4 };
		rightStyle.MinSize = { 380.0f, 0.0f };
		rightStyle.AlignItems = UiAlign::End;
		const Node rightBox = strip(rightStyle, -1.0f, topRight);
		const Node placeRow = CreateStyledNode(*document, rightBox, row);
		placeLabel = Big(placeRow, "1", 86.0f, Gold);
		const Node placeStack = CreateStyledNode(*document, placeRow, stack);
		Big(placeStack, "POS", 30.0f, Gold);
		placeOf = Big(placeStack, "/6", 40.0f, Gold);

		// --- Top centre: the event. ---
		UiStyle centreStyle = Absolute(0.5f, 0.0f, 0.5f, 0.0f, 0.0f, 34.0f);
		centreStyle.Padding = { 90, 6, 90, 6 };
		centreStyle.AlignItems = UiAlign::Center;
		const Node centreBox = strip(centreStyle, 0.0f, topCenter);
		modeTitle = Big(centreBox, race.GetSession().Cup.On ? "GRAND PRIX" : ModeName(race.GetSession().Mode), 34.0f, Gold);

		// --- Bottom right: the speedo. ---
		UiStyle gauges = Absolute(1.0f, 1.0f, 1.0f, 1.0f, 0.0f, -40.0f);
		gauges.Padding = { 110, 2, 40, 2 };
		gauges.MinSize = { 360.0f, 0.0f };
		gauges.AlignItems = UiAlign::End;
		const Node gaugeBox = strip(gauges, -1.0f, gauge);
		const Node speedRow = CreateStyledNode(*document, gaugeBox, row);
		speedLabel = Big(speedRow, "0", 76.0f, Gold);
		unitLabel = Big(speedRow, UseMph() ? "MPH" : "KM/H", 30.0f, Gold, [] { UiStyle s; s.Margin = { 0, 0, 0, 10 }; return s; }());

		// --- Bottom left: the burning boost streak. ---
		UiStyle boostArea = Absolute(0.0f, 1.0f, 0.0f, 1.0f, 50.0f, -48.0f);
		boostArea.Flow = UiFlow::Row;
		boostArea.AlignItems = UiAlign::End;
		boostArea.Gap = 14.0f;
		boostPanel = CreateStyledNode(*document, root, boostArea);
		boostMeter.Build(*document, boostPanel);
		boostMult = Big(boostPanel, "x1", 40.0f, Gold);

		// --- Callouts, countdown. ---
		// Up under the top bar, out of the way of the road ahead.
		UiStyle calloutStyle = Absolute(0.5f, 0.16f, 0.5f, 0.0f, 0.0f, 0.0f);
		calloutStyle.AlignItems = UiAlign::Center;
		calloutStyle.Gap = 4.0f;
		callouts = CreateStyledNode(*document, root, calloutStyle);
		UiStyle countStyle = Absolute(0.5f, 0.4f, 0.5f, 0.5f, 0.0f, 0.0f);
		countStyle.Visible = false;
		countdownLabel = Big(root, "3", 170.0f, Yellow, countStyle);

		// --- The song: a banner that slides in from the left edge when a track starts (and at
		// the start of every race), gold flag first, then the title in the big italic face. ---
		UiStyle song = Absolute(0.0f, 0.25f, 0.0f, 0.0f, -720.0f, 0.0f);
		song.Flow = UiFlow::Row;
		song.AlignItems = UiAlign::Center;
		song.Gap = 14.0f;
		song.Padding = { 0, 8, 46, 8 };
		song.Background = UiSrgbHex(0x16130f, 0.88f);
		song.BackgroundEnd = UiSrgbHex(0x16130f, 0.0f);
		song.Gradient = UiGradient::Horizontal;
		songPanel = CreateStyledNode(*document, root, song);
		UiStyle flag;
		flag.Width = UiLength::Pixels(12.0f);
		flag.Height = UiLength::Pixels(74.0f);
		flag.Background = UiSrgbHex(Orange);
		flag.BackgroundEnd = UiSrgbHex(Gold);
		flag.Gradient = UiGradient::Vertical;
		CreateStyledNode(*document, songPanel, flag);
		const Node songStack = CreateStyledNode(*document, songPanel, stack);
		Label(songStack, "NOW PLAYING", 15.0f, Gold);
		songLabel = Big(songStack, "", 34.0f, White);
		Label(songStack, "LB / RB  PREV / NEXT TRACK", 13.0f, Grey, false);

		// --- Controls. ---
		UiStyle controlsStyle = Absolute(0.5f, 1.0f, 0.5f, 1.0f, 0.0f, -150.0f);
		controlsStyle.AlignItems = UiAlign::Center;
		controlsStyle.Padding = { 18, 10, 18, 10 };
		controlsStyle.Background = UiSrgbHex(0x0b0a09, 0.7f);
		controlsStyle.Gap = 2.0f;
		controls = CreateStyledNode(*document, root, controlsStyle);

		for (const char* line : { "ACCELERATE  W / RT        BRAKE & REVERSE  S / B        STEER  A D / LEFT STICK",
				 "BOOST  SPACE / A        DRIFT  SHIFT / X        LOOK  RIGHT STICK        LOOK BACK  Q / R3",
				 "CAMERA  C / BACK        TRACKS  PGUP PGDN / LB RB        PAUSE  ESC / START" })
		{
			Label(controls, line, 17.0f, White, false);
		}

		// --- Crash breaker: the title, a burning fuse, and what the buttons do. ---
		UiStyle breakerStyle = Absolute(0.5f, 1.0f, 0.5f, 1.0f, 0.0f, -70.0f);
		breakerStyle.AlignItems = UiAlign::Center;
		breakerStyle.Padding = { 40, 8, 40, 12 };
		breakerStyle.Background = UiSrgbHex(0x16130f, 0.8f);
		breakerStyle.Gap = 6.0f;
		breakerStyle.Visible = false;
		breakerPanel = CreateStyledNode(*document, root, breakerStyle);
		Big(breakerPanel, "CRASH BREAKER", 52.0f, Orange);
		UiStyle fuseTrack;
		fuseTrack.Width = UiLength::Pixels(420.0f);
		fuseTrack.Height = UiLength::Pixels(12.0f);
		fuseTrack.Background = UiSrgbHex(0x000000, 0.6f);
		const Node fuseNode = CreateStyledNode(*document, breakerPanel, fuseTrack);
		UiStyle fuseFill = Absolute(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
		fuseFill.Width = UiLength::Percent(1.0f);
		fuseFill.Height = UiLength::Percent(1.0f);
		fuseFill.Background = UiSrgbHex(0xb01800);
		fuseFill.BackgroundEnd = UiSrgbHex(0xffb000);
		fuseFill.Gradient = UiGradient::Horizontal;
		breakerFuse = CreateStyledNode(*document, fuseNode, fuseFill);
		breakerKeys = Label(breakerPanel, "", 18.0f, White, false);

		BuildMinimap(race);

		// Rival markers: a blue triangle hovering over each opponent, like the Burnout games.
		for (std::size_t i = 0; i < race.Cars().size(); ++i)
		{
			UiStyle tag = Absolute(0.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f);
			tag.Width = UiLength::Pixels(30.0f);
			tag.Height = UiLength::Pixels(26.0f);
			tag.Visible = false;
			tags.push_back(CreateStyledNode(*document, root, tag));
		}

		// Results (hidden until the end).
		UiStyle resultsStyle = Absolute(0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f);
		resultsStyle.Visible = false;
		resultsStyle.Padding = { 48, 30, 48, 30 };
		resultsStyle.Gap = 6.0f;
		resultsStyle.MinSize = { 760.0f, 0.0f };
		resultsStyle.Background = UiSrgbHex(0x0b0a09, 0.92f);
		resultsStyle.BorderWidth = 3.0f;
		resultsStyle.BorderColor = UiSrgbHex(Orange);
		results = CreateStyledNode(*document, root, resultsStyle);

		Engine::UiCanvas component;
		component.Document = document;
		component.ReferenceHeight = 1080.0f; // Authored at 1080p, scaled to the window.
		component.Interactive = false;
		component.Order = 5;
		canvas = scene.CreateEntity("Race HUD");
		scene.AddComponent<Engine::UiCanvas>(canvas, component);
		controlsFor = 9.0f;
	}

	void RaceHud::BuildMinimap(const RaceDirector& race)
	{
		const Track& track = race.GetTrack();
		glm::vec2 lo(1e9f), hi(-1e9f);

		for (int p = 0; p < track.GetPathCount(); ++p)
		{
			for (const TrackSample& sample : track.GetPath(p).Samples)
			{
				lo = glm::min(lo, glm::vec2(sample.Position.x, sample.Position.z));
				hi = glm::max(hi, glm::vec2(sample.Position.x, sample.Position.z));
			}
		}

		const glm::vec2 extent = hi - lo;
		const float inner = mapSize - 28.0f;
		mapScale = inner / std::max(std::max(extent.x, extent.y), 1.0f);
		mapMin = lo - (glm::vec2(std::max(extent.x, extent.y)) - extent) * 0.5f;
		UiStyle map = Absolute(0.0f, 1.0f, 0.0f, 1.0f, 50.0f, -150.0f);
		map.Width = UiLength::Pixels(mapSize);
		map.Height = UiLength::Pixels(mapSize);
		map.Background = UiSrgbHex(0x16130f, 0.6f);
		map.BorderWidth = 2.0f;
		map.BorderColor = UiSrgbHex(GoldDark, 0.7f);
		minimap = CreateStyledNode(*document, root, map);

		const auto dot = [&](const glm::vec3& position, float size, std::uint32_t color, float alpha)
		{
			UiStyle style = Absolute(0.0f, 0.0f, 0.5f, 0.5f, 14.0f + (position.x - mapMin.x) * mapScale, 14.0f + (position.z - mapMin.y) * mapScale);
			style.Width = UiLength::Pixels(size);
			style.Height = UiLength::Pixels(size);
			style.Background = UiSrgbHex(color, alpha);
			style.CornerRadius = size * 0.5f;
			return CreateStyledNode(*document, minimap, style);
		};

		for (int p = track.GetPathCount() - 1; p >= 0; --p)
		{
			const auto& samples = track.GetPath(p).Samples;
			const float step = 2.6f / std::max(mapScale, 1e-3f); // About one dot every 2.6 px.
			const int every = std::max(1, static_cast<int>(step / track.GetPath(p).Spacing));

			for (std::size_t i = 0; i < samples.size(); i += static_cast<std::size_t>(every))
			{
				dot(samples[i].Position, p == 0 ? 5.0f : 4.0f, p == 0 ? 0xd8d2c4u : 0x8ec4ffu, p == 0 ? 0.85f : 0.7f);
			}
		}

		const auto start = track.Sample(0, 0.0f);
		dot(start.Position, 9.0f, 0xffffff, 1.0f);

		for (const RaceCar& car : race.Cars())
		{
			const bool me = car.Index == race.PlayerIndex();
			mapDots.push_back(dot(car.Position, me ? 15.0f : 11.0f, me ? 0xffffffu : Hex(GetPaint(car.Setup.Look.Paint)), 1.0f));
		}
	}

	void RaceHud::Destroy(Engine::Scene& scene)
	{
		if (scene.GetRegistry().valid(canvas))
		{
			scene.DestroyEntity(canvas);
		}

		canvas = entt::null;
		document.reset();
		shouts.clear();
	}

	void RaceHud::Callout(const std::string& text, const std::string& sub, std::uint32_t color, float size)
	{
		if (resultsShown)
		{
			return; // Nothing shouts over the results.
		}

		if (!document)
		{
			return;
		}

		// Oldest out first when the stack is full.
		while (shouts.size() >= 2)
		{
			document->Remove(shouts.front().Panel);
			shouts.erase(shouts.begin());
		}

		// A slammed-in word on a dark band with a colour stripe under it.
		size *= 0.6f;
		UiStyle panel;
		panel.AlignItems = UiAlign::Center;
		panel.Padding = { 90, 4, 90, 12 };
		panel.Background = UiSrgbHex(0x16130f, 0.0f);
		panel.BackgroundEnd = UiSrgbHex(0x16130f, 0.0f);
		const Node node = CreateStyledNode(*document, callouts, panel);
		// A worn band fading out at both ends, gold rules, the word in the callout's colour.
		UiStyle band = Absolute(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
		band.AnchorMax = { 1.0f, 1.0f };
		band.Background = UiSrgbHex(0x16130f, 0.75f);
		const Node bandNode = CreateStyledNode(*document, node, band);

		if (grungeIndex != 0)
		{
			ApplyGrunge(bandNode);
		}
		else
		{
			grunge.push_back(bandNode);
		}

		for (const float y : { 0.0f, 1.0f })
		{
			UiStyle rule = Absolute(0.0f, y, 0.0f, y, 0.0f, 0.0f);
			rule.AnchorMax = { 1.0f, y };
			rule.Height = UiLength::Pixels(2.0f);
			rule.Background = UiSrgbHex(Gold, 0.9f);
			CreateStyledNode(*document, node, rule);
		}

		// A thick stripe of the callout's colour along the bottom, under the word.
		{
			UiStyle stripe = Absolute(0.08f, 1.0f, 0.0f, 1.0f, 0.0f, -4.0f);
			stripe.AnchorMax = { 0.92f, 1.0f };
			stripe.Height = UiLength::Pixels(std::max(4.0f, size * 0.09f));
			stripe.Background = UiSrgbHex(color == White ? Gold : color, 0.95f);
			CreateStyledNode(*document, node, stripe);
		}

		// The crash sign beside the word, Revenge style.
		UiStyle row;
		row.Flow = UiFlow::Row;
		row.AlignItems = UiAlign::Center;
		row.Gap = 10.0f;
		const Node line = CreateStyledNode(*document, node, row);
		UiStyle signStyle;
		signStyle.Width = UiLength::Pixels(size * 1.25f);
		signStyle.Height = UiLength::Pixels(size * 1.25f);
		const Node sign = CreateStyledNode(*document, line, signStyle);

		if (signIndex != 0)
		{
			ApplySign(sign);
		}
		else
		{
			signs.push_back(sign);
		}

		Big(line, text, size, color == Yellow || color == White ? Gold : color);

		if (!sub.empty())
		{
			Label(node, sub, std::max(size * 0.4f, 18.0f), White);
		}

		UiTweenValues from;
		// Slammed in: from huge and off to the side, overshooting into place.
		from.Scale = 2.3f;
		from.Opacity = 0.0f;
		from.Translate = UiPoint{ -60.0f, 0.0f };
		UiTweenValues to;
		to.Scale = 1.0f;
		to.Opacity = 1.0f;
		to.Translate = UiPoint{ 0.0f, 0.0f };
		UiTweenDesc desc;
		desc.Seconds = 0.2f;
		desc.Ease = UiEase::OutBack;
		document->Tween(node, to, desc, from);
		shouts.push_back({ node, 0.0f });
	}

	void RaceHud::OnEvent(const RaceEvent& event, const RaceDirector& race)
	{
		if (!document)
		{
			return;
		}

		const int me = race.PlayerIndex();
		const bool mine = event.Car == me;
		const auto name = [&](int car)
		{
			return car >= 0 && car < static_cast<int>(race.Cars().size()) ? race.Cars()[static_cast<std::size_t>(car)].Setup.Name : std::string("?");
		};

		switch (event.Kind)
		{
		case RaceEventKind::Countdown:
		{
			SetArcadeText(*document, countdownLabel, std::to_string(static_cast<int>(event.Value)), display, 170.0f);
			auto style = document->GetStyle(countdownLabel);
			style.Visible = true;
			document->SetStyle(countdownLabel, style);
			UiTweenValues from;
			from.Scale = 2.0f;
			from.Opacity = 0.0f;
			UiTweenValues to;
			to.Scale = 1.0f;
			to.Opacity = 1.0f;
			UiTweenDesc desc;
			desc.Seconds = 0.25f;
			desc.Ease = UiEase::OutBack;
			document->Tween(countdownLabel, to, desc, from);
			countdownAge = 0.0f;
			break;
		}
		case RaceEventKind::Go:
		{
			SetArcadeText(*document, countdownLabel, "GO!", display, 170.0f);
			UiTweenValues from;
			from.Scale = 0.5f;
			UiTweenValues to;
			to.Scale = 1.2f;
			UiTweenDesc desc;
			desc.Seconds = 0.3f;
			desc.Ease = UiEase::OutBack;
			document->Tween(countdownLabel, to, desc, from);
			countdownAge = 0.0f;
			break;
		}
		case RaceEventKind::Takedown:
			if (mine)
			{
				const char* titles[] = { "TAKEDOWN!", "TRAFFIC TAKEDOWN!", "WALL TAKEDOWN!", "BREAKER TAKEDOWN!" };
				const int kind = std::clamp(static_cast<int>(event.Value), 0, 3);
				Callout(titles[kind], name(event.Other) + "  +BOOST", Yellow, 76.0f);
			}
			else if (event.Other == me)
			{
				Callout("TAKEN OUT", "BY " + name(event.Car), Red, 64.0f);
			}

			break;
		case RaceEventKind::CrashBreaker:
		{
			const int racers = static_cast<int>(event.Value);
			const std::string caught = racers > 0 ? std::to_string(racers) + (racers == 1 ? " RIVAL" : " RIVALS") : std::string("NO RIVALS");
			Callout("CRASH BREAKER!", caught + "  +" + std::to_string(event.Other) + " TRAFFIC  +BOOST", Orange, 84.0f);
			break;
		}
		case RaceEventKind::Revenge:
			if (mine)
			{
				Callout("REVENGE!", name(event.Other), Magenta, 84.0f);
			}

			break;
		case RaceEventKind::Wrecked:
			if (mine && event.Cause != WreckCause::Takedown && event.Cause != WreckCause::Eliminated)
			{
				Callout("WRECKED", CauseText(event.Cause), Red, 64.0f);
			}

			break;
		case RaceEventKind::TrafficCheck:
			if (mine)
			{
				Callout("TRAFFIC CHECK", "+BOOST", Green, 50.0f);
			}

			break;
		case RaceEventKind::NearMiss:
			if (mine)
				Callout(event.Value > 0.5f ? "ONCOMING NEAR MISS" : "NEAR MISS", "+BOOST", Cyan, 46.0f);
			break;
		case RaceEventKind::Oncoming:
			if (mine)
				Callout("ONCOMING", Fixed1(event.Value) + " SEC", Orange, 46.0f);
			break;
		case RaceEventKind::Drift:
			if (mine)
				Callout("DRIFT", Fixed1(event.Value) + " SEC", Orange, 46.0f);
			break;
		case RaceEventKind::Air:
			if (mine)
				Callout(event.Value > 1.6f ? "HUGE AIR" : (event.Value > 0.6f ? "BIG AIR" : "AIR"), Fixed1(event.Value) + " SEC", Cyan, 52.0f);
			break;
		case RaceEventKind::StuntDone:
			if (mine)
			{
				Callout("NAILED IT!", Fixed1(event.Value) + " SEC AIR  +BOOST", Cyan, 70.0f);
			}

			break;
		case RaceEventKind::Shielded:
			if (mine)
			{
				Callout("SHIELDED", name(event.Other) + " WRECKED YOU: NO REVENGE", White, 46.0f);
			}

			break;
		case RaceEventKind::Shunt:
			if (mine)
			{
				Callout("SHUNT", name(event.Other), White, 40.0f);
			}

			break;
		case RaceEventKind::Lap:
			if (mine)
			{
				Callout("LAP " + std::to_string(static_cast<int>(event.Value)), "", White, 56.0f);
			}

			break;
		case RaceEventKind::FinalLap:
			if (mine)
				Callout("FINAL LAP", "", Yellow, 70.0f);
			break;
		case RaceEventKind::Eliminated:
			Callout(mine ? "ELIMINATED" : name(event.Car) + " ELIMINATED", "", Red, mine ? 80.0f : 48.0f);
			break;
		case RaceEventKind::Finished:
			if (mine)
			{
				Callout(event.Value <= 1.0f ? "WINNER!" : Ordinal(static_cast<int>(event.Value)) + " PLACE", "", Yellow, 90.0f);
			}

			break;
		case RaceEventKind::BoostFull:
			if (mine)
			{
				Callout("BOOST READY", "", Orange, 36.0f);
				boostMeter.Flash();
			}

			break;
		case RaceEventKind::BoostChain:
			if (mine)
			{
				Callout("BOOST CHAIN X" + std::to_string(static_cast<int>(event.Value) + 1), "FULL BAR", Orange, 40.0f);
				boostMeter.Flash();
			}

			break;
		case RaceEventKind::Totalled:
			if (mine)
				Callout("TOTALLED", "", Red, 90.0f);
			break;
		case RaceEventKind::TargetReached:
			Callout("TARGET REACHED", std::to_string(race.Player().Takedowns) + " TAKEDOWNS", Yellow, 80.0f);
			break;
		default:
			break;
		}
	}

	void RaceHud::ShowResults(const RaceDirector& race)
	{
		resultsShown = true;
		const Session& session = CurrentSession();
		auto style = document->GetStyle(results);
		style.Visible = true;
		document->SetStyle(results, style);
		UiStyle column;
		column.Gap = 6.0f;
		resultsBody = CreateStyledNode(*document, results, column);
		Label(resultsBody, session.ResultHeadline.empty() ? "RACE OVER" : session.ResultHeadline, 72.0f, Yellow);
		Label(resultsBody, EventName(session) + "  -  " + race.GetTrack().GetTheme().Name, 24.0f, Grey, false);
		UiStyle gap;
		gap.Height = UiLength::Pixels(12.0f);
		CreateStyledNode(*document, resultsBody, gap);
		UiStyle table;
		table.Gap = 6.0f;
		resultsTable = CreateStyledNode(*document, resultsBody, table);
		FillResults(race);

		CreateStyledNode(*document, resultsBody, gap);
		{
			const int track = race.GetSession().Track;
			const auto part = [&](const char* what, Find kind)
			{
				const FindCount count = CountFinds(track, kind);
				return std::string(what) + " " + std::to_string(count.Found) + "/" + std::to_string(count.Total);
			};
			Label(resultsBody, part("BILLBOARDS", Find::Board) + "     " + part("TAKEDOWN SPOTS", Find::Target) + "     " + part("BIG JUMP", Find::Jump) +
					(foundNow > 0 ? "     " + std::to_string(foundNow) + " NEW" : std::string()),
				20.0f, foundNow > 0 ? Yellow : Grey, false);
		}

		Label(resultsBody, session.Cup.On ? "ENTER / A: GRAND PRIX POINTS" : "ENTER / A: PODIUM", 24.0f, White);
		UiTweenValues from;
		from.Scale = 0.8f;
		from.Opacity = 0.0f;
		UiTweenValues to;
		to.Scale = 1.0f;
		to.Opacity = 1.0f;
		document->Tween(results, to, {}, from);
	}

	void RaceHud::Found(const std::string& text, const std::string& sub, bool first)
	{
		foundNow += first ? 1 : 0;

		if (!resultsShown)
		{
			Callout(text, sub, first ? Yellow : Orange, first ? 52.0f : 38.0f);
		}
	}

	void RaceHud::FillResults(const RaceDirector& race)
	{
		const Session& session = CurrentSession();
		const auto time = [&](const PodiumEntry& entry) -> std::string
		{
			if (entry.Time < 0.0f)
			{
				return race.GetSession().Mode == GameMode::Eliminator ? "OUT" : "--:--.--";
			}

			return FormatTime(entry.Time);
		};
		std::string key;

		for (const PodiumEntry& entry : session.Standings)
		{
			key += entry.Name + time(entry) + (entry.Estimated ? "~" : "") + std::to_string(entry.Takedowns);
		}

		if (key == resultsKey)
		{
			return;
		}

		resultsKey = key;

		if (resultsRows)
		{
			document->Remove(resultsRows);
		}

		UiStyle holder;
		holder.Gap = 6.0f;
		resultsRows = CreateStyledNode(*document, resultsTable, holder);
		int place = 1;

		for (const PodiumEntry& entry : session.Standings)
		{
			UiStyle row;
			row.Flow = UiFlow::Row;
			row.AlignItems = UiAlign::Center;
			row.Gap = 24.0f;
			row.Padding = { 12, 4, 12, 4 };
			row.Background = entry.Player ? UiSrgbHex(Orange, 0.35f) : UiSrgbHex(0x000000, 0.0f);
			const Node line = CreateStyledNode(*document, resultsRows, row);
			UiStyle fixed;
			fixed.Width = UiLength::Pixels(90.0f);
			Label(line, Ordinal(place), 30.0f, place == 1 ? Yellow : White, true, fixed);
			fixed.Width = UiLength::Pixels(160.0f);
			Label(line, entry.Name, 30.0f, entry.Player ? White : Grey, true, fixed);

			if (race.GetSession().Mode != GameMode::RoadRage)
			{
				// Grey while it is still out on the road.
				fixed.Width = UiLength::Pixels(170.0f);
				Label(line, time(entry), 26.0f, entry.Estimated ? Grey : White, false, fixed);
			}

			fixed.Width = UiLength::Pixels(210.0f);
			Label(line, "TAKEDOWNS " + std::to_string(entry.Takedowns), 24.0f, Orange, false, fixed);

			if (session.Cup.On)
			{
				Label(line, "+" + std::to_string(PointsFor(place)), 30.0f, PointsFor(place) > 0 ? Yellow : Grey);
			}

			++place;
		}
	}

	void RaceHud::ShowCup()
	{
		if (!document || cupShown)
		{
			return;
		}

		cupShown = true;
		const Session& session = CurrentSession();
		const GrandPrix& cup = session.Cup;
		document->Remove(resultsBody);
		UiStyle column;
		column.Gap = 6.0f;
		resultsBody = CreateStyledNode(*document, results, column);
		resultsTable = resultsRows = {};
		const int races = static_cast<int>(cup.Rounds.size());
		Label(resultsBody, cup.Last() ? "FINAL STANDINGS" : "GRAND PRIX STANDINGS", 60.0f, Yellow);
		Label(resultsBody, "AFTER RACE " + std::to_string(cup.Current) + " OF " + std::to_string(races), 24.0f, Grey, false);
		UiStyle gap;
		gap.Height = UiLength::Pixels(12.0f);
		CreateStyledNode(*document, resultsBody, gap);
		int place = 1;

		for (const int car : cup.Table)
		{
			const GrandPrix::Driver& driver = cup.Drivers[static_cast<std::size_t>(car)];
			UiStyle row;
			row.Flow = UiFlow::Row;
			row.AlignItems = UiAlign::Center;
			row.Gap = 24.0f;
			row.Padding = { 12, 4, 12, 4 };
			row.Background = car == 0 ? UiSrgbHex(Orange, 0.35f) : UiSrgbHex(0x000000, 0.0f);
			const Node line = CreateStyledNode(*document, resultsBody, row);
			UiStyle fixed;
			fixed.Width = UiLength::Pixels(90.0f);
			Label(line, Ordinal(place), 30.0f, place == 1 ? Yellow : White, true, fixed);
			fixed.Width = UiLength::Pixels(200.0f);
			Label(line, driver.Name, 30.0f, car == 0 ? White : Grey, true, fixed);
			fixed.Width = UiLength::Pixels(110.0f);
			Label(line, driver.Earned > 0 ? "+" + std::to_string(driver.Earned) : "-", 26.0f, Orange, false, fixed);
			fixed.Width = UiLength::Pixels(150.0f);
			Label(line, std::to_string(driver.Points) + " PTS", 32.0f, Yellow, true, fixed);
			Label(line, driver.Wins > 0 ? std::to_string(driver.Wins) + (driver.Wins == 1 ? " WIN" : " WINS") : " ", 22.0f, Grey, false);
			++place;
		}

		CreateStyledNode(*document, resultsBody, gap);

		if (cup.Last())
		{
			Label(resultsBody, "ENTER / A: PODIUM", 24.0f, White);
			return;
		}

		const GrandPrix::Round& next = cup.Rounds[static_cast<std::size_t>(cup.Current)];
		const auto mine = std::find(cup.Grid.begin(), cup.Grid.end(), 0);
		std::string road = GetCourse(next.Track + next.Route * TrackCount).RouteName;
		std::transform(road.begin(), road.end(), road.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		Label(resultsBody, std::string("NEXT: ") + GetTrackTheme(next.Track).Name + "  -  " + road, 28.0f, White);
		Label(resultsBody, "YOU START " + Ordinal(static_cast<int>(mine - cup.Grid.begin()) + 1) + " ON THE GRID", 24.0f, Orange, false);
		Label(resultsBody, "ENTER / A: NEXT RACE", 24.0f, White);
	}

	void RaceHud::Update(Engine::Scene& scene, const RaceDirector& race, float realDt, bool cinematic, const std::string& nowPlaying, float sinceSong)
	{
		if (!document)
		{
			return;
		}

		// Inside the picture when that is narrower or lower than the window (the aspect ratio option).
		if (const glm::vec2 bars = Graphics::PictureInset(scene); bars != inset)
		{
			inset = bars;
			UiStyle page;
			page.Absolute = true;
			page.AnchorMin = page.AnchorMax = { 0.5f, 0.5f };
			page.Pivot = { 0.5f, 0.5f };
			page.Width = UiLength::Percent(1.0f - 2.0f * inset.x);
			page.Height = UiLength::Percent(1.0f - 2.0f * inset.y);
			document->SetStyle(root, page);
		}

		const RaceCar& me = race.Player();
		const Session& session = race.GetSession();
		int alive = 0;

		for (const RaceCar& car : race.Cars())
		{
			alive += car.Eliminated ? 0 : 1;
		}

		// Gauges fade away for the cinematic cameras.
		const float gaugeOpacity = cinematic || race.Phase() == RacePhase::Intro ? 0.0f : 1.0f;

		for (const Node node : { topLeft, topRight, topCenter, minimap, gauge, boostPanel })
		{
			auto style = document->GetStyle(node);

			if (std::abs(style.Opacity - gaugeOpacity) > 0.01f)
			{
				style.Opacity += (gaugeOpacity - style.Opacity) * std::min(1.0f, realDt * 8.0f);
				document->SetStyle(node, style);
			}
		}

		SetArcadeText(*document, placeLabel, std::to_string(me.Place), display, 86.0f);
		SetArcadeText(*document, placeOf, "/" + std::to_string(session.Mode == GameMode::Eliminator ? alive : static_cast<int>(race.Cars().size())), display, 40.0f);
		SetArcadeText(*document, timeLabel, FormatTime(race.RaceTime()), fonts, 24.0f, false);

		switch (session.Mode)
		{
		case GameMode::Race:
			SetArcadeText(*document, lapBig, std::to_string(race.LapOf(me)), display, 86.0f);
			SetArcadeText(*document, lapOf, "/" + std::to_string(race.Laps()), display, 40.0f);
			SetArcadeText(*document, modeLabel, me.Takedowns > 0 ? "TAKEDOWNS " + std::to_string(me.Takedowns) : "", bold, 22.0f);
			break;
		case GameMode::Eliminator:
			SetArcadeText(*document, lapBig, std::to_string(race.LapOf(me)), display, 86.0f);
			SetArcadeText(*document, lapOf, "", display, 40.0f);
			SetArcadeText(*document, modeLabel, std::to_string(alive) + " LEFT - LAST PLACE OUT EVERY LAP", bold, 20.0f);
			break;
		case GameMode::RoadRage:
		{
			SetArcadeText(*document, lapCaption, "TAKEDOWNS", display, 30.0f);
			SetArcadeText(*document, lapBig, std::to_string(me.Takedowns), display, 86.0f);
			SetArcadeText(*document, lapOf, "/" + std::to_string(session.TakedownTarget), display, 40.0f);
			SetArcadeText(*document, modeLabel, session.Totalling ? "DAMAGE" : "", bold, 20.0f);
			auto style = document->GetStyle(damageFill);
			style.Width = UiLength::Percent(std::clamp(me.Damage, 0.0f, 1.0f));
			document->SetStyle(damageFill, style);
			break;
		}
		}

		const float speed = me.Speed() * (UseMph() ? 2.23694f : 3.6f);
		SetArcadeText(*document, speedLabel, std::to_string(static_cast<int>(speed + 0.5f)), display, 76.0f);

		// The art, once the textures are on the GPU.
		if (auto* render = scene.GetRenderServices(); render && render->Meshes && render->Materials)
		{
			const auto grungeTex = render->Meshes->FindTexture(GrungeTexture);

			if (grungeIndex == 0 && grungeTex && render->Meshes->IsResident(grungeTex))
			{
				grungeIndex = render->Meshes->GetBindlessIndex(grungeTex);
				grungeSampler = render->Materials->GetSamplerIndex(false);

				for (const Node node : grunge)
				{
					ApplyGrunge(node);
				}

				grunge.clear();
			}

			const auto markerTex = render->Meshes->FindTexture(MarkerTextureName);
			const auto signTex = render->Meshes->FindTexture(SignTextureName);

			if (markerIndex == 0 && markerTex && render->Meshes->IsResident(markerTex))
			{
				markerIndex = render->Meshes->GetBindlessIndex(markerTex);
				grungeSampler = render->Materials->GetSamplerIndex(false);

				for (const Node tag : tags)
				{
					UiImage image;
					image.Texture = markerIndex;
					image.Sampler = grungeSampler;
					image.Size = { 30.0f, 26.0f };
					image.Fit = UiImageFit::Stretch;
					document->SetImage(tag, image);
				}
			}

			if (signIndex == 0 && signTex && render->Meshes->IsResident(signTex))
			{
				signIndex = render->Meshes->GetBindlessIndex(signTex);
				grungeSampler = render->Materials->GetSamplerIndex(false);

				for (const Node sign : signs)
				{
					if (document->Contains(sign))
					{
						ApplySign(sign);
					}
				}

				signs.clear();
			}
		}

		if (auto* render = scene.GetRenderServices())
		{
			boostMeter.Update(*document, *render, me.Boost, me.Boosting, realDt);
			SetArcadeText(*document, boostMult, "x" + std::to_string(std::max(static_cast<int>(std::clamp(me.Boost, 0.0f, 1.0f) * 4.0f + 0.001f), 1)), display, 40.0f);
		}

		// Countdown number fades after a moment.
		countdownAge += realDt;
		{
			auto style = document->GetStyle(countdownLabel);
			const bool show = countdownAge < 0.9f;

			if (style.Visible != show)
			{
				style.Visible = show;
				document->SetStyle(countdownLabel, style);
			}
		}

		// Callouts: hold, then fade and go.
		for (auto& shout : shouts)
		{
			shout.Age += realDt;

			if (shout.Age > 1.3f && shout.Age - realDt <= 1.3f)
			{
				UiTweenValues to;
				to.Opacity = 0.0f;
				to.Translate = UiPoint{ 0.0f, -20.0f };
				UiTweenDesc desc;
				desc.Seconds = 0.35f;
				document->Tween(shout.Panel, to, desc);
			}
		}

		while (!shouts.empty() && shouts.front().Age > 1.7f)
		{
			document->Remove(shouts.front().Panel);
			shouts.erase(shouts.begin());
		}

		// The song: in at a new track or a new race, held ~5 s, then away.
		{
			if (nowPlaying != songShown)
			{
				songShown = nowPlaying;
				songFor = nowPlaying.empty() ? 0.0f : 5.5f;

				if (!nowPlaying.empty())
				{
					SetArcadeText(*document, songLabel, nowPlaying, display, 34.0f);
				}
			}

			songFor = std::max(0.0f, songFor - realDt);
			const float want = songFor > 0.0f && !cinematic ? 0.0f : -760.0f;
			auto style = document->GetStyle(songPanel);
			const float x = style.Offset.X + (want - style.Offset.X) * std::min(1.0f, realDt * (want > style.Offset.X ? 9.0f : 6.0f));
			style.Offset = { x, style.Offset.Y };
			document->SetStyle(songPanel, style);
			(void)sinceSong;
		}

		// Crash breaker prompt: up for the whole sequence, the fuse burning down until the blast.
		{
			auto style = document->GetStyle(breakerPanel);
			const bool show = race.BreakerOn();

			if (style.Visible != show)
			{
				style.Visible = show;
				document->SetStyle(breakerPanel, style);
				breakerFiredShown = !show; // Forces the key line to be set below.
			}

			if (show)
			{
				const bool fired = !race.BreakerReady();

				if (fired != breakerFiredShown)
				{
					breakerFiredShown = fired;
					SetArcadeText(*document, breakerKeys,
						fired ? "Y / R  RESPAWN"
							  : "B  DETONATE        Y / R  RESPAWN        STEER  A D / LEFT STICK        CAMERA  RIGHT MOUSE DRAG / RIGHT STICK",
						fonts, 18.0f, false);
				}

				auto fill = document->GetStyle(breakerFuse);
				fill.Width = UiLength::Percent(race.BreakerFuseLeft());
				document->SetStyle(breakerFuse, fill);
			}
		}

		// Controls.
		controlsFor = std::max(0.0f, controlsFor - realDt);
		{
			auto style = document->GetStyle(controls);
			const bool show = controlsFor > 0.0f && race.Phase() != RacePhase::Finished;

			if (style.Visible != show)
			{
				style.Visible = show;
				document->SetStyle(controls, style);
			}
		}

		// Minimap dots.
		for (std::size_t i = 0; i < mapDots.size() && i < race.Cars().size(); ++i)
		{
			const RaceCar& car = race.Cars()[i];
			auto style = document->GetStyle(mapDots[i]);
			style.Offset = { 14.0f + (car.Position.x - mapMin.x) * mapScale, 14.0f + (car.Position.z - mapMin.y) * mapScale };
			style.Visible = !car.Eliminated;
			document->SetStyle(mapDots[i], style);
		}

		// Name tags over the rivals.
		auto* cameras = scene.GetCameraSystem();
		const UiRect bounds = document->GetBounds(root);
		const float toLogical = cameras && cameras->GetSurfaceWidth() > 0 ? bounds.Width / (static_cast<float>(cameras->GetSurfaceWidth()) * (1.0f - 2.0f * inset.x)) : 1.0f;
		const int rival = race.PlayerRival();

		for (std::size_t i = 0; i < tags.size() && i < race.Cars().size(); ++i)
		{
			const RaceCar& car = race.Cars()[i];
			auto style = document->GetStyle(tags[i]);
			bool show = false;

			if (static_cast<int>(i) != race.PlayerIndex() && cameras && !cinematic && !car.Eliminated && race.Phase() != RacePhase::Intro)
			{
				const float distance = glm::length(car.Position - me.Position);

				// Road Rage: prey is marked from far off (round bends, through the haze), so a flock
				// up the road shows before the cars do.
				const float markRange = race.GetSession().Mode == GameMode::RoadRage ? 450.0f : 160.0f;

				if (distance < markRange && distance > 6.0f)
				{
					if (const auto screen = cameras->WorldToScreen(car.Position + glm::vec3(0.0f, car.Tuning.HalfExtents.y + 1.4f, 0.0f)))
					{
						// z is the view depth in metres (not 0..1): on screen and in front. Beside the
						// camera the point runs off to millions of pixels, which is no place for a node.
						const float sw = static_cast<float>(cameras->GetSurfaceWidth());
						const float sh = static_cast<float>(cameras->GetSurfaceHeight());
						show = screen->z > 0.5f && screen->x > 0.0f && screen->x < sw && screen->y > 0.0f && screen->y < sh;

						if (show)
						{
							style.Offset = { (screen->x - inset.x * sw) * toLogical, (screen->y - inset.y * sh) * toLogical };
						}
					}
				}
			}

			// The rival who last took you out gets a red marker; distant ones shrink a little.
			if (show && markerIndex != 0)
			{
				const float distance = glm::length(car.Position - me.Position);
				const float scale = std::clamp(1.2f - distance / 200.0f, 0.55f, 1.0f);
				UiImage image;
				image.Texture = markerIndex;
				image.Sampler = grungeSampler;
				image.Size = { 30.0f * scale, 26.0f * scale };
				image.Fit = UiImageFit::Stretch;
				image.Tint = static_cast<int>(i) == rival ? UiColor{ 1.0f, 0.25f, 0.2f, 1.0f } : UiColor{ 1.0f, 1.0f, 1.0f, 0.95f };
				document->SetImage(tags[i], image);
				style.Width = UiLength::Pixels(30.0f * scale);
				style.Height = UiLength::Pixels(26.0f * scale);
			}

			style.BorderWidth = 0.0f;
			style.Visible = show && markerIndex != 0;
			document->SetStyle(tags[i], style);
		}

		if (race.Phase() == RacePhase::Finished && !resultsShown && race.RaceTime() >= 0.0f)
		{
			resultsWait += realDt;

			if (resultsWait > 2.5f)
			{
				ShowResults(race);
			}
		}
		else if (resultsShown && !cupShown)
		{
			resultsRefresh += realDt;

			if (resultsRefresh > 0.2f)
			{
				resultsRefresh = 0.0f;
				FillResults(race);
			}
		}
	}

} // namespace Game::Racing
