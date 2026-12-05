#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Video export settings as data: built-in presets plus any *.json files the host keeps
	// (ExportPresetFromJson takes the same fields ToJson writes; missing fields keep the defaults
	// of the preset named by "base", else of ExportPreset{}). The engine's Engine::VideoExport runs
	// them; ExportHost is how the edit tools reach it.
	enum class ExportRateControl : std::uint8_t
	{
		Quality, // Constant quality (CRF / CQ / ICQ): Quality is the level.
		Vbr,	 // Average BitrateKbps, peaks up to MaxBitrateKbps.
		Vbr2Pass,
		Cbr,
	};

	const char* ToString(ExportRateControl mode); // "quality", "vbr", "vbr2pass", "cbr".

	bool ParseExportRateControl(std::string_view text, ExportRateControl& mode);

	struct ExportPreset
	{
		std::string Id;
		std::string Name;
		std::string Description;
		std::string Container = "mp4"; // mp4, mov, mkv, png (an image sequence).
		std::string Codec = "h264";	   // h264, hevc, av1, prores, dnxhr, ffv1, png.
		// auto: hardware when the GPU has it, else software; hardware or software to insist;
		// or an encoder name (h264_nvenc, hevc_mf, libsvtav1...).
		std::string Encoder = "auto";
		std::uint32_t Width = 1920; // 0: the host's view size.
		std::uint32_t Height = 1080;
		double Fps = 60.0;
		ExportRateControl RateControl = ExportRateControl::Vbr;
		std::uint32_t BitrateKbps = 24000;
		std::uint32_t MaxBitrateKbps = 40000;
		std::uint32_t Quality = 20; // 0 (lossless or best) .. 51.
		std::uint32_t BitDepth = 8; // 8 or 10.
		// H.264: baseline, main, high; HEVC: main, main10 (empty: high, or main / main10 by bit
		// depth); ProRes: proxy, lt, standard, hq, 4444; DNxHR: lb, sq, hq, hqx, 444.
		std::string Profile;
		// H.264 / HEVC level ("4.1", "5.2"...); empty: the encoder picks it from size, rate and bitrate.
		std::string Level;
		std::uint32_t KeyframeSeconds = 2;
		// Motion: Samples renders per frame averaged over Shutter degrees of the frame interval
		// (360 blends the whole interval: frame blending for fps changes). 1: one sharp render.
		std::uint32_t Samples = 1;
		float Shutter = 180.0f;
		// Frames rendered and dropped before the first one (temporal history, exposure, particles).
		std::uint32_t PrerollFrames = 8;
		std::string AudioCodec = "aac"; // aac, pcm, opus, none.
		std::uint32_t AudioBitrateKbps = 320;
		std::uint32_t SampleRate = 48000;
	};

	// The H.264 / HEVC profile an export encodes with: the preset's, or its default ("high";
	// "main" or "main10" by bit depth). Empty for other codecs.
	std::string ExportVideoProfile(const ExportPreset& preset);

	// The profiles and levels the export accepts for a codec (h264, hevc; empty for the others).
	std::vector<std::string> ExportProfiles(std::string_view codec);
	std::vector<std::string> ExportLevels(std::string_view codec);

	Tooling::Json ToJson(const ExportPreset& preset);

	// Throws EditError for unknown names or out-of-range values.
	ExportPreset ExportPresetFromJson(const Tooling::Json& json, const std::vector<ExportPreset>& bases);

	// The built-in presets: YouTube 1080p60 / 4K60 (H.264, HEVC, AV1), vertical 1080x1920 at 30
	// and 60 fps (TikTok, Shorts), high bitrate masters,
	// ProRes 422 HQ and 4444, DNxHR HQ, lossless FFV1, PNG sequence.
	std::vector<ExportPreset> BuiltInExportPresets();

	// The built-ins plus every *.json preset (one object, or an array) in the folder, later ids
	// replacing earlier ones. Bad files are reported in errors and skipped.
	std::vector<ExportPreset> LoadExportPresets(const std::filesystem::path& folder, std::vector<std::string>* errors = nullptr);

	enum class ExportRangeKind : std::uint8_t
	{
		Timeline,  // 0 to the end of the last clip.
		InOut,	   // The host's in and out points (start and end, required).
		Selection, // From the first selected clip's start to the last one's end.
	};

	struct ExportRange
	{
		double Start = 0.0; // Sequence seconds.
		double End = 0.0;
	};

	// Throws EditError when the range is empty.
	ExportRange ResolveExportRange(const EditSequence& sequence, ExportRangeKind kind, std::optional<double> start = {},
		std::optional<double> end = {}, const std::vector<ClipId>& selection = {});

	struct ExportRequest
	{
		ExportPreset Preset;
		std::filesystem::path Output; // A file, or for an image sequence a folder.
		std::string Sequence;		  // Empty: the main sequence.
		ExportRange Range;
	};

	enum class ExportState : std::uint8_t
	{
		Idle,
		Preparing, // Audio mix, encoder start, preroll.
		Rendering,
		Finishing,
		Done,
		Failed,
		Cancelled,
	};

	const char* ToString(ExportState state);

	struct ExportStatus
	{
		ExportState State = ExportState::Idle;
		std::uint64_t Frame = 0; // Frames encoded.
		std::uint64_t Frames = 0;
		double Fps = 0.0;		// Frames encoded per wall-clock second, recently.
		double Elapsed = 0.0;	// Seconds.
		double Remaining = 0.0; // Estimated seconds left.
		std::string Encoder;	// The encoder that runs (h264_nvenc, ...).
		std::filesystem::path Output;
		std::string Error;
		std::vector<std::string> Warnings;

		bool Running() const
		{
			return State == ExportState::Preparing || State == ExportState::Rendering || State == ExportState::Finishing;
		}
	};

	Tooling::Json ToJson(const ExportStatus& status);

	// What the edit tools' export.* call (Engine::VideoExport implements it).
	class ExportHost
	{

	  public:
		virtual ~ExportHost() = default;

		virtual std::vector<ExportPreset> GetPresets() const = 0;

		// The encoders this build and machine have (names, for ExportPreset::Encoder).
		virtual std::vector<std::string> GetEncoders() const = 0;

		// Starts an export; an error (and nothing started) when one runs or the request is bad.
		virtual std::string Start(const ExportRequest& request) = 0;

		virtual ExportStatus GetStatus() const = 0;

		virtual void Cancel() = 0;
	};

} // namespace Swim::Replay
