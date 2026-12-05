#pragma once

#include "Engine/Systems/Renderer/Features/ScreenTransition.h"
#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{

	// Still images over (or under) the finished frame: logos, stills, overlays. Each layer is an
	// image file placed on screen like a picture (ScreenTransition::Placement; scale 1 = the
	// image fitted inside the frame), faded by its opacity and mixed with what is below it in
	// linear light (Normal, Add, Multiply, Screen; straight alpha).
	//
	// Under layers sit beneath the scene as ScreenTransition placed it (Scene): they show only
	// where the placed scene does not cover the frame (a scaled-down or cropped picture), and
	// always mix Normal. Over layers sit on top, bottom to top, before the titles.
	//
	// Images come from DecodeImage (RGBA8, sRGB encoded, straight alpha, row-major from the
	// top), are decoded on the first frame they show (and again when the file changes) and are
	// kept on the GPU until unused for EvictFrames frames.
	// Programs: PictureLayers, PictureLayersCopy, PictureLayersClear, PictureLayersUnder, PictureLayersUpload.
	class PictureLayers final : public RenderFeature
	{

	  public:
		enum class Blend : std::uint8_t
		{
			Normal,
			Add,
			Multiply,
			Screen,
		};

		struct Layer
		{
			std::filesystem::path Image;
			ScreenTransition::Placement Place;
			Blend Mix = Blend::Normal;
			bool Under = false; // Beneath the placed scene.
		};

		using Decoder = std::function<bool(
			const std::filesystem::path& path, std::vector<std::uint8_t>& rgba, std::uint32_t& width, std::uint32_t& height)>;

		std::vector<Layer> Layers; // Bottom to top.
		// Where the scene sits (the placement ScreenTransition drew it with): what Under layers
		// show around.
		ScreenTransition::Placement Scene;

		explicit PictureLayers(Decoder decode);

		~PictureLayers() override;

		std::string_view GetName() const override { return "Picture layers"; }

		RenderFeatureStage GetStage() const override { return RenderFeatureStage::AfterPostProcess; }

		int GetOrder() const override { return 1050; } // Over the placed scene, under the titles.

		void Record(RenderFeatureContext& context) override;

		// Images larger than this on either side are skipped.
		static constexpr std::uint32_t MaxImageSize = 16384;
		static constexpr std::uint64_t EvictFrames = 600;

		// The image's size once decoded (0 x 0 before it showed, or when it cannot be read).
		std::pair<std::uint32_t, std::uint32_t> GetImageSize(const std::filesystem::path& path) const;

	  private:
		struct Image
		{
			std::unique_ptr<Swim::Rhi::Texture> Texture;
			std::vector<std::uint8_t> Pending; // Decoded RGBA waiting for its upload.
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::filesystem::file_time_type Time{};
			std::uint64_t LastUsed = 0;
			bool Written = false;
			bool Failed = false;
		};

		Image* Load(const std::filesystem::path& path, Swim::Rhi::Device& device);

		Decoder decode;
		std::map<std::filesystem::path, Image> images;
		std::uint64_t frame = 0;
	};

} // namespace Engine
