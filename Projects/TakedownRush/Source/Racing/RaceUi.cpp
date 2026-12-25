#include "Racing/RaceUi.h"

#include "Engine/Systems/UI/UiWidgets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace TakedownRush
{

	using namespace Swim::UI;

	glm::vec4 RaceColor(std::uint32_t hex, float alpha)
	{
		const UiColor color = UiSrgbHex(hex, alpha);
		return { color.R, color.G, color.B, color.A };
	}

	std::string UpperCase(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		return text;
	}

	const Engine::UiPart* FindPart(const Engine::UiView& view, std::string_view name)
	{
		const auto& parts = view.GetParts().Items;
		const auto found = std::find_if(parts.begin(), parts.end(), [name](const Engine::UiPart& part) { return part.Name == name; });
		return found == parts.end() ? nullptr : &*found;
	}

	void FillRows(Engine::UiView& view, std::string_view name, std::size_t count, const std::function<void(Engine::UiView&, std::size_t)>& fill)
	{
		if (!FindPart(view, name))
		{
			return;
		}

		view.Repeat(name, count);

		for (std::size_t i = 0; i < count; ++i)
		{
			fill(view.GetRow(name, i), i);
		}
	}

	void KeepInPicture(Engine::UiPage& page, const glm::vec2& inset)
	{
		UiDocument& document = *page.GetDocument();
		const UiRect all = document.GetBounds(document.GetRoot());
		const float x = all.Width * inset.x;
		const float y = all.Height * inset.y;
		UiStyle style = document.GetStyle(document.GetRoot());

		if (std::abs(style.Padding.Left - x) > 0.01f || std::abs(style.Padding.Top - y) > 0.01f)
		{
			style.Padding = { x, y, x, y };
			document.SetStyle(document.GetRoot(), style);
		}
	}

	UiNodeId AddMapDot(UiDocument& document, UiNodeId map, const glm::vec2& at, float size, const glm::vec4& color, bool round)
	{
		UiStyle style;
		style.Absolute = true;
		style.AnchorMin = style.AnchorMax = { at.x, at.y };
		style.Pivot = { 0.5f, 0.5f };
		style.Width = style.Height = UiLength::Pixels(size);
		style.CornerRadius = round ? size * 0.5f : 0.0f;
		style.Background = { color.r, color.g, color.b, color.a };
		return CreateStyledNode(document, map, style);
	}

	MapFrame::MapFrame(const glm::vec2& lo, const glm::vec2& hi, float border)
		: Extent(std::max({ hi.x - lo.x, hi.y - lo.y, 1.0f })), Border(border)
	{
		Origin = lo - (glm::vec2(Extent) - (hi - lo)) * 0.5f;
	}

	glm::vec2 MapFrame::operator()(const glm::vec3& position) const
	{
		// A side road may leave the frame: it stays on the map's edge.
		return glm::clamp(glm::vec2(Border) + (glm::vec2(position.x, position.z) - Origin) / Extent * (1.0f - 2.0f * Border), 0.0f, 1.0f);
	}

	void RowList::Fill(Engine::UiPage& page, std::size_t count, const std::function<void(Engine::UiView&, std::size_t)>& fill)
	{
		nodes.resize(count);
		FillRows(page.GetView(), "Row", count,
			[&](Engine::UiView& row, std::size_t i)
			{
				if (const UiNodeId node = row.Find(""); node != nodes[i])
				{
					nodes[i] = node;
					page.GetDocument()->On(node, UiEventKind::Enter, [this, i](const UiEvent&) { hovered = static_cast<int>(i); });
					page.GetDocument()->OnClick(node, [this, i] { clicked = static_cast<int>(i); });
				}

				fill(row, i);
			});
	}

	std::string RowList::Pick(Engine::UiView& row, std::initializer_list<std::string_view> kinds, std::string_view kind, bool chosen) const
	{
		for (const std::string_view one : kinds)
		{
			row.SetVisible(one, one == kind && !chosen);
			row.SetVisible(std::string(one) + " chosen", one == kind && chosen);
		}

		return std::string(kind) + (chosen ? " chosen" : "");
	}

	int RowList::TakeHovered() { return std::exchange(hovered, -1); }

	int RowList::TakeClicked() { return std::exchange(clicked, -1); }

} // namespace TakedownRush
