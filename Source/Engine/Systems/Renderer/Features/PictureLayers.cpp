#include "Engine/Systems/Renderer/Features/PictureLayers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>

namespace Engine
{

	namespace
	{

		struct PictureConstants
		{
			std::uint32_t Size[4]; // xy: frame size; z: blend.
			float Matrix[4];	   // Screen uv -> picture uv (row-major 2x2).
			float Offset[4];	   // xy: offset; z: opacity.
			float Crop[4];		   // The kept rectangle (min uv, max uv).
			float Pixels[4];	   // xy: screen pixels per picture uv (edge softening).
		};

		static_assert(sizeof(PictureConstants) == 80);

		struct SizeConstants
		{
			std::uint32_t Size[4];
		};

		float Finite(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		// The placement's constants for a picture of the given aspect: scale 1 fits it inside the frame.
		PictureConstants Constants(
			const ScreenTransition::Placement& place, float width, float height, float aspect, PictureLayers::Blend blend)
		{
			ScreenTransition::Placement fitted = place;
			const float frameAspect = width / height;
			const float fitX = aspect >= frameAspect ? 1.0f : aspect / frameAspect;
			const float fitY = aspect >= frameAspect ? frameAspect / aspect : 1.0f;
			fitted.ScaleX = Finite(place.ScaleX, 1.0f) * fitX;
			fitted.ScaleY = Finite(place.ScaleY, 1.0f) * fitY;
			const auto m = ScreenTransition::PlacementConstants(fitted, width, height);
			const float scale = Finite(place.Scale, 1.0f);
			PictureConstants k{};
			k.Size[0] = static_cast<std::uint32_t>(width);
			k.Size[1] = static_cast<std::uint32_t>(height);
			k.Size[2] = static_cast<std::uint32_t>(blend);
			std::memcpy(k.Matrix, m.data(), sizeof(k.Matrix));
			k.Offset[0] = m[4];
			k.Offset[1] = m[5];
			k.Offset[2] = m[6];
			std::memcpy(k.Crop, m.data() + 8, sizeof(k.Crop));
			k.Pixels[0] = std::abs(width * scale * fitted.ScaleX);
			k.Pixels[1] = std::abs(height * scale * fitted.ScaleY);
			return k;
		}

	} // namespace

	PictureLayers::PictureLayers(Decoder decodeValue) : decode(std::move(decodeValue))
	{
	}

	PictureLayers::~PictureLayers() = default;

	std::pair<std::uint32_t, std::uint32_t> PictureLayers::GetImageSize(const std::filesystem::path& path) const
	{
		const auto found = images.find(path);
		return found == images.end() || found->second.Failed ? std::pair<std::uint32_t, std::uint32_t>{ 0, 0 }
															 : std::pair{ found->second.Width, found->second.Height };
	}

	PictureLayers::Image* PictureLayers::Load(const std::filesystem::path& path, Swim::Rhi::Device& device)
	{
		std::error_code error;
		const auto time = std::filesystem::last_write_time(path, error);
		auto& image = images[path];
		image.LastUsed = frame;

		if ((image.Texture || image.Failed) && image.Time == time)
		{
			return image.Failed ? nullptr : &image;
		}

		image = {};
		image.Time = time;
		image.LastUsed = frame;
		std::vector<std::uint8_t> rgba;
		std::uint32_t width = 0;
		std::uint32_t height = 0;

		if (!decode || !decode(path, rgba, width, height) || width == 0 || height == 0 || width > MaxImageSize || height > MaxImageSize ||
			rgba.size() < std::size_t(width) * height * 4)
		{
			image.Failed = true;
			return nullptr;
		}

		Swim::Rhi::TextureDesc desc;
		desc.PixelFormat = Swim::Rhi::Format::RGBA8Unorm;
		desc.Usage = Swim::Rhi::TextureUsage::Sampled | Swim::Rhi::TextureUsage::Storage;
		desc.Extent = { width, height, 1 };
		desc.DebugName = "Picture layer";
		image.Texture = device.CreateTexture(desc);

		if (!image.Texture)
		{
			image.Failed = true;
			return nullptr;
		}

		rgba.resize(std::size_t(width) * height * 4);
		image.Pending = std::move(rgba);
		image.Width = width;
		image.Height = height;
		return &image;
	}

