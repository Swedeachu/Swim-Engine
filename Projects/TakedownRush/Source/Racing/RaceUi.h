#pragma once

#include "Engine/Runtime/UiPage.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

// What the screens of the race share. How they look is in Assets/Ui.
namespace TakedownRush
{

	namespace RaceColors
	{

		inline constexpr std::uint32_t Yellow = 0xffd21f;
		inline constexpr std::uint32_t Orange = 0xff7a12;
		inline constexpr std::uint32_t White = 0xf4f1ea;
		inline constexpr std::uint32_t Grey = 0xa9a49a;
		inline constexpr std::uint32_t Gold = 0xf2c14e;

	} // namespace RaceColors

	glm::vec4 RaceColor(std::uint32_t hex, float alpha = 1.0f);

	std::string UpperCase(std::string text);

	// The first element of that name; null: somebody took it out.
	const Engine::UiPart* FindPart(const Engine::UiView& view, std::string_view name);

	// Makes `count` of an element (UiView::Repeat) and says what is in each. Nothing if it is not there.
	void FillRows(Engine::UiView& view, std::string_view name, std::size_t count, const std::function<void(Engine::UiView&, std::size_t)>& fill);

	// Keeps a page inside the picture where that is smaller than the window (the aspect ratio option).
	void KeepInPicture(Engine::UiPage& page, const glm::vec2& inset);

	// A dot on a map; at: fractions of the map.
	Swim::UI::UiNodeId AddMapDot(Swim::UI::UiDocument& document, Swim::UI::UiNodeId map, const glm::vec2& at, float size, const glm::vec4& color, bool round = true);

	// Where a place in the world is on a square map that shows all of lo to hi.
	struct MapFrame
	{
		glm::vec2 Origin{ 0.0f };
		float Extent = 1.0f; // Metres across.
		float Border = 0.05f; // Fraction left free on each side.

		MapFrame() = default;

		MapFrame(const glm::vec2& lo, const glm::vec2& hi, float border);

		glm::vec2 operator()(const glm::vec3& position) const;
	};

	// The rows of a list, "Row" in its prefab. In that lies an element for each kind of row, and one
	// more, "<kind> chosen", for how it looks when it is picked.
	class RowList
	{

	  public:

		void Fill(Engine::UiPage& page, std::size_t count, const std::function<void(Engine::UiView&, std::size_t)>& fill);

		// Shows only that kind in the row. The name of its element.
		std::string Pick(Engine::UiView& row, std::initializer_list<std::string_view> kinds, std::string_view kind, bool chosen) const;

		// The row the pointer came onto, or that was clicked, since the last call; -1: none.
		// For what lies on a row and takes the pointer itself: the row under it hears nothing.
		void Hover(std::size_t row) { hovered = static_cast<int>(row); }

		void Click(std::size_t row) { clicked = static_cast<int>(row); }

		int TakeHovered();

		int TakeClicked();

		void Forget() { hovered = clicked = -1; }

	  private:

		std::vector<Swim::UI::UiNodeId> nodes; // Those that are listened to.
		int hovered = -1;
		int clicked = -1;

	};

} // namespace TakedownRush
