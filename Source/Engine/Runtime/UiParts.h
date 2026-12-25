#pragma once

#include "Engine/Components/UiElements.h"

#include <entt/entt.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	class Scene;
	class SceneDocument;

	// One element of an interface as data, from a file or from a live scene.
	struct UiPart
	{
		std::uint64_t Id = 0;
		std::uint64_t Parent = 0; // 0: the canvas itself.
		std::string Name;
		UiElement Element;
		std::optional<UiLabel> Label;
		std::optional<UiPicture> Picture;
		std::optional<UiButton> Button;
		std::optional<UiLooks> Looks;
		std::optional<UiEnterMotion> Enter;
		std::optional<UiExitMotion> Exit;
		std::optional<UiCueMotion> Cue;
		std::optional<UiLoopMotion> Loop;

		bool operator==(const UiPart&) const = default;
	};

	struct UiParts
	{
		UiScreen Screen;
		std::vector<UiPart> Items; // Parents before what is in them, those beside each other in order.

		const UiPart* Find(std::uint64_t id) const;

		// An element and everything in it, as parts of their own.
		UiParts Take(std::uint64_t id) const;

		bool operator==(const UiParts&) const = default;
	};

	// The canvas at `root` and all in it, but for what is switched off. A root without a UiScreen (a
	// prefab of a button) is an element on a canvas with default settings.
	UiParts ReadUiParts(const SceneDocument& document, const TypeRegistry& types, std::uint64_t root);

	UiParts ReadUiParts(Scene& scene, entt::entity root);

	bool IsUiType(std::string_view type); // The components of UiElements.h.

	void RegisterUiTypes(TypeRegistry& types); // RegisterEngineTypes does.

} // namespace Engine
