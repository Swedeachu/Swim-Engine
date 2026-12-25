#include "Racing/BoostMeter.h"

#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"

#include <algorithm>
#include <cmath>

namespace TakedownRush
{

	namespace
	{

		using namespace Swim::UI;

		// As BoostFire.cpp bakes it.
		constexpr int FireWidth = 640;
		constexpr int FireHeight = 144;
		constexpr float BurnerEnd = 0.93f; // Where along the picture the burning streak stops.

		constexpr const char* Files[] = { BoostPictures[0], BoostPictures[1], BoostPictures[2], BoostPictures[2], BoostPictures[3], BoostPictures[3] }; // By Part.

	} // namespace

	void BoostMeter::Build(UiDocument& document, UiNodeId streak)
	{
		pictures = {};
		clock = shown = blue = heat = flash = 0.0f;
		area = streak;

		if (!area)
		{
			return;
		}

		for (UiNodeId& node : nodes)
		{
			UiStyle style;
			style.Absolute = true;
			style.AnchorMin = style.AnchorMax = style.Pivot = { 0.0f, 1.0f };
			style.Visible = false;
			node = CreateStyledNode(document, area, style);
		}
	}

	void BoostMeter::Update(UiDocument& document, Engine::SceneContent* content, float boost, bool burning, float dt)
	{
		if (!area || !document.Contains(area))
		{
			return;
		}

		const UiRect full = document.GetBounds(area); // Of a full streak.

		if (full.Width < 1.0f)
		{
			return; // Not laid out yet.
		}

		const float fireWidth = full.Width / BurnerEnd;
		const float fireHeight = fireWidth * FireHeight / FireWidth;

		for (std::size_t k = 0; k < pictures.size(); ++k)
		{
			// Every time: a picture that is read again has another number.
			const auto picture = content ? content->GetPicture(Files[k]) : std::nullopt;
			pictures[k] = picture ? picture->Texture : 0;
			sampler = picture ? picture->Sampler : sampler;
		}

		const auto toward = [&](float from, float to, float rate) { return from + (to - from) * (1.0f - std::exp(-dt * rate)); };
		boost = std::clamp(boost, 0.0f, 1.0f);
		shown = toward(shown, boost, 14.0f);
		blue = toward(blue, glm::smoothstep(0.62f, 0.80f, boost), 5.0f);
		heat = toward(heat, burning ? 1.0f : 0.0f, 9.0f);
		flash = std::max(0.0f, flash - dt * 1.8f);
		clock += dt * (30.0f + 12.0f * heat);

		const auto place = [&](Part part, float bottom, float width, float height, const UiRect& uv, float strength)
		{
			UiStyle style = document.GetStyle(nodes[part]);
			const bool visible = pictures[part] != 0 && strength > 0.004f && width > 0.5f;

			if (!visible && !style.Visible)
			{
				return;
			}

			style.Visible = visible;
			style.Offset = { 0.0f, -bottom };
			style.Width = UiLength::Pixels(std::max(width, 1.0f));
			style.Height = UiLength::Pixels(height);
			document.SetStyle(nodes[part], style);

			if (visible)
			{
				UiImage image;
				image.Texture = pictures[part];
				image.Sampler = sampler;
				image.Size = { std::max(width, 1.0f), height };
				image.Fit = UiImageFit::Stretch;
				image.Uv = uv;
				image.Tint = { 1.0f, 1.0f, 1.0f, std::min(strength, 1.0f) };
				document.SetImage(nodes[part], image);
			}
		};

		const float lit = full.Width * shown;
		const float flicker = 0.90f + 0.06f * std::sin(clock * 0.61f) + 0.04f * std::sin(clock * 1.43f + 1.0f);
		const float glow = std::min(1.0f, (0.62f + 0.38f * std::max(heat, shown)) * flicker + flash);
		place(Ember, 0.0f, lit, full.Height, { 0.0f, 0.0f, std::max(shown, 0.001f), 1.0f }, glow * (1.0f - blue));
		place(EmberBlue, 0.0f, lit, full.Height, { 0.0f, 0.0f, std::max(shown, 0.001f), 1.0f }, glow * blue);

		// The fire belongs to the end of the burning part and comes along with it: the picture is
		// held by its right end, and what is left of the tyre is cut off behind it.
		const float past = fireWidth * (1.0f - BurnerEnd);
		const float width = lit + past;
		const float share = std::clamp(width / fireWidth, 0.001f, 1.0f);
		const int frames = 40;
		const float at = std::fmod(clock, static_cast<float>(frames));
		const int now = std::min(static_cast<int>(at), frames - 1);
		const float mix = at - static_cast<float>(now);
		const float height = fireHeight * (0.86f + 0.10f * shown + 0.18f * heat + 0.12f * flash);
		// Low on boost it is a small fire.
		const float strength = glm::smoothstep(0.0f, 0.05f, shown) * (0.80f + 0.20f * std::max(shown, heat));
		const auto fire = [&](Part part, int frame, float amount)
		{
			// A pixel short of the edge, past which the picture begins again.
			const float edge = 1.0f / static_cast<float>(FireWidth);
			const UiRect uv{ 1.0f - share, (static_cast<float>(frame % frames) + 0.004f) / static_cast<float>(frames), share - edge, 0.992f / static_cast<float>(frames) };
			place(part, -1.0f, width, height, uv, strength * amount);
		};
		// Blended so that together they hide what one would.
		fire(Fire, now, (1.0f - blue) * (1.0f - mix * 0.5f) * (mix < 0.999f ? 1.0f : 0.0f));
		fire(FireNext, now + 1, (1.0f - blue) * mix);
		fire(FireBlue, now, blue * (1.0f - mix * 0.5f));
		fire(FireBlueNext, now + 1, blue * mix);
	}

} // namespace TakedownRush