	void PictureLayers::Record(RenderFeatureContext& context)
	{
		++frame;
		std::erase_if(images,
			[&](const auto& entry)
			{
				return frame - entry.second.LastUsed > EvictFrames;
			});

		const auto& view = context.View();
		auto* device = context.Device();

		if (Layers.empty() || view.Width == 0 || view.Height == 0 || !device)
		{
			return;
		}

		auto& graph = context.Graph();
		const float width = float(view.Width);
		const float height = float(view.Height);
		std::map<const Image*, Swim::Render::GraphTexture> imported;

		// Each image is imported once per frame (uploaded the first time).
		const auto texture = [&](const std::filesystem::path& path) -> std::optional<std::pair<const Image*, Swim::Render::GraphTexture>>
		{
			Image* image = path.empty() ? nullptr : Load(path, *device);

			if (!image)
			{
				return std::nullopt;
			}

			if (const auto found = imported.find(image); found != imported.end())
			{
				return std::pair{ static_cast<const Image*>(image), found->second };
			}

			const auto handle = graph.ImportTexture(
				*image->Texture, image->Written ? Swim::Rhi::ResourceState::ShaderRead : Swim::Rhi::ResourceState::Undefined);
			graph.Export(handle, Swim::Rhi::ResourceState::ShaderRead);

			if (!image->Written)
			{
				const auto upload = graph.CreateUpload(
					std::as_bytes(std::span(image->Pending)), "Picture layer texels", Swim::Rhi::BufferUsage::Storage, 16, 4);
				SizeConstants size{ { image->Width, image->Height, 0, 0 } };
				context.Compute("PictureLayersUpload")
					.Buffer("Texels", upload)
					.Storage("Image", handle)
					.Constants(size)
					.Dispatch(image->Width, image->Height);
				image->Written = true;
				image->Pending = {};
				// Not submitted: decode it again next frame.
				graph.OnAbandoned(
					[this, path]
					{
						if (const auto found = images.find(path); found != images.end())
						{
							found->second = {};
						}
					});
			}

			imported.emplace(image, handle);
			return std::pair{ static_cast<const Image*>(image), handle };
		};

		std::optional<Swim::Render::GraphTexture> under;
		std::optional<Swim::Render::GraphTexture> output;
		SizeConstants size{ { view.Width, view.Height, 0, 0 } };

		for (const bool beneath : { true, false })
		{
			for (const Layer& layer : Layers)
			{
				const float opacity = std::clamp(Finite(layer.Place.Opacity, 1.0f), 0.0f, 1.0f);

				if (layer.Under != beneath || opacity <= 0.0f)
				{
					continue;
				}

				const auto found = texture(layer.Image);

				if (!found)
				{
					continue;
				}

				const auto [image, handle] = *found;
				auto& target = beneath ? under : output;

				if (!target)
				{
					// Under layers build their own picture over black; over layers draw on the frame.
					target = beneath ? context.CreateTexture(Swim::Rhi::Format::RGBA8Unorm, view.Width, view.Height, "Pictures under")
									 : context.CreateColorTarget("Pictures");
					if (beneath)
					{
						context.Compute("PictureLayersClear").Storage("Output", *target).Constants(size).Dispatch(view.Width, view.Height);
					}
					else
					{
						context.Compute("PictureLayersCopy")
							.Texture("Color", context.Color())
							.Storage("Output", *target)
							.Constants(size)
							.Dispatch(view.Width, view.Height);
					}
				}

				const auto k =
					Constants(layer.Place, width, height, float(image->Width) / float(image->Height), beneath ? Blend::Normal : layer.Mix);
				context.Compute("PictureLayers")
					.Texture("Picture", handle)
					.Sampler("LinearClamp")
					.ReadWriteStorage("Output", *target)
					.Constants(k)
					.Dispatch(view.Width, view.Height);
			}

			// The scene over what lies beneath it.
			if (beneath && under)
			{
				output = context.CreateColorTarget("Pictures");
				const auto k = Constants(Scene, width, height, width / height, Blend::Normal);
				context.Compute("PictureLayersUnder")
					.Texture("Color", context.Color())
					.Texture("Under", *under)
					.Storage("Output", *output)
					.Constants(k)
					.Dispatch(view.Width, view.Height);
			}
		}

		if (output)
		{
			context.SetColor(*output);
		}
	}

} // namespace Engine
