#pragma once

#include "Engine/Systems/Renderer/Features/ScreenTransition.h"
#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"
#include "Engine/Systems/Text/GlyphAtlas.h"
#include "Engine/Systems/Text/TextMesh.h"

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{

	// Titles over the finished frame: text with a fill, an outer stroke and a soft drop
	// shadow, each layer placed on screen like a picture (ScreenTransition::Placement:
	// position, scale, rotation about an anchor, opacity). Glyphs are multi-channel distance
	// fields in an atlas of the feature's own with a wide distance range, so strokes and
	// shadows up to about a tenth of the font size stay exact at any scale.
	// Programs: TitleLayers, TitleLayersCopy, TitleLayersAtlas.
	class TitleLayers final : public RenderFeature
	{

	  public:
		struct Shadow
		{
			float Opacity = 0.0f;	// 0: none.
			float Distance = 0.06f; // Em.
			float Angle = 135.0f;	// Where it falls: degrees clockwise from up (135: down and right).
			float Softness = 0.04f; // Em (up to about 0.1).
			std::array<float, 3> Color{ 0.0f, 0.0f, 0.0f };
		};

		struct Layer
		{
			std::string Text; // UTF-8; '\n' breaks lines.
			// A font file (TTF/OTF); empty: the default font. Loaded once per path.
			std::filesystem::path Font;
			float Size = 0.08f;								// Em size as a fraction of the frame height.
			std::array<float, 3> Color{ 1.0f, 1.0f, 1.0f }; // Linear.
			float Tracking = 0.0f;
			float LineSpacing = 1.2f;
			Swim::Text::TitleAlign Align = Swim::Text::TitleAlign::Center;
			float Stroke = 0.0f; // Outer stroke width in em (up to about 0.1); 0: none.
			std::array<float, 3> StrokeColor{ 0.0f, 0.0f, 0.0f };
			Shadow DropShadow;
			// X, Y: the text's anchor point on screen (fractions of the frame from its centre);
			// AnchorX/Y: that point as a fraction of the text's bounds (0.5, 0.5: its centre).
			// Scale, ScaleX/Y, Rotation and Opacity as for pictures; crops are ignored.
			ScreenTransition::Placement Place;
		};

		std::vector<Layer> Layers; // Bottom to top.

		TitleLayers();

		~TitleLayers() override;

		std::string_view GetName() const override { return "Title layers"; }

		RenderFeatureStage GetStage() const override { return RenderFeatureStage::AfterPostProcess; }

		int GetOrder() const override { return 1100; } // Over transitions.

		void Record(RenderFeatureContext& context) override;

		// The font for layers without one.
		void SetDefaultFont(std::shared_ptr<const Swim::Text::FontFace> face) { defaultFont = std::move(face); }

		// A font file, loaded once (null when it cannot be read).
		std::shared_ptr<const Swim::Text::FontFace> LoadFont(const std::filesystem::path& path);

		const Swim::Text::GlyphAtlas& GetAtlas() const { return *atlas; }

		static constexpr std::uint32_t AtlasSize = 2048;
		static constexpr float AtlasEmSize = 64.0f;
		static constexpr float AtlasRange = 16.0f;

	  private:
		std::shared_ptr<const Swim::Text::FontFace> defaultFont;
		std::map<std::filesystem::path, std::shared_ptr<const Swim::Text::FontFace>> fonts;
		std::unique_ptr<Swim::Text::GlyphAtlas> atlas;
		std::unique_ptr<Swim::Rhi::Texture> atlasTexture;
		std::uint64_t uploadedRevision = 0;
		bool atlasWritten = false;
	};

} // namespace Engine
