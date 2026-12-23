#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace Engine
{

	// Shader transitions between two pictures and the placement of each on screen (position,
	// scale, rotation, crop, opacity over black), on the display-referred frame after tone
	// mapping. One pass: the transition program (Transition<Name>, from
	// Shaders/Slang/Transitions/<Name>.slang) reads both pictures at once and writes the frame.
	//
	// The renderer draws one scene per frame, so the second picture comes from a hold slot or
	// from the host:
	//   - Live: this frame's picture (what the scene rendered).
	//   - Held0 / Held1: a picture kept from an earlier frame. Settings.Capture copies this
	//     frame's live picture into a slot before the transition runs (capture every frame
	//     while the outgoing picture is live and the slot holds its last frame at the cut).
	//   - External: a texture the host rendered (another view, an offscreen render), read as
	//     display-referred RGBA8 like the frame, in ShaderRead state; any size.
	// A slot that holds nothing reads as the live picture.
	//
	// Depth transitions (Transitions/DepthWipe.slang) also declare FromDepth: the From
	// picture's view distance in metres. The live picture's comes from the frame's depth, a
	// hold slot's was captured with it (only while Settings.Program is a depth transition, so set
	// it before the capture), and an External picture's is Picture::Depth.
	//
	// Off (nothing recorded) while Settings.Program is empty and From is the live picture
	// placed as it is.
	class ScreenTransition final : public RenderFeature
	{

	  public:
		enum class Source : std::uint8_t
		{
			Live,
			Held0,
			Held1,
			External,
		};

		// Where a picture sits: positions are fractions of the frame from its centre (+x right,
		// +y down); the anchor is the point of the picture that sits at the position and that
		// scale and rotation turn about; crops are fractions of each side.
		struct Placement
		{
			float X = 0.0f;
			float Y = 0.0f;
			float Scale = 1.0f;
			float ScaleX = 1.0f; // Times Scale.
			float ScaleY = 1.0f;
			float Rotation = 0.0f; // Degrees, clockwise.
			float AnchorX = 0.5f;
			float AnchorY = 0.5f;
			float Opacity = 1.0f;
			float CropLeft = 0.0f;
			float CropTop = 0.0f;
			float CropRight = 0.0f;
			float CropBottom = 0.0f;

			bool IsIdentity() const { return *this == Placement{}; }

			bool operator==(const Placement&) const = default;
		};

		struct Picture
		{
			Source From = Source::Live;
			Placement Place;
			Swim::Rhi::Texture* Texture = nullptr; // Source::External.
			// Source::External, for transitions that read the outgoing picture's depth: view
			// distance in metres (R32Float, ShaderRead, any size). Without it everything is far.
			Swim::Rhi::Texture* Depth = nullptr;
		};

		struct SettingsData
		{
			// The runtime program ("TransitionCrossDissolve"...); empty: no transition, From only.
			std::string Program;
			float Progress = 0.0f;		 // 0..1 as the transition shows it (eased).
			float LinearProgress = 0.0f; // 0..1 in time.
			float Seconds = 0.0f;		 // Since the transition began (animated noise).
			std::array<float, 16> Params{};
			Picture From;
			Picture To;
			int Capture = -1; // 0 or 1: copy this frame's live picture into that hold slot first.
		};

		SettingsData Settings;

		// AfterUi: the pictures are the whole screen, menus and all.
		RenderFeatureStage Stage = RenderFeatureStage::AfterPostProcess;

		std::string_view GetName() const override { return "Screen transition"; }

		RenderFeatureStage GetStage() const override { return Stage; }

		int GetOrder() const override { return 1000; } // After the other display-referred features.

		void Record(RenderFeatureContext& context) override;

		// Whether Record changes the frame (a capture alone records only the copy).
		bool Active() const;

		// Whether a hold slot has a picture of the current frame size.
		bool IsHeld(int slot) const;

		// Forgets the held pictures (their memory stays until the size changes).
		void ClearHeld() { held = { false, false }; }

		// The shader's mapping of a placement for a width x height frame: screen uv -> picture
		// uv is (m[0] u + m[1] v + m[4], m[2] u + m[3] v + m[5]); m[6] opacity, m[7] the smaller scale (screen pixels per picture pixel);
		// m[8..11] the kept rectangle (min u, min v, max u, max v).
		static std::array<float, 12> PlacementConstants(const Placement& place, float width, float height);

	  private:
		std::array<std::unique_ptr<Swim::Rhi::Texture>, 2> slots;
		std::array<bool, 2> held{ false, false };
		std::array<bool, 2> written{ false, false };
		std::array<std::unique_ptr<Swim::Rhi::Texture>, 2> depthSlots; // View distance (R32Float) of each held picture.
		std::array<bool, 2> depthWritten{ false, false };
		std::uint32_t slotWidth = 0;
		std::uint32_t slotHeight = 0;
	};

} // namespace Engine
