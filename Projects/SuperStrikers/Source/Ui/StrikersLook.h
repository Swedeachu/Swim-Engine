#pragma once

#include "Engine/Systems/UI/UiDocument.h"
#include "Ui/StrikersArt.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>

namespace Engine
{
	class TypeRegistry;
	class UiPage;
	class UiView;
} // namespace Engine

// What the prefabs in Assets/Ui are drawn with, and what the code puts on them.
namespace SuperStrikers
{

	// The fonts "Strikers Display", "Label" and "Small". For the editor as well as the game.
	void RegisterStrikersLook(Engine::TypeRegistry& types);

	// A colour of the Kit for a UiView, which takes linear ones.
	glm::vec4 Rgb(std::uint32_t colour, float alpha = 1.0f);

	// Other art or another colour on an element. False while the art is not there: ask again.
	bool Paint(Engine::UiView& view, std::string_view name, Art::Piece piece, std::uint32_t colour, float alpha = 1.0f);
	bool Paint(Engine::UiView& view, std::string_view name, Art::Icon icon, std::uint32_t colour, float alpha = 1.0f);

	// A side's crest: an element with a "Mascot" in it.
	bool PaintCrest(Engine::UiView& view, std::string_view name, int team);

	// The same for what is said every frame: does nothing while it is so already. For the elements of
	// one prefab each, not of its rows.
	class Painter
	{

	  public:

		void Set(Engine::UiView& view, const std::string& name, std::variant<Art::Piece, Art::Icon> what, std::uint32_t colour, float alpha = 1.0f);

		void Crest(Engine::UiView& view, const std::string& name, int team);

	  private:

		struct Hung
		{
			std::variant<Art::Piece, Art::Icon> What;
			std::uint32_t Colour = 0;
			float Alpha = -1.0f;

			bool operator==(const Hung&) const = default;
		};

		std::unordered_map<std::string, Hung> hung;

	};

	// How large an element is (none named: the page), in the prefab's units. Nought before its first layout.
	glm::vec2 SizeOf(Engine::UiPage& page, std::string_view name = {});

	// An element there, wherever the prefab shows it while it is edited.
	void PutAt(Engine::UiView& view, std::string_view name, const glm::vec2& at);

	// How far down a list is: its "Rail" shows, and the "Thumb" on it takes `share` of it from `from` on.
	void SetRail(Engine::UiPage& page, const std::string& list, float from, float share);

	// The mouse on an element (TakesPointer in the prefab). Again whenever the element was made anew.
	void Listen(Engine::UiPage& page, Swim::UI::UiNodeId node, Swim::UI::UiEventKind kind, std::function<void(const Swim::UI::UiEvent&)> heard);

	// How many rows of the pattern `row` have room in the element `list`: many if it has no height.
	std::size_t RoomFor(const Engine::UiView& view, const std::string& list, const std::string& row);

	// Keeps a page inside the picture: shares of the window left free on both sides.
	void SetInset(Engine::UiPage& page, const glm::vec2& bars);

} // namespace SuperStrikers
