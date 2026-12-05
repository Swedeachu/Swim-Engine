#include "Engine/Systems/Video/VideoEncoder.h"

#include "Engine/Systems/Replay/Runtime/TimelineAudio.h"
#include "Engine/Systems/Tooling/ImageEncoding.h"

#include <cstdio>
#include <cstring>

namespace Engine
{

	namespace
	{

		// One PNG per frame (frame_000000.png...) in the output folder; the audio as audio.wav beside them.
		class PngSequenceEncoder final : public VideoEncoder
		{

		  public:
			explicit PngSequenceEncoder(const VideoEncoderDesc& descValue) : desc(descValue) {}

			std::string GetName() const override { return "png"; }

			VideoPixelFormat GetInputFormat() const override { return VideoPixelFormat::Rgba8; }

			bool Open(std::string& error)
			{
				std::error_code code;
				std::filesystem::create_directories(desc.Output, code);

				if (!std::filesystem::is_directory(desc.Output, code))
				{
					error = "cannot create the folder " + desc.Output.string();
					return false;
				}

				return true;
			}

			bool WriteVideo(std::span<const std::byte> frame, std::uint64_t index, std::string& error) override
			{
				Swim::Tooling::Image image;
				image.Width = desc.Width;
				image.Height = desc.Height;
				image.Rgba.resize(frame.size());
				std::memcpy(image.Rgba.data(), frame.data(), frame.size());

				for (std::size_t i = 3; i < image.Rgba.size(); i += 4)
				{
					image.Rgba[i] = 255; // The frame is opaque.
				}

				char name[32];
				std::snprintf(name, sizeof(name), "frame_%06llu.png", static_cast<unsigned long long>(index));

				if (!Swim::Tooling::WritePng(desc.Output / name, image))
				{
					error = "cannot write " + (desc.Output / name).string();
					return false;
				}

				return true;
			}

			bool WriteAudio(std::span<const float> samples, std::string&) override
			{
				audio.insert(audio.end(), samples.begin(), samples.end());
				return true;
			}

			bool Finish(std::string& error) override
			{
				if (!desc.Audio || audio.empty())
				{
					return true;
				}

				return WriteWavFile(desc.Output / "audio.wav", audio, desc.Preset.SampleRate, 2, &error);
			}

		  private:
			VideoEncoderDesc desc;
			std::vector<float> audio;
		};

	} // namespace

	std::size_t VideoFrameBytes(VideoPixelFormat format, std::uint32_t width, std::uint32_t height)
	{
		const std::size_t pixels = std::size_t(width) * height;

		switch (format)
		{
		case VideoPixelFormat::Nv12:
			return pixels * 3 / 2;
		case VideoPixelFormat::P010:
			return pixels * 3;
		default:
			return pixels * 4;
		}
	}

	std::unique_ptr<VideoEncoder> CreateVideoEncoder(const VideoEncoderDesc& desc, std::string& error)
	{
		const auto& preset = desc.Preset;

		if (preset.Codec == "png")
		{
			auto encoder = std::make_unique<PngSequenceEncoder>(desc);
			return encoder->Open(error) ? std::move(encoder) : nullptr;
		}

		const bool mfCodec = preset.Container == "mp4" && (preset.Codec == "h264" || preset.Codec == "hevc" || preset.Codec == "av1");
		std::string ffmpegError;

		// FFmpeg first (unless Media Foundation is asked for by name), then Media Foundation for MP4.
		if (!preset.Encoder.starts_with("mf:"))
		{
			if (auto encoder = CreateFFmpegEncoder(desc, ffmpegError))
			{
				return encoder;
			}

			if (preset.Encoder.starts_with("ffmpeg:") || !mfCodec)
			{
				error = ffmpegError;
				return nullptr;
			}
		}

		if (mfCodec)
		{
			auto encoder = CreateMediaFoundationEncoder(desc, error);

			if (!encoder && !ffmpegError.empty())
			{
				error = ffmpegError + "; " + error;
			}

			return encoder;
		}

		error = preset.Codec + " in " + preset.Container + " needs FFmpeg";
		return nullptr;
	}

	std::vector<std::string> AvailableVideoEncoders()
	{
		std::vector<std::string> names{ "png" };

		for (auto& name : FFmpegEncoders())
		{
			names.push_back("ffmpeg:" + name);
		}

		for (auto& name : MediaFoundationEncoders())
		{
			names.push_back("mf:" + name);
		}

		return names;
	}

#if !defined(SWIM_VIDEO_FFMPEG)
	std::unique_ptr<VideoEncoder> CreateFFmpegEncoder(const VideoEncoderDesc&, std::string& error)
	{
		error = "this build has no FFmpeg (tools/ffmpeg/build-ffmpeg.sh)";
		return nullptr;
	}

	std::vector<std::string> FFmpegEncoders()
	{
		return {};
	}
#endif

#if !defined(SWIM_VIDEO_MEDIA_FOUNDATION)
	std::unique_ptr<VideoEncoder> CreateMediaFoundationEncoder(const VideoEncoderDesc&, std::string& error)
	{
		error = "this build has no Media Foundation encoder";
		return nullptr;
	}

	std::vector<std::string> MediaFoundationEncoders()
	{
		return {};
	}
#endif

} // namespace Engine
