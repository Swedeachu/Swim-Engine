#pragma once

#include "Engine/Assets/TextureAsset.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Engine
{
	class MeshLibrary;
	struct RenderServices;
} // namespace Engine

// The boost bar: a tyre and the streak of rubber it has laid, which burns as far as the boost
// goes, orange while there is little and blue once it is full. The fire is a simulated one, baked
// by `SwimCinema boost-fire` (Source/Tools/Cinema/Scenes/BoostFire.cpp).
namespace Game::Racing
{

	struct PreparedPicture
	{
		std::string Name;
		Swim::Assets::TextureAsset Asset;
	};

	// Reads and colours the bakes; any thread. Empty where the files are missing.
	std::vector<PreparedPicture> PrepareBoostMeter(const std::filesystem::path& textures);

	class BoostMeter
	{

	  public:
		static constexpr float Length = 440.0f; // Of a full streak.

		// Under `parent`, as a box of its own.
		void Build(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent);

		void Update(Swim::UI::UiDocument& document, Engine::RenderServices& render, float boost, bool burning, float dt);

		// A flare: just filled up, just won some.
		void Flash() { flash = 1.0f; }

	  private:
		enum Part : std::uint8_t
		{
			Streak,
			Ember,
			EmberBlue,
			Fire, // Two pictures of each colour: the one now and the next, blended.
			FireNext,
			FireBlue,
			FireBlueNext,
			Tyre,
			PartCount
		};

		std::array<Swim::UI::UiNodeId, PartCount> nodes{};
		std::array<std::uint32_t, PartCount> pictures{};
		std::uint32_t sampler = 0;
		float clock = 0.0f;
		float shown = 0.0f;
		float blue = 0.0f;
		float heat = 0.0f;
		float flash = 0.0f;
	};

} // namespace Game::Racing
