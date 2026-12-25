#include "Editor/Ui/Gui.h"

#include "Engine/Platform/WindowSystem.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace SwimEditor
{

	using Swim::Platform::CursorShape;
	using Swim::Platform::KeyCode;
	using Swim::Platform::MouseButton;
	using Swim::UI::UiPaintKind;
	using Swim::UI::UiPaintQuad;

	namespace
	{

		constexpr float DragDistance = 4.0f;
		constexpr double DoubleClickSeconds = 0.4;
		constexpr int FloatingLayer = 1;
		constexpr int PopupLayer = 2;
		constexpr int TopLayer = 9;

		Color Premultiply(const Color& color)
		{
			return { color.R * color.A, color.G * color.A, color.B * color.A, color.A };
		}

		WidgetId HashText(std::string_view text, WidgetId seed)
		{
			WidgetId hash = seed ^ 0xcbf29ce484222325ull;

			for (const char c : text)
			{
				hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3ull;
			}

			return hash == 0 ? 1 : hash;
		}

		// As short as it can be without hiding more than the last digits.
		std::string ShowNumber(double value, bool integer)
		{
			char text[64];

			if (integer)
			{
				std::snprintf(text, sizeof(text), "%lld", static_cast<long long>(std::llround(value)));
				return text;
			}

			const double size = std::abs(value);

			if (size != 0.0 && (size < 0.01 || size >= 1.0e7))
			{
				std::snprintf(text, sizeof(text), "%.4g", value);
				return text;
			}

			std::snprintf(text, sizeof(text), "%.3f", value);
			std::string result = text;
			result.erase(result.find_last_not_of('0') + 1);

			if (result.back() == '.')
			{
				result.pop_back();
			}

			return result == "-0" ? "0" : result;
		}

		std::optional<double> ReadNumber(std::string text)
		{
			std::erase(text, ' ');
			std::replace(text.begin(), text.end(), ',', '.');
			const char* begin = text.c_str() + (text.starts_with('+') ? 1 : 0);
			double value = 0.0;
			const auto [end, code] = std::from_chars(begin, text.c_str() + text.size(), value);

			if (code != std::errc() || end != text.c_str() + text.size() || !std::isfinite(value))
			{
				return std::nullopt;
			}

			return value;
		}

		float ToSrgb(float linear)
		{
			const float v = std::clamp(linear, 0.0f, 1.0f);
			return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
		}

		float ToLinear(float srgb)
		{
			const float v = std::clamp(srgb, 0.0f, 1.0f);
			return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
		}

		std::array<float, 3> HsvToRgb(const std::array<float, 3>& hsv)
		{
			const auto channel = [&](float shift)
			{
				const float k = std::fmod(shift + hsv[0] * 6.0f, 6.0f);
				return hsv[2] - hsv[2] * hsv[1] * std::max(0.0f, std::min({ k, 4.0f - k, 1.0f }));
			};
			return { channel(5.0f), channel(3.0f), channel(1.0f) };
		}

		std::array<float, 3> RgbToHsv(float r, float g, float b, float hueFallback)
		{
			const float high = std::max({ r, g, b });
			const float range = high - std::min({ r, g, b });
			float hue = hueFallback;

			if (range > 1.0e-5f)
			{
				hue = high == r ? (g - b) / range : high == g ? 2.0f + (b - r) / range : 4.0f + (r - g) / range;
				hue = hue / 6.0f;
				hue -= std::floor(hue);
			}

			return { hue, high > 0.0f ? range / high : 0.0f, high };
		}

	} // namespace

	// --- Rect -----------------------------------------------------------------------

	Rect Rect::CutTop(float height)
	{
		height = std::clamp(height, 0.0f, H);
		const Rect part{ X, Y, W, height };
		Y += height;
		H -= height;
		return part;
	}

	Rect Rect::CutBottom(float height)
	{
		height = std::clamp(height, 0.0f, H);
		H -= height;
		return { X, Y + H, W, height };
	}

	Rect Rect::CutLeft(float width)
	{
		width = std::clamp(width, 0.0f, W);
		const Rect part{ X, Y, width, H };
		X += width;
		W -= width;
		return part;
	}

	Rect Rect::CutRight(float width)
	{
		width = std::clamp(width, 0.0f, W);
		W -= width;
		return { X + W, Y, width, H };
	}

	Rect Rect::Intersect(const Rect& other) const
	{
		const float x = std::max(X, other.X);
		const float y = std::max(Y, other.Y);
		return { x, y, std::max(0.0f, std::min(Right(), other.Right()) - x), std::max(0.0f, std::min(Bottom(), other.Bottom()) - y) };
	}

	// --- Frame ----------------------------------------------------------------------

	std::size_t Gui::TextKeyHash::operator()(const TextKey& key) const
	{
		return static_cast<std::size_t>(HashText(key.Text, (static_cast<WidgetId>(key.Size) << 40) ^ (static_cast<WidgetId>(key.Wrap) << 8) ^ key.Face));
	}

	void Gui::Begin(const Swim::Input::InputSystem& source, Swim::Text::GlyphAtlas& atlas, Point windowSize, float displayScale, double seconds, const Taken& taken)
	{
		input = &source;
		glyphs = &atlas;
		size = windowSize;
		scale = displayScale;
		deltaTime = time == 0.0 ? 0.0 : seconds - time;
		time = seconds;
		++frame;
		lastMouse = mouse;
		mouse = taken.Pointer.value_or(Point{ source.GetMousePosition().X / scale, source.GetMousePosition().Y / scale });
		wheel = source.GetMouseScrollDelta();
		shift = !taken.Keys && source.IsShiftDown();
		control = !taken.Keys && source.IsControlDown();
		alt = !taken.Keys && source.IsAltDown();
		keys = taken.Keys ? std::vector<KeyCode>() : source.GetKeyPresses();
		constexpr MouseButton buttons[3] = { MouseButton::Left, MouseButton::Right, MouseButton::Middle };

		for (int i = 0; i < 3; ++i)
		{
			const bool was = down[i];
			down[i] = source.IsMouseButtonDown(buttons[i]);
			pressed[i] = down[i] && !was;
			released[i] = !down[i] && was;
		}

		for (auto& quads : layers)
		{
			quads.clear();
		}

		layer = 0;
		layerStack.clear();
		clips.assign(1, Rect{ 0, 0, size.X, size.Y });
		ids.assign(1, 0);
		path.clear();
		scrolls.clear();
		openPopups.clear();
		cursor = CursorShape::Arrow;
		editingSeen = false;
		dropped = drag && released[0];
		tooltipSeen = false;
		nextFloatingAreas.clear();
		nextNames.clear();

		if (pressed[0] || pressed[1])
		{
			pressedAt = mouse;

			while (!popups.empty() && !popups.back().Dialog && !popups.back().Fresh && !popups.back().Area.Contains(mouse))
			{
				popups.pop_back();
			}
		}

		if (KeyPressed(KeyCode::Escape))
		{
			if (drag)
			{
				drag.reset();
				dropped = false;
				active = 0;
			}
			else if (editing == 0 && !popups.empty() && !popups.back().Dialog)
			{
				popups.pop_back();
				std::erase(keys, KeyCode::Escape);
			}
		}

		for (Popup& popup : popups)
		{
			popup.Drawn = false;
			popup.Fresh = false;
		}
	}

	std::span<const UiPaintQuad> Gui::End()
	{
		if (drag)
		{
			layer = TopLayer;
			clips.assign(1, Rect{ 0, 0, size.X, size.Y });
			const float width = MeasureText(drag->Label) + 16.0f;
			const Rect tag{ mouse.X + 14, mouse.Y + 10, width, 20 };
			Box(tag, WithAlpha(Style::AccentDeep, 0.92f), Style::Accent, Style::Radius);
			Text(drag->Label, tag, Style::TextStrong, Align::Center);
		}

		if (!drag && !tooltip.empty() && tooltipSeen && time - tooltipSince > 0.55 && !down[0])
		{
			layer = TopLayer;
			clips.assign(1, Rect{ 0, 0, size.X, size.Y });
			const float width = std::min(300.0f, MeasureText(tooltip, Style::SmallSize) + 1.0f);
			const float height = TextBlock(tooltip, { 0, 0, width, 1000 }, Style::Text, Style::SmallSize, Font::Regular, false);
			Rect area{ mouse.X + 12, tooltipFor.Bottom() + 5, width + 16, height + 10 };
			area.X = std::clamp(area.X, 4.0f, std::max(4.0f, size.X - area.W - 4));

			if (area.Bottom() > size.Y - 4)
			{
				area.Y = tooltipFor.Y - area.H - 5;
			}

			Shadow(area, 4);
			Box(area, Style::Raised, Style::BorderStrong, Style::Radius);
			TextBlock(tooltip, area.Inset(8, 5), Style::Text, Style::SmallSize);
		}

		if (!tooltipSeen)
		{
			tooltip.clear();
		}

		focusNext = false;

		if (released[0])
		{
			drag.reset();
		}

		if (!down[0])
		{
			active = 0;
			dragging = false;
		}

		if (editing != 0 && !editingSeen)
		{
			editing = 0; // What was being edited is gone.
		}

		std::erase_if(popups,
			[](const Popup& popup)
			{
				return !popup.Drawn && !popup.Fresh;
			});
		floatingAreas = nextFloatingAreas;
		names.swap(nextNames);

		if (texts.size() > 6000)
		{
			std::erase_if(texts,
				[this](const auto& entry)
				{
					return entry.second.Used + 120 < frame;
				});
		}

		output.clear();

		for (const auto& quads : layers)
		{
			output.insert(output.end(), quads.begin(), quads.end());
		}

		return output;
	}

	bool Gui::KeyPressed(KeyCode key) const
	{
		return std::find(keys.begin(), keys.end(), key) != keys.end();
	}

	bool Gui::Shortcut(KeyCode key, bool withControl, bool withShift)
	{
		if (editing != 0 || !popups.empty() || control != withControl || shift != withShift || alt || !KeyPressed(key))
		{
			return false;
		}

		std::erase(keys, key);
		return true;
	}

	// --- Painting -------------------------------------------------------------------

	void Gui::Emit(UiPaintQuad quad)
	{
		const Rect& clip = clips.back();

		if (quad.Bounds.X >= clip.Right() || quad.Bounds.Y >= clip.Bottom() || quad.Bounds.X + quad.Bounds.Width <= clip.X ||
			quad.Bounds.Y + quad.Bounds.Height <= clip.Y)
		{
			return;
		}

		quad.Clip = { clip.X, clip.Y, clip.W, clip.H };
		layers[layer].push_back(std::move(quad));
	}

	void Gui::Fill(const Rect& rect, const Color& color, float radius)
	{
		if (color.A > 0.0f)
		{
			UiPaintQuad quad;
			quad.Bounds = { rect.X, rect.Y, rect.W, rect.H };
			quad.Color = Premultiply(color);
			quad.CornerRadius = radius;
			Emit(quad);
		}
	}

	void Gui::Box(const Rect& rect, const Color& fill, const Color& border, float radius, float width)
	{
		UiPaintQuad quad;
		quad.Bounds = { rect.X, rect.Y, rect.W, rect.H };
		quad.Color = Premultiply(fill);
		quad.BorderColor = Premultiply(border);
		quad.BorderWidth = std::max(1.0f, std::round(width * scale)) / scale;
		quad.CornerRadius = radius;
		Emit(quad);
	}

	void Gui::GradientFill(const Rect& rect, const Color& from, const Color& to, bool horizontal, float radius)
	{
		UiPaintQuad quad;
		quad.Bounds = { rect.X, rect.Y, rect.W, rect.H };
		quad.Color = Premultiply(from);
		quad.ColorEnd = Premultiply(to);
		quad.Gradient = horizontal ? Swim::UI::UiGradient::Horizontal : Swim::UI::UiGradient::Vertical;
		quad.CornerRadius = radius;
		Emit(quad);
	}

	void Gui::Shadow(const Rect& rect, float radius)
	{
		// Enough steps that none of them shows on a light picture.
		for (int i = 1; i <= 16; ++i)
		{
			const float grow = static_cast<float>(i * i) * 0.085f;
			Fill({ rect.X - grow, rect.Y - grow + 3, rect.W + 2 * grow, rect.H + 2 * grow }, Hex(0x000000, 0.06f), radius + grow);
		}
	}

	void Gui::Image(const Rect& rect, std::uint32_t texture, float aspect)
	{
		const float wanted = rect.W / std::max(1.0f, rect.H);
		const float width = std::min(1.0f, wanted / aspect);
		const float height = std::min(1.0f, aspect / wanted);
		UiPaintQuad quad;
		quad.Kind = UiPaintKind::Image;
		quad.Bounds = { rect.X, rect.Y, rect.W, rect.H };
		quad.Color = { 1.0f, 1.0f, 1.0f, 1.0f };
		quad.Uv = { (1.0f - width) * 0.5f, (1.0f - height) * 0.5f, width, height };
		quad.Texture = texture;
		quad.Sampler = iconSampler;
		Emit(quad);
	}

	void Gui::DrawIcon(Icon icon, const Rect& rect, const Color& color, float iconSize)
	{
		if (!icons || icon == Icon::None)
		{
			return;
		}

		const auto& place = icons->Places[static_cast<int>(icon)][IconAtlas::SizeIndex(iconSize)];
		const float side = static_cast<float>(place.Size) / scale;
		// On whole pixels, where the picture was drawn for.
		const float x = std::round((rect.X + (rect.W - side) * 0.5f) * scale) / scale;
		const float y = std::round((rect.Y + (rect.H - side) * 0.5f) * scale) / scale;
		UiPaintQuad quad;
		quad.Kind = UiPaintKind::Image;
		quad.Bounds = { x, y, side, side };
		quad.Color = Premultiply(color);
		quad.Uv = { static_cast<float>(place.X) / static_cast<float>(icons->Width), static_cast<float>(place.Y) / static_cast<float>(icons->Height),
			static_cast<float>(place.Size) / static_cast<float>(icons->Width), static_cast<float>(place.Size) / static_cast<float>(icons->Height) };
		quad.Texture = iconTexture;
		quad.Sampler = iconSampler;
		Emit(quad);
	}

	const Swim::Text::TextLayout& Gui::Layout(std::string_view text, float fontSize, Font font, float wrap)
	{
		TextKey key{ std::string(text), static_cast<std::uint32_t>(fontSize * 64.0f), static_cast<std::uint8_t>(font),
			static_cast<std::uint32_t>(wrap * 4.0f) };
		CachedText& cached = texts[key];

		if (!cached.Layout)
		{
			Swim::Text::TextLayoutDesc desc;
			desc.Size = fontSize;
			desc.Direction = Swim::Text::TextDirection::LeftToRight;

			if (wrap > 0.0f)
			{
				desc.Wrap = Swim::Text::TextWrap::Word;
				desc.MaxWidth = wrap;
			}

			const auto& collection = font == Font::Bold ? fonts.Bold : font == Font::Mono ? fonts.Mono : fonts.Regular;
			cached.Layout = std::make_shared<const Swim::Text::TextLayout>(text, collection ? collection : fonts.Regular, desc);
		}

		cached.Used = frame;
		return *cached.Layout;
	}

	void Gui::DrawLayout(const Swim::Text::TextLayout& layout, float x, float y, const Color& color)
	{
		const Color tint = Premultiply(color);
		const auto& desc = glyphs->GetDesc();
		const float page = static_cast<float>(desc.PageSize);
		const float fontSize = layout.GetDesc().Size;

		for (const auto& glyph : layout.GetGlyphs())
		{
			const auto entry = glyphs->Get(layout.GetFonts()->GetFace(glyph.Face), glyph.Glyph);

			if (entry.Page == Swim::Text::NoAtlasPage)
			{
				continue;
			}

			// The baseline on a whole pixel keeps the letters' feet sharp.
			const float penX = x + glyph.X;
			const float penY = std::round((y + glyph.Y) * scale) / scale;
			UiPaintQuad quad;
			quad.Kind = entry.Color ? UiPaintKind::ColorGlyph : UiPaintKind::Glyph;
			quad.Bounds = { penX + entry.Left * fontSize, penY - entry.Top * fontSize, entry.WidthEm * fontSize, entry.HeightEm * fontSize };
			quad.Color = tint;
			quad.AtlasPage = entry.Page;
			quad.Uv = { static_cast<float>(entry.X) / page, static_cast<float>(entry.Y) / page, static_cast<float>(entry.Width) / page,
				static_cast<float>(entry.Height) / page };
			quad.DistanceRange = desc.DistanceRange;
			Emit(quad);
		}
	}

	float Gui::MeasureText(std::string_view text, float fontSize, Font font)
	{
		return text.empty() ? 0.0f : Layout(text, fontSize, font).GetWidth();
	}

	void Gui::Text(std::string_view text, const Rect& rect, const Color& color, Align align, float fontSize, Font font)
	{
		if (text.empty() || rect.W <= 1.0f || rect.Intersect(clips.back()).H <= 0.0f)
		{
			return;
		}

		std::string cut;
		const Swim::Text::TextLayout* layout = &Layout(text, fontSize, font);

		if (layout->GetWidth() > rect.W + 0.5f)
		{
			const float room = rect.W - MeasureText("\xE2\x80\xA6", fontSize, font);
			const std::uint32_t end = room > 0.0f ? layout->HitTest(room, layout->GetHeight() * 0.5f) : 0;
			cut = layout->GetText().substr(0, end) + "\xE2\x80\xA6";
			layout = &Layout(cut, fontSize, font);
		}

		const float width = layout->GetWidth();
		const float x = align == Align::Left ? rect.X : align == Align::Center ? rect.X + (rect.W - width) * 0.5f : rect.Right() - width;
		DrawLayout(*layout, std::round(x * scale) / scale, rect.Y + (rect.H - layout->GetHeight()) * 0.5f, color);
	}

	float Gui::TextBlock(std::string_view text, const Rect& rect, const Color& color, float fontSize, Font font, bool draw)
	{
		if (text.empty())
		{
			return 0.0f;
		}

		const auto& layout = Layout(text, fontSize, font, std::max(rect.W, 8.0f));

		if (draw)
		{
			DrawLayout(layout, rect.X, rect.Y, color);
		}

		return layout.GetHeight();
	}

	void Gui::PushClip(const Rect& rect)
	{
		clips.push_back(clips.back().Intersect(rect));
	}

	void Gui::PopClip()
	{
		clips.pop_back();
	}

	// --- Identity and the pointer ---------------------------------------------------

	void Gui::PushId(std::string_view name)
	{
		ids.push_back(HashText(name, ids.back()));

		if (recording)
		{
			path.push_back((path.empty() ? std::string() : path.back()) + std::string(name) + "/");
		}
	}

	void Gui::PushRoot(std::string_view name)
	{
		ids.push_back(HashText(name, 0));

		if (recording)
		{
			path.push_back(std::string(name) + "/");
		}
	}

	void Gui::PopId()
	{
		ids.pop_back();

		if (!path.empty())
		{
			path.pop_back();
		}
	}

	WidgetId Gui::MakeId(std::string_view name) const
	{
		return HashText(name, ids.back());
	}

	bool Gui::Covered(Point p) const
	{
		const int above = static_cast<int>(popups.size()) - 1 + PopupLayer;

		if (!popups.empty() && layer < above)
		{
			return true; // A popup or dialog is open above: only it can be used.
		}

		if (layer <= FloatingLayer)
		{
			const std::size_t own = layer == FloatingLayer ? nextFloatingAreas.size() : 0;

			for (std::size_t i = own; i < floatingAreas.size(); ++i)
			{
				if (floatingAreas[i].Contains(p))
				{
					return true;
				}
			}
		}

		return false;
	}

	bool Gui::IsHovered(const Rect& rect) const
	{
		return rect.Contains(mouse) && clips.back().Contains(mouse) && !Covered(mouse);
	}

	Interaction Gui::Interact(std::string_view name, const Rect& rect)
	{
		const WidgetId id = MakeId(name);
		Interaction result;

		if (recording)
		{
			const Rect visible = rect.Intersect(clips.back());

			if (visible.W > 0.0f && visible.H > 0.0f)
			{
				nextNames.insert_or_assign((path.empty() ? std::string() : path.back()) + std::string(name), visible);
			}
		}

		const bool over = IsHovered(rect);
		result.Hovered = over && !drag && (active == 0 || active == id);

		if (pressed[0] && result.Hovered && active == 0)
		{
			active = id;
			dragging = false;
			result.Pressed = true;
		}

		result.RightClicked = released[1] && over && rect.Contains(pressedAt) && !drag;

		if (active != id)
		{
			return result;
		}

		result.Held = down[0];

		if (down[0] && !dragging && std::hypot(mouse.X - pressedAt.X, mouse.Y - pressedAt.Y) >= DragDistance)
		{
			dragging = true;
			result.DragStarted = true;
		}

		result.Dragging = dragging && down[0];

		if (result.Dragging)
		{
			result.Delta = result.DragStarted ? Point{ mouse.X - pressedAt.X, mouse.Y - pressedAt.Y } : GetMouseDelta();
		}

		if (released[0])
		{
			result.Released = true;
			result.Clicked = over && !dragging;

			if (result.Clicked)
			{
				result.DoubleClicked = lastClick == id && time - lastClickTime < DoubleClickSeconds &&
					std::hypot(mouse.X - lastClickAt.X, mouse.Y - lastClickAt.Y) < 5.0f;
				lastClick = result.DoubleClicked ? 0 : id;
				lastClickTime = time;
				lastClickAt = mouse;
			}
		}

		return result;
	}

	void Gui::BeginFloating(const Rect& area)
	{
		layerStack.push_back(layer);
		layer = FloatingLayer;
		nextFloatingAreas.push_back(area);
	}

	void Gui::EndFloating()
	{
		layer = layerStack.back();
		layerStack.pop_back();
	}

	void Gui::BeginOverlay()
	{
		layerStack.push_back(layer);
		layer = TopLayer - 1;
		clips.push_back({ 0, 0, size.X, size.Y });
	}

	void Gui::EndOverlay()
	{
		clips.pop_back();
		layer = layerStack.back();
		layerStack.pop_back();
	}

	bool Gui::TakeDrop(std::string_view type)
	{
		const bool taken = dropped && drag && drag->Type == type;
		dropped = dropped && !taken;
		return taken;
	}

	// --- Controls -------------------------------------------------------------------

	bool Gui::Button(std::string_view label, const Rect& rect, bool enabled, bool primary)
	{
		const Interaction it = enabled ? Interact(label, rect) : Interaction{};
		Color fill = primary ? (it.Held ? Style::AccentDeep : it.Hovered ? Style::AccentBright : Style::Accent)
							 : (it.Held ? Style::Field : it.Hovered ? Style::Hover : Style::Raised);
		Color text = primary ? Style::TextStrong : Style::Text;

		if (!enabled)
		{
			fill = Style::Header;
			text = Style::TextFaint;
		}

		Box(rect, fill, primary && enabled ? fill : it.Hovered ? Style::BorderStrong : Style::Border, Style::Radius);
		Text(label, rect, text, Align::Center);
		return it.Clicked;
	}

	bool Gui::IconButton(std::string_view name, Icon icon, const Rect& rect, std::string_view tip, bool on, bool enabled, const Color* tint)
	{
		const Interaction it = enabled ? Interact(name, rect) : Interaction{};

		if (on)
		{
			Box(rect, WithAlpha(Style::Accent, it.Hovered ? 0.42f : 0.28f), WithAlpha(Style::Accent, 0.75f), Style::Radius);
		}
		else if (it.Hovered)
		{
			Fill(rect, it.Held ? Style::Field : Style::Hover, Style::Radius);
		}

		DrawIcon(icon, rect, !enabled ? Style::TextFaint : tint ? *tint : on ? Style::TextStrong : it.Hovered ? Style::Text : Style::TextDim);
		Tooltip(rect, tip);
		return it.Clicked;
	}

	bool Gui::Checkbox(std::string_view name, const Rect& rect, bool& value, bool mixed)
	{
		const Rect box{ rect.X, rect.Y + (rect.H - 14) * 0.5f, 14, 14 };
		const Interaction it = Interact(name, { rect.X - 2, rect.Y, 18, rect.H });
		const bool filled = value && !mixed;
		Box(box, filled ? Style::Accent : Style::Field, filled ? Style::Accent : it.Hovered ? Style::Accent : Style::BorderStrong, Style::Radius);

		if (mixed)
		{
			Fill(box.Center(7, 2), Style::TextDim);
		}
		else if (value)
		{
			DrawIcon(Icon::Check, box, Style::TextStrong, 14.0f);
		}

		if (it.Clicked)
		{
			value = mixed || !value;
		}

		return it.Clicked;
	}

	EditResult Gui::Number(std::string_view name, const Rect& rect, double& value, const NumberOptions& options)
	{
		const WidgetId id = MakeId(name);
		EditResult result;

		if (focusNext && editing == 0)
		{
			focusNext = false;
			wantsFocus = id;
		}

		if (editing == id || wantsFocus == id)
		{
			std::string text;

			if (editing != id)
			{
				char exact[64];
				const auto end = options.Integer ? std::to_chars(exact, exact + sizeof(exact), static_cast<long long>(std::llround(value)))
												 : std::to_chars(exact, exact + sizeof(exact), static_cast<float>(value));
				text.assign(exact, end.ptr);
			}

			result = EditText(id, name, rect, text, {}, Icon::None, false, false);

			if (result.Changed)
			{
				result = {};

				if (const auto typed = ReadNumber(text))
				{
					const double limited = std::clamp(options.Integer ? std::round(*typed) : *typed, options.Min, options.Max);
					result.Changed = limited != value || options.Mixed;
					result.Committed = result.Changed;
					value = limited;
				}
			}

			return result;
		}

		const Interaction it = Interact(name, rect);
		Box(rect, Style::Field, it.Held || it.Hovered ? Style::Accent : Style::Border, Style::Radius);

		if (options.Slider && options.Max > options.Min && !options.Mixed)
		{
			const float part = static_cast<float>(std::clamp((value - options.Min) / (options.Max - options.Min), 0.0, 1.0));
			Fill({ rect.X + 1, rect.Y + 1, (rect.W - 2) * part, rect.H - 2 }, WithAlpha(Style::Accent, 0.38f), 2.0f);
			Fill({ rect.X + 1 + (rect.W - 4) * part, rect.Y + 2, 2, rect.H - 4 }, Style::Accent, 1.0f);
		}

		if (options.Mark)
		{
			Fill({ rect.X + 1, rect.Y + 1, 2.5f, rect.H - 2 }, *options.Mark, 1.0f);
		}

		Text(options.Mixed ? std::string("\xE2\x80\x94") : ShowNumber(value, options.Integer), rect.Inset(6, 0), Style::Text);

		if (it.Hovered || it.Held)
		{
			cursor = CursorShape::ResizeHorizontal;
		}

		if (it.Pressed)
		{
			numberStart = value;
		}

		if (it.Dragging && it.Delta.X != 0.0f)
		{
			double next = numberStart;

			if (options.Slider)
			{
				next = options.Min + (options.Max - options.Min) * static_cast<double>((mouse.X - rect.X) / std::max(rect.W, 1.0f));
			}
			else
			{
				const double step = options.Step > 0.0 ? options.Step : options.Integer ? 0.1 : std::max(0.005, std::abs(numberStart) * 0.005);
				numberStart += static_cast<double>(it.Delta.X) * step * (shift ? 10.0 : alt ? 0.1 : 1.0);
				next = numberStart;
			}

			next = std::clamp(options.Integer ? std::round(next) : next, options.Min, options.Max);
			result.Changed = next != value;
			value = next;
		}

		result.Committed = it.Released && !it.Clicked;

		if (it.Clicked)
		{
			wantsFocus = id;
		}

		return result;
	}

	// --- Text -----------------------------------------------------------------------

	void Gui::BeginEditing(WidgetId id, std::string text)
	{
		editing = id;
		wantsFocus = 0;
		edit = {};
		edit.Before = text;
		edit.Text = std::move(text);
		edit.Caret = static_cast<std::uint32_t>(edit.Text.size());
		edit.Blink = time;
		edit.Undo.emplace_back(edit.Text, edit.Caret);
	}

	void Gui::PushUndo()
	{
		edit.Undo.resize(edit.UndoPosition + 1);
		edit.Undo.emplace_back(edit.Text, edit.Caret);
		edit.UndoPosition = edit.Undo.size() - 1;
	}

	void Gui::ReplaceSelection(std::string_view text)
	{
		const std::uint32_t from = std::min(edit.Caret, edit.Anchor);
		const std::uint32_t to = std::max(edit.Caret, edit.Anchor);
		edit.Text.replace(from, to - from, text);
		edit.Caret = edit.Anchor = from + static_cast<std::uint32_t>(text.size());
		PushUndo();
	}

	EditResult Gui::TextField(std::string_view name, const Rect& rect, std::string& value, std::string_view hint, Icon icon, bool mixed)
	{
		return EditText(MakeId(name), name, rect, value, hint, icon, false, mixed);
	}

	EditResult Gui::LiveTextField(std::string_view name, const Rect& rect, std::string& value, std::string_view hint, Icon icon)
	{
		return EditText(MakeId(name), name, rect, value, hint, icon, true, false);
	}

	void Gui::FocusText(std::string_view name)
	{
		wantsFocus = MakeId(name);
	}

	EditResult Gui::EditText(WidgetId id, std::string_view name, const Rect& rect, std::string& value, std::string_view hint, Icon icon, bool live,
		bool mixed)
	{
		EditResult result;
		bool began = false;

		if (focusNext && editing == 0)
		{
			focusNext = false;
			wantsFocus = id;
		}

		if (wantsFocus == id && editing != id)
		{
			BeginEditing(id, mixed ? std::string() : value);
			began = true;
		}

		const Interaction it = Interact(name, rect);
		Rect area = rect.Inset(6, 0);

		if (icon != Icon::None)
		{
			DrawIcon(icon, area.CutLeft(14), Style::TextDim, 14.0f);
			area.CutLeft(5);
		}

		if (it.Hovered)
		{
			cursor = CursorShape::IBeam;
		}

		if (editing != id)
		{
			Box(rect, Style::Field, it.Hovered ? Style::Accent : Style::Border, Style::Radius);

			if (icon != Icon::None)
			{
				DrawIcon(icon, Rect{ rect.X + 6, rect.Y, 14, rect.H }, Style::TextDim, 14.0f);
			}

			if (mixed)
			{
				Text("\xE2\x80\x94", area, Style::TextDim);
			}
			else
			{
				Text(value.empty() ? hint : std::string_view(value), area, value.empty() ? Style::TextFaint : Style::Text);
			}

			if (it.Clicked)
			{
				wantsFocus = id;
			}

			return result;
		}

		editingSeen = true;
		bool finish = false;
		bool abandon = false;

		// Escape and the other keys, in the order they came with the text.
		if (!began)
		{
			for (const auto& event : input->GetTextEditEvents())
			{
				if (event.Key == KeyCode::Unknown)
				{
					std::string typed = event.Text;
					std::erase_if(typed,
						[](char c)
						{
							return static_cast<unsigned char>(c) < 32;
						});

					if (!typed.empty() && !control)
					{
						ReplaceSelection(typed);
					}

					continue;
				}

				const auto& layout = Layout(edit.Text, Style::FontSize, Font::Regular);
				const auto move = [&](std::uint32_t target)
				{
					edit.Caret = target;

					if (!shift)
					{
						edit.Anchor = target;
					}
				};
				const std::uint32_t low = std::min(edit.Caret, edit.Anchor);
				const std::uint32_t high = std::max(edit.Caret, edit.Anchor);

				switch (event.Key)
				{
				case KeyCode::Left:
					move(!shift && low != high ? low : control ? layout.PreviousWord(edit.Caret) : layout.PreviousCaretStop(edit.Caret));
					break;
				case KeyCode::Right:
					move(!shift && low != high ? high : control ? layout.NextWord(edit.Caret) : layout.NextCaretStop(edit.Caret));
					break;
				case KeyCode::Home:
					move(0);
					break;
				case KeyCode::End:
					move(static_cast<std::uint32_t>(edit.Text.size()));
					break;
				case KeyCode::Backspace:
				case KeyCode::Delete:

					if (low == high)
					{
						const bool back = event.Key == KeyCode::Backspace;
						edit.Anchor = back ? (control ? layout.PreviousWord(edit.Caret) : layout.PreviousCaretStop(edit.Caret))
										   : (control ? layout.NextWord(edit.Caret) : layout.NextCaretStop(edit.Caret));
					}

					if (edit.Caret != edit.Anchor)
					{
						ReplaceSelection({});
					}

					break;
				case KeyCode::Tab:
					focusNext = true;
					finish = true;
					break;
				case KeyCode::Enter:
					finish = true;
					break;
				case KeyCode::Escape:
					abandon = true;
					break;
				default:

					if (control)
					{
						if (event.Key == KeyCode::A)
						{
							edit.Anchor = 0;
							edit.Caret = static_cast<std::uint32_t>(edit.Text.size());
						}
						else if (event.Key == KeyCode::C || event.Key == KeyCode::X)
						{
							if (low != high)
							{
								Swim::Platform::WindowSystem::SetClipboardText(edit.Text.substr(low, high - low));

								if (event.Key == KeyCode::X)
								{
									ReplaceSelection({});
								}
							}
						}
						else if (event.Key == KeyCode::V)
						{
							std::string pasted = Swim::Platform::WindowSystem::GetClipboardText();
							pasted.resize(std::min(pasted.find_first_of("\r\n"), pasted.size()));
							ReplaceSelection(pasted);
						}
						else if (event.Key == KeyCode::Z || event.Key == KeyCode::Y)
						{
							const bool back = event.Key == KeyCode::Z && !shift;

							if (back ? edit.UndoPosition > 0 : edit.UndoPosition + 1 < edit.Undo.size())
							{
								edit.UndoPosition += back ? static_cast<std::size_t>(-1) : 1;
								edit.Text = edit.Undo[edit.UndoPosition].first;
								edit.Caret = edit.Anchor = edit.Undo[edit.UndoPosition].second;
							}
						}
						else if (event.Key == KeyCode::S)
						{
							finish = true; // Saving stores what is being typed first.
						}
					}

					break;
				}

				edit.Blink = time;
			}
		}

		{
			const auto& layout = Layout(edit.Text, Style::FontSize, Font::Regular);
			const auto at = [&]
			{
				return layout.HitTest(mouse.X - area.X + edit.ScrollX, layout.GetHeight() * 0.5f);
			};

			if (it.Pressed && !began)
			{
				edit.Caret = at();
				edit.Blink = time;

				if (!shift)
				{
					edit.Anchor = edit.Caret;
				}
			}
			else if (it.Dragging)
			{
				edit.Caret = at();
			}

			if (it.DoubleClicked)
			{
				edit.Anchor = layout.PreviousWord(edit.Caret);
				edit.Caret = layout.NextWord(edit.Anchor);
			}

			if (area.W > 0.0f)
			{
				const float caret = layout.GetCaret(edit.Caret).X;
				edit.ScrollX = std::clamp(edit.ScrollX, caret - area.W + 1.0f, caret);
				edit.ScrollX = std::clamp(edit.ScrollX, 0.0f, std::max(0.0f, layout.GetWidth() - area.W + 1.0f));
			}

			Box(rect, Style::Window, Style::Accent, Style::Radius, 1.4f);

			if (icon != Icon::None)
			{
				DrawIcon(icon, Rect{ rect.X + 6, rect.Y, 14, rect.H }, Style::Accent, 14.0f);
			}

			PushClip({ area.X - 1, area.Y, area.W + 2, area.H });
			const float top = area.Y + (area.H - layout.GetHeight()) * 0.5f;

			for (const auto& piece : layout.GetSelectionRects(std::min(edit.Caret, edit.Anchor), std::max(edit.Caret, edit.Anchor)))
			{
				Fill({ area.X + piece.X - edit.ScrollX, top + piece.Y, piece.Width, piece.Height }, WithAlpha(Style::Accent, 0.55f));
			}

			if (edit.Text.empty() && !hint.empty())
			{
				Text(hint, area, Style::TextFaint);
			}

			DrawLayout(layout, area.X - edit.ScrollX, top, Style::TextStrong);

			if (std::fmod(time - edit.Blink, 1.06) < 0.53)
			{
				Fill({ area.X + layout.GetCaret(edit.Caret).X - edit.ScrollX, top, 1.0f, layout.GetHeight() }, Style::AccentBright);
			}

			PopClip();
		}

		// A press elsewhere ends it. What was pressed gets the press in the same frame, so the
		// owner of the text must not depend on what that changed: see Editor::Frame, which
		// applies selections after the panels were drawn.
		finish = finish || (!began && (pressed[0] || pressed[1]) && !rect.Contains(mouse));

		if (live && value != edit.Text)
		{
			value = edit.Text;
			result.Changed = true;
		}

		if (abandon)
		{
			if (live)
			{
				result.Changed = result.Changed || value != edit.Before;
				value = edit.Before;
			}

			editing = 0;
			std::erase(keys, KeyCode::Escape);
		}
		else if (finish)
		{
			result.Changed = result.Changed || edit.Text != edit.Before;
			result.Committed = true;
			value = edit.Text;
			editing = 0;
		}

		return result;
	}

	// --- Choices and colours --------------------------------------------------------

	bool Gui::Combo(std::string_view name, const Rect& rect, std::string& value, std::span<const std::string> choices, bool mixed)
	{
		const Interaction it = Interact(name, rect);
		Box(rect, Style::Raised, it.Hovered || IsPopupOpen(name) ? Style::Accent : Style::Border, Style::Radius);
		Rect area = rect.Inset(6, 0);
		DrawIcon(Icon::ChevronDown, area.CutRight(12), Style::TextDim, 14.0f);
		Text(mixed ? std::string_view("\xE2\x80\x94") : std::string_view(value), area, Style::Text);

		if (it.Clicked)
		{
			OpenPopup(name, rect);
		}

		bool changed = false;

		if (IsPopupOpen(name))
		{
			std::vector<MenuItem> items;

			for (const std::string& choice : choices)
			{
				items.push_back({ .Label = choice, .Checked = !mixed && choice == value, .Action = [&changed, &value, choice]
					{
						changed = value != choice;
						value = choice;
					} });
			}

			Menu(name, items);
		}

		return changed;
	}

	EditResult Gui::ColorField(std::string_view name, const Rect& rect, std::array<float, 4>& value, bool withAlpha, bool mixed)
	{
		const WidgetId id = MakeId(name);
		const Interaction it = Interact(name, rect);
		EditResult result;
		const float peak = std::max({ 1.0f, value[0], value[1], value[2] });
		const Color shown{ value[0] / peak, value[1] / peak, value[2] / peak, 1.0f };

		if (withAlpha && value[3] < 1.0f)
		{
			// Left as it is, right as it looks see-through.
			Fill(rect, Style::TextDim, Style::Radius);
			Fill(rect, Color{ shown.R, shown.G, shown.B, value[3] }, Style::Radius);
			Fill({ rect.X, rect.Y, rect.W * 0.5f, rect.H }, shown, Style::Radius);
			Box(rect, Color{ 0, 0, 0, 0 }, it.Hovered ? Style::Accent : Style::BorderStrong, Style::Radius);
		}
		else
		{
			Box(rect, shown, it.Hovered ? Style::Accent : Style::BorderStrong, Style::Radius);
		}

		if (mixed)
		{
			Text("\xE2\x80\x94", rect, Style::TextDim, Align::Center);
		}

		if (it.Clicked)
		{
			OpenPopup(name, rect);
			pickerFor = 0;
		}

		const auto popup = BeginPopup(name, 232, withAlpha ? 262.0f : 236.0f);

		if (!popup)
		{
			return result;
		}

		const std::array<float, 3> srgb{ ToSrgb(shown.R), ToSrgb(shown.G), ToSrgb(shown.B) };

		if (pickerFor != id)
		{
			pickerFor = id;
			pickerHsv = RgbToHsv(srgb[0], srgb[1], srgb[2], 0.58f);
		}

		const auto applyHsv = [&]
		{
			const auto rgb = HsvToRgb(pickerHsv);
			value = { ToLinear(rgb[0]), ToLinear(rgb[1]), ToLinear(rgb[2]), value[3] };
			result.Changed = true;
		};
		PushId(name);
		Rect area = popup->Inset(4);
		Rect square = area.CutTop(150);
		const auto pure = HsvToRgb({ pickerHsv[0], 1.0f, 1.0f });
		Fill(square, Color{ ToLinear(pure[0]), ToLinear(pure[1]), ToLinear(pure[2]), 1.0f });
		GradientFill(square, Hex(0xffffff), Hex(0xffffff, 0.0f), true);
		GradientFill(square, Hex(0x000000, 0.0f), Hex(0x000000), false);
		const Interaction plane = Interact("Plane", square);

		if (plane.Held)
		{
			pickerHsv[1] = std::clamp((mouse.X - square.X) / square.W, 0.0f, 1.0f);
			pickerHsv[2] = std::clamp(1.0f - (mouse.Y - square.Y) / square.H, 0.0f, 1.0f);
			applyHsv();
		}

		const Point knob{ square.X + pickerHsv[1] * square.W, square.Y + (1.0f - pickerHsv[2]) * square.H };
		Box({ knob.X - 5, knob.Y - 5, 10, 10 }, Color{ 0, 0, 0, 0 }, Hex(0x000000), 5.0f, 3.0f);
		Box({ knob.X - 4, knob.Y - 4, 8, 8 }, Color{ 0, 0, 0, 0 }, Hex(0xffffff), 4.0f, 1.5f);
		area.CutTop(8);
		const Rect hue = area.CutTop(14);

		for (int i = 0; i < 6; ++i)
		{
			const auto from = HsvToRgb({ static_cast<float>(i) / 6.0f, 1.0f, 1.0f });
			const auto to = HsvToRgb({ static_cast<float>(i + 1) / 6.0f, 1.0f, 1.0f });
			GradientFill({ hue.X + hue.W * static_cast<float>(i) / 6.0f, hue.Y, hue.W / 6.0f + 0.5f, hue.H },
				Color{ ToLinear(from[0]), ToLinear(from[1]), ToLinear(from[2]), 1.0f }, Color{ ToLinear(to[0]), ToLinear(to[1]), ToLinear(to[2]), 1.0f },
				true);
		}

		const Interaction bar = Interact("Hue", hue);

		if (bar.Held)
		{
			pickerHsv[0] = std::clamp((mouse.X - hue.X) / hue.W, 0.0f, 0.9999f);
			applyHsv();
		}

		Box({ hue.X + pickerHsv[0] * hue.W - 3, hue.Y - 2, 6, hue.H + 4 }, Color{ 0, 0, 0, 0 }, Hex(0xffffff), 2.0f, 2.0f);
		area.CutTop(8);
		result.Committed = plane.Released || bar.Released;

		if (withAlpha)
		{
			Rect row = area.CutTop(Style::ControlHeight);
			Text("Alpha", row.CutLeft(44), Style::TextDim);
			double alpha = value[3];
			const EditResult edited = Number("Alpha", row, alpha, { .Min = 0.0, .Max = 1.0, .Slider = true });
			value[3] = static_cast<float>(alpha);
			result |= edited;
			area.CutTop(6);
		}

		Rect row = area.CutTop(Style::ControlHeight);
		Text("Hex", row.CutLeft(44), Style::TextDim);
		char text[16];
		std::snprintf(text, sizeof(text), "%02X%02X%02X", static_cast<int>(srgb[0] * 255.0f + 0.5f), static_cast<int>(srgb[1] * 255.0f + 0.5f),
			static_cast<int>(srgb[2] * 255.0f + 0.5f));
		std::string hex = text;

		if (TextField("Hex", row, hex).Changed)
		{
			std::erase(hex, '#');
			std::uint32_t number = 0;
			const auto [end, code] = std::from_chars(hex.data(), hex.data() + hex.size(), number, 16);

			if (code == std::errc() && end == hex.data() + hex.size() && hex.size() == 6)
			{
				const Color typed = Hex(number);
				value = { typed.R, typed.G, typed.B, value[3] };
				pickerFor = 0;
				result.Changed = result.Committed = true;
			}
		}

		area.CutTop(6);
		Rect rgb = area.CutTop(Style::ControlHeight);
		Text("RGB", rgb.CutLeft(44), Style::TextDim);
		const float part = (rgb.W - 8) / 3.0f;

		for (int i = 0; i < 3; ++i)
		{
			constexpr const char* channels[3] = { "R", "G", "B" };
			const Color* marks[3] = { &Style::AxisX, &Style::AxisY, &Style::AxisZ };
			double number = std::round(static_cast<double>(srgb[static_cast<std::size_t>(i)]) * 255.0);
			const EditResult edited = Number(channels[i], rgb.CutLeft(part), number, { .Min = 0, .Max = 255, .Step = 0.5, .Integer = true, .Mark = marks[i] });
			rgb.CutLeft(4);

			if (edited.Changed)
			{
				value[static_cast<std::size_t>(i)] = ToLinear(static_cast<float>(number / 255.0));
				pickerFor = 0;
			}

			result |= edited;
		}

		PopId();
		EndPopup();
		return result;
	}

	// --- Scrolling ------------------------------------------------------------------

	Rect Gui::BeginScroll(std::string_view name, const Rect& rect, float contentHeight)
	{
		Scroll scroll;
		scroll.Id = MakeId(name);
		scroll.Area = rect;
		float& offset = State(scroll.Id, 0.0f);
		// Without a height, what it was in the last frame.
		const float height = contentHeight >= 0.0f ? contentHeight : State(scroll.Id + 1, 0.0f);
		const float range = std::max(0.0f, height - rect.H);

		if (contentHeight >= 0.0f)
		{
			offset = std::clamp(offset, 0.0f, range);
		}

		// Before the contents, which lie under it.
		if (range > 0.0f)
		{
			const Rect thumb = ThumbOf(rect, height, offset);
			ids.push_back(scroll.Id);
			const Interaction it = Interact("Bar", { rect.Right() - 9, thumb.Y, 9, thumb.H });
			ids.pop_back();
			scroll.BarHeld = it.Held;
			scroll.BarHovered = it.Hovered;

			if (it.Dragging)
			{
				offset = std::clamp(offset + it.Delta.Y * range / std::max(1.0f, rect.H - thumb.H), 0.0f, range);
			}
		}

		scroll.Offset = std::round(offset * scale) / scale;
		scrolls.push_back(scroll);
		PushClip(rect);
		return { rect.X, rect.Y - scroll.Offset, rect.W, 1.0e6f };
	}

	Rect Gui::ThumbOf(const Rect& area, float contentHeight, float offset)
	{
		const float height = std::min(area.H, std::max(24.0f, area.H * area.H / contentHeight));
		const float part = std::clamp(offset / std::max(1.0f, contentHeight - area.H), 0.0f, 1.0f);
		return { area.Right() - 6, area.Y + (area.H - height) * part, 4, height };
	}

	void Gui::EndScroll(float contentHeight)
	{
		const Scroll scroll = scrolls.back();
		scrolls.pop_back();
		PopClip();
		State(scroll.Id + 1, 0.0f) = contentHeight;
		float& offset = State(scroll.Id, 0.0f);
		const float range = std::max(0.0f, contentHeight - scroll.Area.H);

		if (wheel != 0.0f && range > 0.0f && IsHovered(scroll.Area))
		{
			offset -= wheel * 54.0f;
			wheel = 0.0f;
		}

		offset = std::clamp(offset, 0.0f, range);

		if (range > 0.0f)
		{
			Fill(ThumbOf(scroll.Area, contentHeight, offset), scroll.BarHeld ? Style::Accent : scroll.BarHovered ? Style::TextDim : Style::BorderStrong, 2.0f);
		}
	}

	void Gui::ScrollTo(float top, float bottom)
	{
		if (!scrolls.empty())
		{
			const Scroll& scroll = scrolls.back();
			float& offset = State(scroll.Id, 0.0f);

			if (top < scroll.Area.Y)
			{
				offset += top - scroll.Area.Y;
			}
			else if (bottom > scroll.Area.Bottom())
			{
				offset += bottom - scroll.Area.Bottom();
			}
		}
	}

	// --- Popups ---------------------------------------------------------------------

	void Gui::OpenPopup(std::string_view name, const Rect& anchor)
	{
		const WidgetId id = MakeId(name);
		// It lies on the popup it is opened from; others on top of that one go.
		popups.resize(std::min(popups.size(), openPopups.empty() ? 0 : openPopups.back() + 1));
		popups.push_back({ .Id = id, .Anchor = anchor, .Area = anchor });
	}

	bool Gui::IsPopupOpen(std::string_view name) const
	{
		const WidgetId id = MakeId(name);
		return std::any_of(popups.begin(), popups.end(),
			[id](const Popup& popup)
			{
				return popup.Id == id;
			});
	}

	std::optional<Rect> Gui::BeginPopup(std::string_view name, float width, float height)
	{
		const WidgetId id = MakeId(name);
		const auto found = std::find_if(popups.begin(), popups.end(),
			[id](const Popup& popup)
			{
				return popup.Id == id;
			});

		if (found == popups.end())
		{
			return std::nullopt;
		}

		Popup& popup = *found;
		popup.Drawn = true;
		Rect area{ popup.Anchor.X, popup.Anchor.Bottom() + 2, width, std::min(height, size.Y - 8) };

		if (area.Bottom() > size.Y - 4)
		{
			area.Y = popup.Anchor.Y - 2 - area.H >= 4 ? popup.Anchor.Y - 2 - area.H : size.Y - 4 - area.H;
		}

		if (popup.Beside)
		{
			area.X = popup.Anchor.Right() + area.W <= size.X - 4 ? popup.Anchor.Right() : popup.Anchor.X - area.W;
			area.Y = std::clamp(popup.Anchor.Y - 4, 4.0f, std::max(4.0f, size.Y - 4 - area.H));
		}

		area.X = std::clamp(area.X, 4.0f, std::max(4.0f, size.X - area.W - 4));
		popup.Area = area;
		const std::size_t index = static_cast<std::size_t>(found - popups.begin());
		openPopups.push_back(index);
		layerStack.push_back(layer);
		layer = std::min(PopupLayer + static_cast<int>(index), TopLayer - 1);
		clips.push_back({ 0, 0, size.X, size.Y });
		Shadow(area, Style::Radius);
		Box(area, Style::Popup, Style::BorderStrong, Style::Radius + 1);
		return area.Inset(4);
	}

	void Gui::EndPopup()
	{
		clips.pop_back();
		layer = layerStack.back();
		layerStack.pop_back();
		openPopups.pop_back();
	}

	void Gui::ClosePopup()
	{
		if (!openPopups.empty())
		{
			popups.resize(std::min(popups.size(), openPopups.back()));
		}
	}

	void Gui::ClosePopups()
	{
		std::erase_if(popups,
			[](const Popup& popup)
			{
				return !popup.Dialog;
			});
	}

	void Gui::Menu(std::string_view name, std::span<const MenuItem> items)
	{
		if (const auto chosen = DrawMenu(name, items))
		{
			ClosePopups();
			chosen();
		}
	}

	std::function<void()> Gui::DrawMenu(std::string_view name, std::span<const MenuItem> items)
	{
		if (!IsPopupOpen(name))
		{
			return {};
		}

		float width = 120.0f;
		float height = 8.0f;
		bool symbols = false;

		for (const MenuItem& item : items)
		{
			const float keys = !item.Items.empty() ? 16.0f : item.Keys.empty() ? 0.0f : MeasureText(item.Keys) + 28.0f;
			width = std::max(width, MeasureText(item.Label) + keys + 48.0f);
			height += item.Label.empty() ? 7.0f : 22.0f;
			symbols = symbols || item.Checked || item.Symbol != Icon::None;
		}

		const auto popup = BeginPopup(name, width + 8, height);

		if (!popup)
		{
			return {};
		}

		// A menu beside this one takes the pointer, but the rows of this one still open others.
		const std::size_t own = openPopups.back();
		const bool onAbove = std::any_of(popups.begin() + static_cast<std::ptrdiff_t>(own) + 1, popups.end(), [this](const Popup& above) { return above.Area.Contains(mouse); });

		PushId(name);
		const float total = height - 8.0f;
		const WidgetId scope = ids.back();
		Rect area = BeginScroll("Items", *popup, total);
		std::function<void()> chosen;

		for (const MenuItem& item : items)
		{
			if (item.Label.empty())
			{
				const Rect line = area.CutTop(7);
				Fill({ line.X + 4, line.Y + 3, line.W - 8, 1 }, Style::Border);
				continue;
			}

			Rect row = area.CutTop(22);
			const Interaction it = item.Enabled ? Interact(item.Label, row) : Interaction{};

			const bool under = item.Enabled && !onAbove && row.Contains(mouse) && clips.back().Contains(mouse);
			const WidgetId below = HashText(item.Label, scope);
			const bool open = !item.Items.empty() && std::any_of(popups.begin(), popups.end(), [below](const Popup& each) { return each.Id == below; });

			if (under && menuItem != below)
			{
				menuItem = below;
				menuItemSince = time;
			}

			if (under && !open && (it.Clicked || time - menuItemSince > 0.18) && (!item.Items.empty() || popups.size() > own + 1))
			{
				popups.resize(own + 1);

				if (!item.Items.empty())
				{
					popups.push_back({ .Id = below, .Anchor = { popup->X - 4, row.Y, popup->W + 8, row.H }, .Area = row, .Beside = true });
				}
			}

			if (it.Hovered || open)
			{
				Fill(row, Style::Accent, 2.0f);
			}

			row = row.Inset(6, 0);
			const Color color = !item.Enabled ? Style::TextFaint : it.Hovered || open ? Style::TextStrong : Style::Text;

			if (!item.Items.empty())
			{
				DrawIcon(Icon::ChevronRight, row.CutRight(14), color, 14.0f);
			}

			if (symbols)
			{
				const Color tint = item.Tint.A > 0.0f ? item.Tint : Style::AccentBright;
				DrawIcon(item.Checked ? Icon::Check : item.Symbol, row.CutLeft(16), item.Enabled ? (it.Hovered || open ? Style::TextStrong : tint) : Style::TextFaint, 14.0f);
				row.CutLeft(6);
			}

			Text(item.Keys, row, it.Hovered ? Style::TextStrong : Style::TextDim, Align::Right);
			Text(item.Label, row, color);

			if (it.Clicked && item.Items.empty())
			{
				chosen = item.Action;
				ClosePopup();
			}
		}

		EndScroll(total);

		for (const MenuItem& item : items)
		{
			if (!item.Items.empty() && !chosen)
			{
				chosen = DrawMenu(item.Label, item.Items);
			}
		}

		PopId();
		EndPopup();
		return chosen;
	}

	std::optional<Rect> Gui::BeginDialog(std::string_view name, float width, float height, std::string_view title)
	{
		const WidgetId id = MakeId(name);
		auto found = std::find_if(popups.begin(), popups.end(),
			[id](const Popup& popup)
			{
				return popup.Id == id;
			});

		if (found == popups.end())
		{
			popups.push_back({ .Id = id, .Dialog = true });
			found = popups.end() - 1;
		}

		found->Drawn = true;
		const Rect area = Rect{ 0, 0, size.X, size.Y }.Center(std::min(width, size.X - 20), std::min(height, size.Y - 20));
		found->Area = area;
		const std::size_t index = static_cast<std::size_t>(found - popups.begin());
		openPopups.push_back(index);
		layerStack.push_back(layer);
		layer = std::min(PopupLayer + static_cast<int>(index), TopLayer - 1);
		clips.push_back({ 0, 0, size.X, size.Y });
		Fill({ 0, 0, size.X, size.Y }, Hex(0x000000, 0.6f));
		Shadow(area, 5);
		Box(area, Style::Popup, Style::BorderStrong, 5.0f);
		Rect inner = area.Inset(18, 14);
		Fill({ area.X + 1, area.Y + 1, area.W - 2, 2 }, Style::Accent, 1.0f);
		Text(title, inner.CutTop(24), Style::TextStrong, Align::Left, 14.0f, Font::Bold);
		inner.CutTop(8);
		PushId(name);
		return inner;
	}

	void Gui::EndDialog()
	{
		PopId();
		EndPopup();
	}

	// --- Drag and drop, tooltips ----------------------------------------------------

	int Gui::DropTarget(const Rect& rect, std::string_view type)
	{
		if (!drag || drag->Type != type || !IsHovered(rect))
		{
			return 0;
		}

		if (dropped)
		{
			dropped = false; // One target takes it.
			return 2;
		}

		return 1;
	}

	void Gui::Tooltip(const Rect& rect, std::string_view text)
	{
		if (text.empty() || drag || !IsHovered(rect))
		{
			return;
		}

		if (tooltip != text || tooltipFor.X != rect.X || tooltipFor.Y != rect.Y)
		{
			tooltip = std::string(text);
			tooltipSince = time;
		}

		tooltipFor = rect;
		tooltipSeen = true;
	}

} // namespace SwimEditor
