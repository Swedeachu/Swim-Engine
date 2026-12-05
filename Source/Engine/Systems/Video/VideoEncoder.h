#pragma once

#include "Engine/Systems/Replay/EditExport.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Engine
{

	// What a frame's bytes hold (VideoExport converts the frame on the GPU to the encoder's format):
	//   Nv12: 8-bit Y' plane (Width x Height) then interleaved CbCr (Width x Height / 2), BT.709 limited range;
	//   P010: the same with 16-bit samples (10 significant bits, high-aligned);
	//   Rgba8: sRGB RGBA, 4 bytes a pixel. Rows are tightly packed, top row first.
	enum class VideoPixelFormat : std::uint8_t
	{
		Nv12,
		P010,
		Rgba8,
	};

	std::size_t VideoFrameBytes(VideoPixelFormat format, std::uint32_t width, std::uint32_t height);

	struct VideoEncoderDesc
	{
		Swim::Replay::ExportPreset Preset; // Codec, container, rate control (Width/Height/Fps are below).
		std::filesystem::path Output;	   // A file, or for an image sequence a folder.
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		double Fps = 60.0;
		bool Audio = false; // Stereo float at Preset.SampleRate through WriteAudio.
	};

	// One output file: frames in order, audio as it comes (interleaved with the frames by time
	// keeps muxers' buffering small), then Finish. Not thread-safe; VideoExport calls it from its
	// encoder thread. Errors return false with the reason.
	class VideoEncoder
	{

	  public:
		virtual ~VideoEncoder() = default;

		// The encoder that runs ("h264 (NVIDIA hardware)", "png"...).
		virtual std::string GetName() const = 0;

		virtual VideoPixelFormat GetInputFormat() const = 0;

		// Notes about settings it could not honour (a bitrate rounded, AAC instead of PCM...).
		virtual std::vector<std::string> GetWarnings() const { return {}; }

		virtual bool WriteVideo(std::span<const std::byte> frame, std::uint64_t index, std::string& error) = 0;

		// Interleaved stereo samples continuing the previous ones.
		virtual bool WriteAudio(std::span<const float> samples, std::string& error) = 0;

		virtual bool Finish(std::string& error) = 0;
	};

	// The encoder for a preset (Preset.Encoder: auto, hardware, software or a name). Null with the
	// reason when this build or machine has none for it.
	std::unique_ptr<VideoEncoder> CreateVideoEncoder(const VideoEncoderDesc& desc, std::string& error);

	// What this build can encode: "png", "mf:h264", "mf:hevc", "mf:av1" (Media Foundation, when
	// the machine has an encoder), "ffmpeg:<name>" (when built with FFmpeg).
	std::vector<std::string> AvailableVideoEncoders();

	// Media Foundation (MediaFoundationEncoder.cpp): H.264, HEVC and AV1 in MP4 with AAC audio.
	std::unique_ptr<VideoEncoder> CreateMediaFoundationEncoder(const VideoEncoderDesc& desc, std::string& error);

	std::vector<std::string> MediaFoundationEncoders();

	// FFmpeg (FFmpegEncoder.cpp, when built with it): every preset codec and container. The main
	// backend; Media Foundation is the fallback for MP4 when FFmpeg cannot open an encoder.
	std::unique_ptr<VideoEncoder> CreateFFmpegEncoder(const VideoEncoderDesc& desc, std::string& error);

	std::vector<std::string> FFmpegEncoders();

} // namespace Engine
