#include "Engine/Runtime/LoadingScreen.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/UI/UiWidgets.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace Engine
{

	namespace
	{

		namespace UI = Swim::UI;
		constexpr std::int32_t Order = 90; // Below the console.
		constexpr float CoverSeconds = 0.35f;
		constexpr float RevealSeconds = 0.5f;
		constexpr float LeastSeconds = 0.7f;   // Any shorter, and it only flickers.
		constexpr float LeastCoverSeconds = 0.1f; // A game's own screen was up already, or stays up.
		constexpr float SettleSeconds = 2.0f;  // Frames may take at most this long to become steady.
		constexpr float SteadyFrame = 0.05f;
		constexpr int SteadyFrames = 4;
		constexpr float LongestFrame = 1.0f / 30.0f; // After a long one the animation goes on from where it was.
		constexpr int DotCount = 40;
		constexpr float RingRadius = 58.0f;
		constexpr float DotSize = 3.0f;
		constexpr float TurnsPerSecond = 0.55f;
		constexpr float BarWidth = 320.0f;
		constexpr float BarHeight = 3.0f;
		constexpr float SheenWidth = 90.0f;
		constexpr float SheenSeconds = 1.4f;
		constexpr float TitleSize = 34.0f;
		constexpr float TextSize = 16.0f;
		const UI::UiColor Page = UI::UiSrgbHex(0x05070d);
		const UI::UiColor Cool = UI::UiSrgbHex(0x45b8ff);
		const UI::UiColor Warm = UI::UiSrgbHex(0xb78cff);

		float Ease(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		// Scenes of a project go by their file: "Scenes/Main.swimscene" is shown as "Main".
		std::string GetShownName(const std::string& scene)
		{
			constexpr std::string_view extension = ".swimscene";

			if (!scene.ends_with(extension))
			{
				return scene;
			}

			const std::size_t start = scene.rfind('/') == std::string::npos ? 0 : scene.rfind('/') + 1;
			return scene.substr(start, scene.size() - extension.size() - start);
		}

	} // namespace

	LoadingScreen::LoadingScreen(UiRuntime& uiValue, SceneSystem& scenesValue) : ui(uiValue), scenes(scenesValue)
	{
		document = ui.CreateDocument();
		UI::UiStyle rootStyle;
		rootStyle.Flow = UI::UiFlow::Overlay;
		document->SetStyle(document->GetRoot(), rootStyle);

		UI::UiStyle pageStyle;
		pageStyle.Width = pageStyle.Height = UI::UiLength::Percent(1.0f);
		pageStyle.Flow = UI::UiFlow::Overlay;
		pageStyle.Background = Page;
		pageStyle.HitTest = true; // Nothing behind it is clickable.
		pageStyle.Focusable = true;
		page = UI::CreateStyledNode(*document, document->GetRoot(), pageStyle);

		UI::UiStyle contentStyle;
		contentStyle.Absolute = true;
		contentStyle.AnchorMin = contentStyle.AnchorMax = contentStyle.Pivot = { 0.5f, 0.5f };
		contentStyle.AlignItems = UI::UiAlign::Center;
		contentStyle.Gap = 14.0f;
		content = UI::CreateStyledNode(*document, page, contentStyle);

		UI::UiStyle ringStyle;
		ringStyle.Width = ringStyle.Height = UI::UiLength::Pixels(2.0f * RingRadius + 24.0f);
		ringStyle.Margin = { 0, 0, 0, 14 };
		const auto ring = UI::CreateStyledNode(*document, content, ringStyle);

		for (int i = 0; i < DotCount; ++i)
		{
			UI::UiStyle dot;
			dot.Absolute = true;
			dot.AnchorMin = dot.AnchorMax = dot.Pivot = { 0.5f, 0.5f };
			dots.push_back(UI::CreateStyledNode(*document, ring, dot));
		}

		titleLabel = UI::CreateLabel(*document, content, ui.GetBoldFonts(), "", TitleSize);
		UI::UiStyle muted;
		muted.TextColor = UI::UiSrgbHex(0x9fb2cc);
		textLabel = UI::CreateLabel(*document, content, ui.GetFonts(), "", TextSize, muted);

		UI::UiStyle trackStyle;
		trackStyle.Width = UI::UiLength::Pixels(BarWidth);
		trackStyle.Height = UI::UiLength::Pixels(BarHeight);
		trackStyle.CornerRadius = BarHeight * 0.5f;
		trackStyle.Flow = UI::UiFlow::Overlay;
		trackStyle.Background = UI::UiSrgbHex(0x1a2536);
		const auto track = UI::CreateStyledNode(*document, content, trackStyle);
		UI::UiStyle barStyle;
		barStyle.Width = UI::UiLength::Pixels(0.0f);
		barStyle.Height = UI::UiLength::Pixels(BarHeight);
		barStyle.CornerRadius = BarHeight * 0.5f;
		barStyle.Background = Cool;
		barStyle.Gradient = UI::UiGradient::Horizontal;
		barStyle.BackgroundEnd = Warm;
		bar = UI::CreateStyledNode(*document, track, barStyle);
		UI::UiStyle sheenStyle;
		sheenStyle.Absolute = true;
		sheenStyle.Height = UI::UiLength::Pixels(BarHeight);
		sheenStyle.CornerRadius = BarHeight * 0.5f;
		sheenStyle.Background = UI::UiSrgbHex(0xffffff);
		sheen = UI::CreateStyledNode(*document, track, sheenStyle);
		overlay = ui.AddOverlay(document, Order);
	}

	bool LoadingScreen::IsPlainScene(const std::string& scene)
	{
		const auto& names = PlainScenes();
		return std::find(names.begin(), names.end(), scene) != names.end();
	}

	std::vector<std::pair<std::string, LoadingScreen::Cover>>& LoadingScreen::Covers()
	{
		static std::vector<std::pair<std::string, Cover>> covers;
		return covers;
	}

	void LoadingScreen::AddCoveredScene(std::string scene, Cover cover)
	{
		Covers().emplace_back(std::move(scene), std::move(cover));
	}

	void LoadingScreen::RemoveCoveredScene(const std::string& scene)
	{
		std::erase_if(Covers(),
			[&](const auto& entry)
			{
				return entry.first == scene;
			});
	}

	void LoadingScreen::Cancel()
	{
		if (state == State::Hidden)
		{
			return;
		}

		if (cover)
		{
			(*cover)(ui, covering, 0.0f);
			cover = nullptr;
		}

		target.clear();
		shown = 0.0f;
		state = State::Hidden;
		ui.SetOverlayVisible(overlay, false);
		ui.SetSceneOpacity(1.0f);
	}

	const LoadingScreen::Cover* LoadingScreen::FindCover(const std::string& scene)
	{
		for (const auto& [name, value] : Covers())
		{
			if (name == scene)
			{
				return &value;
			}
		}

		return nullptr;
	}

	LoadingScreen::~LoadingScreen()
	{
		ui.RemoveOverlay(overlay);
	}

	void LoadingScreen::SetText(UI::UiNodeId label, const std::string& text, float size, bool bold)
	{
		if (document->GetText(label) != text)
		{
			document->SetText(label, bold ? ui.GetBoldFonts() : ui.GetFonts(), text, size);
		}
	}

	void LoadingScreen::Begin(State value, const std::string& title)
	{
		if (state == State::Hidden || state == State::Revealing)
		{
			time = 0.0f;
		}

		// The game's own screen: the one it is going to, or the one it leaves.
		covering = value == State::Covering ? target : scenes.GetActiveSceneName();
		const Cover* next = FindCover(covering);

		if (!next && value == State::Covering)
		{
			next = FindCover(scenes.GetActiveSceneName());
		}

		if (cover && next != cover)
		{
			(*cover)(ui, covering, 0.0f); // Another one takes over: this one goes.
		}

		cover = next;
		state = value;
		plain = std::exchange(plainNext, false);
		loading = settling = progress = 0.0f;
		steady = 0;
		SetText(titleLabel, title, TitleSize, true);
		SetText(textLabel, "Getting ready", TextSize, false);
		ui.SetOverlayVisible(overlay, true);
		TakeFocus();
	}

	void LoadingScreen::TakeFocus()
	{
		document->Focus({});
		document->Focus(page);
	}

	void LoadingScreen::Go(std::string scene, std::string title)
	{
		if (!scenes.FindSceneId(scene).IsValid())
		{
			scenes.RequestScene(std::move(scene)); // Says what is wrong with it.
			return;
		}

		target = std::move(scene);

		// To or from a scene that asked for it.
		if (IsPlainScene(target) || IsPlainScene(scenes.GetActiveSceneName()))
		{
			plainNext = true;
		}

		if (title.empty())
		{
			title = GetShownName(target);
		}

		if (state == State::Covering)
		{
			covering = target;
			SetText(titleLabel, title, TitleSize, true);
		}
		else
		{
			Begin(State::Covering, title);
		}

		if (std::exchange(atOnce, false))
		{
			shown = 1.0f;
		}
	}

	void LoadingScreen::Update(double realDelta)
	{
		if (state == State::Hidden || state == State::Revealing)
		{
			// A scene that was not asked for here, or one that starts over.
			if (!scenes.IsLoading())
			{
				if (state == State::Hidden)
				{
					return;
				}
			}
			else
			{
				if (IsPlainScene(scenes.GetActiveSceneName()))
				{
					plainNext = true;
				}

				Begin(State::Loading, GetShownName(scenes.GetActiveSceneName()));
				shown = 1.0f;
			}
		}

		const float real = float(realDelta);
		const float dt = std::min(real, LongestFrame);
		time += dt;

		switch (state)
		{
		case State::Covering:
			// One frame with nothing else to be seen, and then the switch may take a moment.
			if (shown >= 1.0f)
			{
				state = State::Loading;
				scenes.RequestScene(std::exchange(target, {}));
				break;
			}

			shown = std::min(shown + dt / CoverSeconds, 1.0f);
			break;
		case State::Loading:
			loading += dt;

			if (scenes.IsLoading())
			{
				progress += std::max(scenes.GetLoadingProgress() - progress, 0.0f) * (1.0f - std::exp(-dt * 8.0f));

				if (const std::string& text = scenes.GetLoadingText(); !text.empty())
				{
					SetText(textLabel, text, TextSize, false);
				}

				settling = 0.0f;
				steady = 0;
				break;
			}

			if (settling <= 0.0f)
			{
				TakeFocus(); // The new scene may have taken it.
			}

			progress += (1.0f - progress) * (1.0f - std::exp(-dt * 14.0f));
			settling += real;
			steady = real < SteadyFrame ? steady + 1 : 0;

			if (loading > (cover ? LeastCoverSeconds : LeastSeconds) && (steady >= SteadyFrames || settling > SettleSeconds))
			{
				state = State::Revealing;
				document->Focus({});
			}

			break;
		case State::Revealing:
			progress = 1.0f;
			shown -= dt / RevealSeconds;

			if (shown <= 0.0f)
			{
				shown = 0.0f;
				state = State::Hidden;
				ui.SetOverlayVisible(overlay, false);

				if (cover)
				{
					(*cover)(ui, covering, 0.0f);
					cover = nullptr;
				}

				return;
			}

			break;
		default:
			break;
		}

		Draw();
	}

	void LoadingScreen::Draw()
	{
		const bool leaving = state == State::Revealing;
		const float covered = Ease(shown);
		auto pageStyle = document->GetStyle(page);
		pageStyle.Opacity = cover ? 0.0f : covered;
		document->SetStyle(page, pageStyle);

		if (cover)
		{
			(*cover)(ui, covering, covered);
			return;
		}

		// It rises into place; leaving, it goes on up.
		const float arrival = leaving ? 1.0f : Ease((time - 0.1f) / 0.5f);
		auto contentStyle = document->GetStyle(content);
		contentStyle.Offset = { 0.0f, (1.0f - arrival) * 26.0f - (leaving ? (1.0f - covered) * 26.0f : 0.0f) };
		contentStyle.Opacity = plain ? 0.0f : arrival;
		document->SetStyle(content, contentStyle);

		// The ring unfolds as it turns, and opens out in the end.
		const float unfold = leaving ? 1.0f + 0.9f * (1.0f - covered) : Ease(time / 0.8f);

		for (int i = 0; i < DotCount; ++i)
		{
			const float turn = float(i) / float(DotCount);
			const float angle = (turn + (1.0f - std::min(unfold, 1.0f)) * 0.5f) * 6.2831853f;
			// Two comets, half a turn apart, each with a tail that fades.
			const float along = (turn - time * TurnsPerSecond) * 2.0f;
			const float glow = std::pow(along - std::floor(along), 3.5f);
			const bool second = std::fmod(std::floor(along) + 1000.0f, 2.0f) > 0.5f;
			const float size = DotSize + 5.0f * glow;
			const float radius = RingRadius * unfold;
			auto style = document->GetStyle(dots[std::size_t(i)]);
			style.Offset = { std::cos(angle) * radius, std::sin(angle) * radius };
			style.Width = style.Height = UI::UiLength::Pixels(size);
			style.CornerRadius = size * 0.5f;
			style.Background = second ? Warm : Cool;
			style.Opacity = 0.14f + 0.86f * glow;
			document->SetStyle(dots[std::size_t(i)], style);
		}

		auto barStyle = document->GetStyle(bar);
		barStyle.Width = UI::UiLength::Pixels(BarWidth * progress);
		document->SetStyle(bar, barStyle);

		// Something always runs along the track: a task may say nothing for seconds.
		const float run = time / SheenSeconds;
		const float from = (run - std::floor(run)) * (BarWidth + SheenWidth) - SheenWidth;
		const float start = std::max(from, 0.0f);
		const float end = std::min(from + SheenWidth, BarWidth);
		auto sheenStyle = document->GetStyle(sheen);
		sheenStyle.Offset = { start, 0.0f };
		sheenStyle.Width = UI::UiLength::Pixels(std::max(end - start, 0.0f));
		sheenStyle.Opacity = leaving ? 0.0f : 0.3f;
		document->SetStyle(sheen, sheenStyle);
	}

} // namespace Engine
