#include "Ui/StrikersLook.h"

#include "Engine/Runtime/UiPage.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Ui/StrikersKit.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace SuperStrikers
{

	namespace
	{

		template <typename T> bool Hang(Engine::UiView& view, std::string_view name, T what, std::uint32_t colour, float alpha)
		{
			const Swim::UI::UiImage image = Art::Get(what, Swim::UI::UiSrgbHex(colour, alpha));

			if (image.Texture == 0)
			{
				return false;
			}

			view.SetImage(name, image);
			return true;
		}

	} // namespace

	void RegisterStrikersLook(Engine::TypeRegistry& types)
	{
		types.Font("Strikers Display", [](const Engine::UiRuntime& ui) { return Kit::GetFonts(ui).Display; });
		types.Font("Strikers Label", [](const Engine::UiRuntime& ui) { return Kit::GetFonts(ui).Label; });
		types.Font("Strikers Small", [](const Engine::UiRuntime& ui) { return Kit::GetFonts(ui).Small; });
	}

	glm::vec4 Rgb(std::uint32_t colour, float alpha)
	{
		const Swim::UI::UiColor linear = Swim::UI::UiSrgbHex(colour, alpha);
		return { linear.R, linear.G, linear.B, linear.A };
	}

	bool Paint(Engine::UiView& view, std::string_view name, Art::Piece piece, std::uint32_t colour, float alpha) { return Hang(view, name, piece, colour, alpha); }

	bool Paint(Engine::UiView& view, std::string_view name, Art::Icon icon, std::uint32_t colour, float alpha) { return Hang(view, name, icon, colour, alpha); }

	bool PaintCrest(Engine::UiView& view, std::string_view name, int team)
	{
		const auto [shield, mark] = Kit::CrestColours(team);
		return Paint(view, name, Art::Icon::Crest, shield) && Paint(view, name.empty() ? std::string("Mascot") : std::string(name) + "/Mascot", Art::Mascot(team), mark);
	}

	void Painter::Set(Engine::UiView& view, const std::string& name, std::variant<Art::Piece, Art::Icon> what, std::uint32_t colour, float alpha)
	{
		const Hung want{ what, colour, alpha };

		if (Hung& have = hung[name]; !(have == want) && std::visit([&](auto one) { return Paint(view, name, one, colour, alpha); }, what))
		{
			have = want;
		}
	}

	void Painter::Crest(Engine::UiView& view, const std::string& name, int team)
	{
		const auto [shield, mark] = Kit::CrestColours(team);
		Set(view, name, Art::Icon::Crest, shield);
		Set(view, name + "/Mascot", Art::Mascot(team), mark);
	}

	glm::vec2 SizeOf(Engine::UiPage& page, std::string_view name)
	{
		const auto node = page->Find(name);

		if (!node)
		{
			return glm::vec2(0.0f);
		}

		const auto bounds = page.GetDocument()->GetBounds(node);
		return glm::vec2(bounds.Width, bounds.Height);
	}

	void PutAt(Engine::UiView& view, std::string_view name, const glm::vec2& at)
	{
		if (const Engine::UiPart* part = view.GetParts().Find(view.GetPart(view.Find(name))))
		{
			view.SetOffset(name, at - part->Element.Offset);
		}
	}

	void SetRail(Engine::UiPage& page, const std::string& list, float from, float share)
	{
		page->SetVisible(list + "/Rail", share < 1.0f);

		if (const auto thumb = page->Find(list + "/Rail/Thumb"))
		{
			auto style = page.GetDocument()->GetStyle(thumb);
			style.AnchorMin.Y = from;
			style.AnchorMax.Y = from + share;
			page.GetDocument()->SetStyle(thumb, style);
		}
	}

	void Listen(Engine::UiPage& page, Swim::UI::UiNodeId node, Swim::UI::UiEventKind kind, std::function<void(const Swim::UI::UiEvent&)> heard)
	{
		if (node)
		{
			page.GetDocument()->On(node, kind, std::move(heard));
		}
	}

	std::size_t RoomFor(const Engine::UiView& view, const std::string& list, const std::string& row)
	{
		const auto part = [&view](const std::string& name, std::uint64_t in) -> const Engine::UiPart*
		{
			for (const Engine::UiPart& one : view.GetParts().Items)
			{
				if (one.Name == name && (in == 0 || one.Parent == in))
				{
					return &one;
				}
			}

			return nullptr;
		};
		const Engine::UiPart* all = part(list, 0);
		const Engine::UiPart* one = all ? part(row, all->Id) : nullptr;

		if (!one || all->Element.HeightFit != Engine::UiFit::Pixels || one->Element.Height <= 0.0f)
		{
			return one ? 100 : 0;
		}

		return static_cast<std::size_t>(std::max(1.0f, (all->Element.Height + all->Element.Gap) / (one->Element.Height + all->Element.Gap)));
	}

	void SetInset(Engine::UiPage& page, const glm::vec2& bars)
	{
		auto& document = *page.GetDocument();
		const auto root = document.GetRoot();
		const auto bounds = document.GetBounds(root);
		const glm::vec2 edge = bars * glm::vec2(bounds.Width, bounds.Height);
		auto style = document.GetStyle(root);

		if (std::abs(style.Padding.Left - edge.x) > 0.5f || std::abs(style.Padding.Top - edge.y) > 0.5f)
		{
			style.Padding = { edge.x, edge.y, edge.x, edge.y };
			document.SetStyle(root, style);
		}
	}

} // namespace SuperStrikers
