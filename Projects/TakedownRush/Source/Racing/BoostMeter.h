#pragma once

#include "Engine/Systems/UI/UiDocument.h"

#include <array>
#include <cstdint>

namespace Engine
{
	class SceneContent;
} // namespace Engine

// The boost bar: a tyre and the streak of rubber it has laid, which burns as far as the boost
// goes, orange while there is little and blue once it is full. The fire is a simulated one
// (Tools/BoostFire). Tyre and streak are pictures in the HUD's prefab; this
// is what burns.
namespace TakedownRush
{

	// What burns, orange and blue (Tools/Bake/Hud.cpp).
	inline constexpr std::array BoostPictures{ "Textures/Hud/BoostEmber.png", "Textures/Hud/BoostEmberBlue.png", "Textures/Hud/BoostFire.png", "Textures/Hud/BoostFireBlue.png" };

	class BoostMeter
	{

	  public:
		// The fire in `streak`, a box over the streak and as large as that.
		void Build(Swim::UI::UiDocument& document, Swim::UI::UiNodeId streak);

		void Update(Swim::UI::UiDocument& document, Engine::SceneContent* content, float boost, bool burning, float dt);

		// A flare: just filled up, just won some.
		void Flash() { flash = 1.0f; }

	  private:
		enum Part : std::uint8_t
		{
			Ember,
			EmberBlue,
			Fire, // Two pictures of each colour: the one now and the next, blended.
			FireNext,
			FireBlue,
			FireBlueNext,
			PartCount
		};

		Swim::UI::UiNodeId area{};
		std::array<Swim::UI::UiNodeId, PartCount> nodes{};
		std::array<std::uint32_t, PartCount> pictures{};
		std::uint32_t sampler = 0;
		float clock = 0.0f;
		float shown = 0.0f;
		float blue = 0.0f;
		float heat = 0.0f;
		float flash = 0.0f;
	};

} // namespace TakedownRush
