#pragma once

#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace SwimEditor
{

	enum class DockSide : std::uint8_t
	{
		Center, // As another tab.
		Left,
		Right,
		Top,
		Bottom,
	};

	// A place for panels: either split in two, or a stack of tabs.
	struct DockNode
	{
		std::unique_ptr<DockNode> First; // Both or neither.
		std::unique_ptr<DockNode> Second;
		bool Stacked = false; // Split: First above Second instead of left of it.
		float Share = 0.5f;	  // Split: of First.
		std::vector<std::string> Tabs;
		std::string Active;

		bool IsSplit() const { return First != nullptr; }
	};

	struct DockFloat
	{
		float X = 0.0f;
		float Y = 0.0f;
		float W = 360.0f;
		float H = 320.0f;
		DockNode Node; // Always tabs.
	};

	// Which panels are open and where: what dragging tabs and splitters changes, and what is
	// saved. It knows names only.
	class DockLayout
	{

	  public:

		DockLayout();

		static DockLayout MakeDefault();

		DockNode& GetRoot() { return *root; }

		std::vector<std::unique_ptr<DockFloat>>& GetFloats() { return floats; }

		bool IsOpen(std::string_view panel) const { return FindNode(panel) != nullptr; }

		// The stack a panel is in, or null.
		DockNode* FindNode(std::string_view panel) const;

		void Close(std::string_view panel);

		// Next to, or as a tab of, the stack that holds `target`. The panel leaves where it was.
		// False when there is no such target or it would be moved next to itself alone.
		bool Dock(std::string_view panel, std::string_view target, DockSide side, int tabIndex = -1);

		// At an edge of the whole window.
		void DockRoot(std::string_view panel, DockSide side);

		void Float(std::string_view panel, float x, float y, float w, float h);

		// Brings it to the front, opening it next to its usual neighbours when it is closed.
		void Show(std::string_view panel);

		Swim::Tooling::Json ToJson() const;

		// Unknown panels are left out; a layout without the scene panel is refused.
		static bool FromJson(const Swim::Tooling::Json& json, const std::vector<std::string>& known, DockLayout& result);

	  private:

		std::unique_ptr<DockNode> root;
		std::vector<std::unique_ptr<DockFloat>> floats;

	};

} // namespace SwimEditor
