#pragma once

#include "Engine/Systems/UI/UiDocument.h"
#include "Sim/Teams.h"
#include "Ui/StrikersArt.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Swim::Text
{
	class FontCollection;
} // namespace Swim::Text

namespace Engine
{
	class Scene;
	class UiRuntime;
	struct RenderServices;
} // namespace Engine

// What every screen of Super Strikers is made with: its colours, its type and a document that
// knows both. Sizes are pixels of a screen 1080 high.
namespace SuperStrikers::Kit
{

	using Node = Swim::UI::UiNodeId;
	using Style = Swim::UI::UiStyle; // Not a team's: that one is SuperStrikers::Style.

	inline constexpr std::uint32_t Ink = 0x131115;	 // The night behind everything.
	inline constexpr std::uint32_t Tar = 0x221e25;	 // A panel on it.
	inline constexpr std::uint32_t Paper = 0xf5eddc;
	inline constexpr std::uint32_t Chalk = 0xb9b0a4; // Quiet text.
	inline constexpr std::uint32_t Dust = 0x7d756d;	 // Quieter.
	inline constexpr std::uint32_t Lime = 0xd2ff36;	 // What is picked, what is ready.
	inline constexpr std::uint32_t Red = 0xff3d3a;
	inline constexpr std::uint32_t Amber = 0xffb81f;
	inline constexpr std::uint32_t Sky = 0x37c3ff;

	enum class Face : std::uint8_t
	{
		Display, // Shouted: titles, scores, callouts.
		Label,	 // Menus and gauges.
		Small,	 // Everything to be read.
	};

	struct Fonts
	{
		using Collection = std::shared_ptr<const Swim::Text::FontCollection>;
		Collection Display;
		Collection Label;
		Collection Small;

		const Collection& Of(Face face) const { return face == Face::Display ? Display : face == Face::Label ? Label : Small; }
	};

	const Fonts& GetFonts(const Engine::UiRuntime& ui);

	std::uint32_t Hex(const glm::vec3& srgb);
	std::uint32_t Mix(std::uint32_t a, std::uint32_t b, float t);
	float Brightness(std::uint32_t colour); // 0..1, as seen.

	// A side's colour as it reads on the dark screens, and as it reads on top of that.
	std::uint32_t TeamColour(int team);
	std::uint32_t OnColour(std::uint32_t colour);

	// Both sides of a match: the away side gives way where the two would look the same.
	std::array<std::uint32_t, 2> MatchColours(int home, int away);

	// A crest's shield and the mascot on it.
	std::array<std::uint32_t, 2> CrestColours(int team);

	std::string Upper(std::string text);
	std::string Number(float value, int decimals = 0);
	std::string Minute(float minute); // "67'", "90+2'".

	// Absolute styles: pinned at a share of the parent; or from its top left.
	Style Pin(float anchorX, float anchorY, float pivotX, float pivotY, float x, float y);
	Style At(float x, float y, float width = 0.0f, float height = 0.0f);
	Style Fill();
	Style RowOf(float gap);

	// Menu ticks and presses: "move", "select", "back", "go", "error".
	void PlayUi(Engine::Scene& scene, const char* name);

	// What code draws on a page made of a prefab: keys to press, which look like what is bound, dots
	// on a map, confetti.
	class Sheet
	{

	  public:

		void Use(Engine::UiRuntime& ui, std::shared_ptr<Swim::UI::UiDocument> page);

		void Reset();

		explicit operator bool() const { return document != nullptr; }

		Swim::UI::UiDocument& Doc() { return *document; }

		// Once a frame: hangs up the art as soon as it is there.
		void Update();

		Node Box(Node parent, const Style& style);

		// In the face of the small print, upright.
		Node Text(Node parent, const std::string& text, float size, std::uint32_t colour, bool shadow = false);

		Node Icon(Node parent, Art::Icon icon, float size, std::uint32_t colour, const Style& style = {});

		// Each does nothing when it is so already.
		void SetVisible(Node node, bool visible);
		void SetAnchor(Node node, float x, float y); // Where it is pinned.

		void Remove(Node& node);

	  private:

		struct Hung
		{
			Art::Icon What;
			std::uint32_t Colour = 0;
			bool Up = false; // Its texture was there when it was set.
		};

		void Hang(Node node, Hung art);
		void Prune();

		std::shared_ptr<Swim::UI::UiDocument> document;
		const Fonts* fonts = nullptr;
		std::unordered_map<std::uint64_t, Hung> art;
		std::size_t pruneAt = 512;
		bool allUp = true;

	};

} // namespace SuperStrikers::Kit
