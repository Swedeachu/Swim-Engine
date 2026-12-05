#include "Engine/Systems/Replay/EditExport.h"

#include "Engine/Systems/Replay/EditOps.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		bool OneOf(std::string_view value, std::initializer_list<std::string_view> names)
		{
			return std::find(names.begin(), names.end(), value) != names.end();
		}

		ExportPreset Make(std::string id, std::string name, std::string description, std::string container, std::string codec,
			std::uint32_t width, std::uint32_t height, double fps)
		{
			ExportPreset p;
			p.Id = std::move(id);
			p.Name = std::move(name);
			p.Description = std::move(description);
			p.Container = std::move(container);
			p.Codec = std::move(codec);
			p.Width = width;
			p.Height = height;
			p.Fps = fps;
			return p;
		}

		const std::vector<std::string> h264Profiles{ "baseline", "main", "high" };
		const std::vector<std::string> hevcProfiles{ "main", "main10" };
		const std::vector<std::string> h264Levels{ "1", "1.1", "1.2", "1.3", "2", "2.1", "2.2", "3", "3.1", "3.2", "4", "4.1", "4.2", "5",
			"5.1", "5.2", "6", "6.1", "6.2" };
		const std::vector<std::string> hevcLevels{ "1", "2", "2.1", "3", "3.1", "4", "4.1", "5", "5.1", "5.2", "6", "6.1", "6.2" };

		bool Listed(const std::vector<std::string>& list, const std::string& value)
		{
			return std::find(list.begin(), list.end(), value) != list.end();
		}

		void Validate(const ExportPreset& p)
		{
			if (p.Id.empty())
			{
				throw EditError("export preset without an id");
			}

			if (!OneOf(p.Container, { "mp4", "mov", "mkv", "png" }))
			{
				throw EditError("unknown container " + p.Container);
			}

			if (!OneOf(p.Codec, { "h264", "hevc", "av1", "prores", "dnxhr", "ffv1", "png" }))
			{
				throw EditError("unknown codec " + p.Codec);
			}

			if ((p.Container == "png") != (p.Codec == "png"))
			{
				throw EditError("png is both the container and the codec of an image sequence");
			}

			if (p.Container == "mp4" && OneOf(p.Codec, { "prores", "dnxhr", "ffv1" }))
			{
				throw EditError(p.Codec + " needs mov or mkv");
			}

			if ((p.Width != 0 || p.Height != 0) &&
				(p.Width < 16 || p.Height < 16 || p.Width > 8192 || p.Height > 8192 || p.Width % 4 != 0 || p.Height % 2 != 0))
			{
				throw EditError("export width must be a multiple of 4 and height even, 16 to 8192 (or 0 x 0 for the view's)");
			}

			if (!(p.Fps >= 1.0 && p.Fps <= 240.0))
			{
				throw EditError("export fps must be 1 to 240");
			}

			if (p.BitDepth != 8 && p.BitDepth != 10)
			{
				throw EditError("bit depth must be 8 or 10");
			}

			if (p.Codec == "h264" && p.BitDepth == 10)
			{
				throw EditError("h264 is 8-bit; use hevc or av1 for 10-bit");
			}

			if (p.Codec == "h264" || p.Codec == "hevc")
			{
				const bool h264 = p.Codec == "h264";

				if (!p.Profile.empty() && !Listed(h264 ? h264Profiles : hevcProfiles, p.Profile))
				{
					throw EditError(p.Codec + (h264 ? " profile must be baseline, main or high" : " profile must be main or main10"));
				}

				if (!h264 && !p.Profile.empty() && (p.Profile == "main10") != (p.BitDepth == 10))
				{
					throw EditError("hevc main is 8-bit and main10 is 10-bit: match the bit depth");
				}

				if (!p.Level.empty() && !Listed(h264 ? h264Levels : hevcLevels, p.Level))
				{
					throw EditError("unknown " + p.Codec + " level " + p.Level);
				}
			}
			else if (!p.Level.empty())
			{
				throw EditError("a level is for h264 and hevc only");
			}

			if (p.Samples < 1 || p.Samples > 64 || !(p.Shutter >= 0.0f && p.Shutter <= 360.0f))
			{
				throw EditError("samples must be 1 to 64 and shutter 0 to 360 degrees");
			}

			if (p.Quality > 51 || p.PrerollFrames > 600 || p.KeyframeSeconds > 60)
			{
				throw EditError("quality must be 0 to 51, preroll up to 600 frames, keyframes up to 60 s");
			}

			if (!OneOf(p.AudioCodec, { "aac", "pcm", "opus", "none" }) || (p.SampleRate != 44100 && p.SampleRate != 48000))
			{
				throw EditError("audio must be aac, pcm, opus or none at 44100 or 48000 Hz");
			}
		}

	} // namespace

	std::string ExportVideoProfile(const ExportPreset& p)
	{
		if (p.Codec == "h264")
		{
			return p.Profile.empty() ? "high" : p.Profile;
		}

		if (p.Codec == "hevc")
		{
			return !p.Profile.empty() ? p.Profile : p.BitDepth == 10 ? "main10" : "main";
		}

		return {};
	}

	std::vector<std::string> ExportProfiles(std::string_view codec)
	{
		return codec == "h264" ? h264Profiles : codec == "hevc" ? hevcProfiles : std::vector<std::string>{};
	}

	std::vector<std::string> ExportLevels(std::string_view codec)
	{
		return codec == "h264" ? h264Levels : codec == "hevc" ? hevcLevels : std::vector<std::string>{};
	}

	const char* ToString(ExportRateControl mode)
	{
		switch (mode)
		{
		case ExportRateControl::Quality:
			return "quality";
		case ExportRateControl::Vbr2Pass:
			return "vbr2pass";
		case ExportRateControl::Cbr:
			return "cbr";
		default:
			return "vbr";
		}
	}

	bool ParseExportRateControl(std::string_view text, ExportRateControl& mode)
	{
		for (const auto m : { ExportRateControl::Quality, ExportRateControl::Vbr, ExportRateControl::Vbr2Pass, ExportRateControl::Cbr })
		{
			if (text == ToString(m))
			{
				mode = m;
				return true;
			}
		}

		return false;
	}

	const char* ToString(ExportState state)
	{
		switch (state)
		{
		case ExportState::Preparing:
			return "preparing";
		case ExportState::Rendering:
			return "rendering";
		case ExportState::Finishing:
			return "finishing";
		case ExportState::Done:
			return "done";
		case ExportState::Failed:
			return "failed";
		case ExportState::Cancelled:
			return "cancelled";
		default:
			return "idle";
		}
	}

	Json ToJson(const ExportPreset& p)
	{
		Json j = Json::MakeObject();
		j["id"] = p.Id;
		j["name"] = p.Name;
		j["description"] = p.Description;
		j["container"] = p.Container;
		j["codec"] = p.Codec;
		j["encoder"] = p.Encoder;
		j["width"] = p.Width;
		j["height"] = p.Height;
		j["fps"] = p.Fps;
		j["rateControl"] = ToString(p.RateControl);
		j["bitrateKbps"] = p.BitrateKbps;
		j["maxBitrateKbps"] = p.MaxBitrateKbps;
		j["quality"] = p.Quality;
		j["bitDepth"] = p.BitDepth;

		if (!p.Profile.empty())
		{
			j["profile"] = p.Profile;
		}

		if (!p.Level.empty())
		{
			j["level"] = p.Level;
		}

		j["keyframeSeconds"] = p.KeyframeSeconds;
		j["samples"] = p.Samples;
		j["shutter"] = p.Shutter;
		j["prerollFrames"] = p.PrerollFrames;
		j["audioCodec"] = p.AudioCodec;
		j["audioBitrateKbps"] = p.AudioBitrateKbps;
		j["sampleRate"] = p.SampleRate;
		return j;
	}

	ExportPreset ExportPresetFromJson(const Json& j, const std::vector<ExportPreset>& bases)
	{
		ExportPreset p;

		if (const std::string base = j["base"].AsString(); !base.empty())
		{
			const auto found = std::find_if(bases.begin(), bases.end(),
				[&](const ExportPreset& b)
				{
					return b.Id == base;
				});

			if (found == bases.end())
			{
				throw EditError("no export preset " + base);
			}

			p = *found;
		}

		const auto text = [&](std::string_view key, std::string& field)
		{
			if (j.Contains(key))
			{
				field = j[key].AsString();
			}
		};
		const auto count = [&](std::string_view key, std::uint32_t& field)
		{
			if (j.Contains(key))
			{
				const double v = j[key].AsNumber(-1.0);

				if (!(v >= 0.0 && v <= 1.0e9))
				{
					throw EditError(std::string(key) + " must be a non-negative number");
				}

				field = static_cast<std::uint32_t>(std::lround(v));
			}
		};
		text("id", p.Id);
		text("name", p.Name);
		text("description", p.Description);
		text("container", p.Container);
		text("codec", p.Codec);
		text("encoder", p.Encoder);
		text("profile", p.Profile);
		text("level", p.Level);
		text("audioCodec", p.AudioCodec);
		count("width", p.Width);
		count("height", p.Height);
		count("bitrateKbps", p.BitrateKbps);
		count("maxBitrateKbps", p.MaxBitrateKbps);
		count("quality", p.Quality);
		count("bitDepth", p.BitDepth);
		count("keyframeSeconds", p.KeyframeSeconds);
		count("samples", p.Samples);
		count("prerollFrames", p.PrerollFrames);
		count("audioBitrateKbps", p.AudioBitrateKbps);
		count("sampleRate", p.SampleRate);
		p.Fps = j["fps"].AsNumber(p.Fps);
		p.Shutter = j["shutter"].AsFloat(p.Shutter);

		if (j.Contains("rateControl") && !ParseExportRateControl(j["rateControl"].AsString(), p.RateControl))
		{
			throw EditError("unknown rate control " + j["rateControl"].AsString());
		}

		if (p.Name.empty())
		{
			p.Name = p.Id;
		}

		Validate(p);
		return p;
	}

	std::vector<ExportPreset> BuiltInExportPresets()
	{
		std::vector<ExportPreset> presets;
		const auto add = [&](ExportPreset p)
		{
			Validate(p);
			presets.push_back(std::move(p));
		};

		auto p = Make("youtube-1080p60", "YouTube 1080p60", "H.264 in MP4, 24 Mbps VBR, AAC 320 kbps.", "mp4", "h264", 1920, 1080, 60.0);
		add(p);
		p = Make("vertical-1080x1920-30", "Vertical 1080x1920 30 fps", "Short-form vertical video (TikTok, Shorts): H.264 High in MP4, 12 Mbps.",
			"mp4", "h264", 1080, 1920, 30.0);
		p.BitrateKbps = 12000;
		p.MaxBitrateKbps = 20000;
		p.Profile = "high";
		p.Level = "4.2";
		add(p);
		p = Make("vertical-1080x1920-60", "Vertical 1080x1920 60 fps", "Short-form vertical video (TikTok, Shorts): H.264 High in MP4, 20 Mbps.",
			"mp4", "h264", 1080, 1920, 60.0);
		p.BitrateKbps = 20000;
		p.MaxBitrateKbps = 30000;
		p.Profile = "high";
		p.Level = "4.2";
		add(p);
		p = Make("youtube-1440p60", "YouTube 1440p60", "H.264 in MP4, 40 Mbps VBR.", "mp4", "h264", 2560, 1440, 60.0);
		p.BitrateKbps = 40000;
		p.MaxBitrateKbps = 60000;
		add(p);
		p = Make("youtube-4k60-hevc", "YouTube 4K60 (HEVC)", "HEVC Main 10 in MP4, 60 Mbps VBR.", "mp4", "hevc", 3840, 2160, 60.0);
		p.BitrateKbps = 60000;
		p.MaxBitrateKbps = 90000;
		p.BitDepth = 10;
		add(p);
		p = Make("youtube-4k60-h264", "YouTube 4K60 (H.264)", "H.264 in MP4, 68 Mbps VBR.", "mp4", "h264", 3840, 2160, 60.0);
		p.BitrateKbps = 68000;
		p.MaxBitrateKbps = 100000;
		add(p);
		p = Make(
			"av1-1080p60", "AV1 1080p60", "AV1 10-bit in MP4, constant quality (hardware AV1 or SVT-AV1).", "mp4", "av1", 1920, 1080, 60.0);
		p.RateControl = ExportRateControl::Quality;
		p.Quality = 28;
		p.BitDepth = 10;
		add(p);
		p = Make("master-1080p60", "Master 1080p60", "H.264 in MP4 at 80 Mbps, for re-editing.", "mp4", "h264", 1920, 1080, 60.0);
		p.BitrateKbps = 80000;
		p.MaxBitrateKbps = 120000;
		p.KeyframeSeconds = 1;
		add(p);
		p = Make("cinematic-1080p60", "Cinematic 1080p60", "H.264, 8 samples over a 180 degree shutter (real motion blur).", "mp4", "h264",
			1920, 1080, 60.0);
		p.Samples = 8;
		p.BitrateKbps = 40000;
		p.MaxBitrateKbps = 60000;
		add(p);
		p = Make(
			"prores-hq", "ProRes 422 HQ", "ProRes 422 HQ 10-bit in MOV, PCM audio: an editing master.", "mov", "prores", 1920, 1080, 60.0);
		p.Profile = "hq";
		p.BitDepth = 10;
		p.AudioCodec = "pcm";
		add(p);
		p = Make("prores-4444", "ProRes 4444", "ProRes 4444 in MOV, PCM audio.", "mov", "prores", 1920, 1080, 60.0);
		p.Profile = "4444";
		p.BitDepth = 10;
		p.AudioCodec = "pcm";
		add(p);
		p = Make("dnxhr-hq", "DNxHR HQ", "DNxHR HQ in MOV, PCM audio.", "mov", "dnxhr", 1920, 1080, 60.0);
		p.Profile = "hq";
		p.AudioCodec = "pcm";
		add(p);
		p = Make("ffv1-lossless", "Lossless (FFV1)", "FFV1 in MKV: lossless, large.", "mkv", "ffv1", 1920, 1080, 60.0);
		p.AudioCodec = "pcm";
		add(p);
		p = Make(
			"png-sequence", "PNG sequence", "One PNG per frame in a folder (audio as a WAV beside them).", "png", "png", 1920, 1080, 60.0);
		p.AudioCodec = "pcm";
		add(p);
		return presets;
	}

	std::vector<ExportPreset> LoadExportPresets(const std::filesystem::path& folder, std::vector<std::string>* errors)
	{
		std::vector<ExportPreset> presets = BuiltInExportPresets();
		std::error_code error;

		if (folder.empty() || !std::filesystem::is_directory(folder, error))
		{
			return presets;
		}

		std::vector<std::filesystem::path> files;

		for (const auto& entry : std::filesystem::directory_iterator(folder, error))
		{
			if (entry.path().extension() == ".json")
			{
				files.push_back(entry.path());
			}
		}

		std::sort(files.begin(), files.end());

		for (const auto& file : files)
		{
			try
			{
				std::ifstream in(file, std::ios::binary);
				std::stringstream text;
				text << in.rdbuf();
				const Json json = Json::Parse(text.str());
				std::vector<Json> items;

				if (json.IsArray())
				{
					items = json.GetArray();
				}
				else
				{
					items.push_back(json);
				}

				for (const Json& item : items)
				{
					ExportPreset preset = ExportPresetFromJson(item, presets);
					std::erase_if(presets,
						[&](const ExportPreset& p)
						{
							return p.Id == preset.Id;
						});
					presets.push_back(std::move(preset));
				}
			}
			catch (const std::exception& failure)
			{
				if (errors)
				{
					errors->push_back(file.filename().string() + ": " + failure.what());
				}
			}
		}

		return presets;
	}

	ExportRange ResolveExportRange(const EditSequence& sequence, ExportRangeKind kind, std::optional<double> start,
		std::optional<double> end, const std::vector<ClipId>& selection)
	{
		ExportRange range;

		switch (kind)
		{
		case ExportRangeKind::Timeline:
			range = { start.value_or(0.0), end.value_or(sequence.Length()) };
			break;
		case ExportRangeKind::InOut:
			if (!start || !end)
			{
				throw EditError("an in/out export needs its start and end");
			}

			range = { *start, *end };
			break;
		case ExportRangeKind::Selection:
		{
			range = { std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity() };

			for (const ClipId id : selection)
			{
				const EditClip* clip = sequence.FindClip(id);

				if (!clip)
				{
					throw EditError("no clip " + std::to_string(id));
				}

				range.Start = std::min(range.Start, clip->Start);
				range.End = std::max(range.End, clip->End());
			}

			break;
		}
		}

		if (!std::isfinite(range.Start) || !std::isfinite(range.End) || !(range.End > range.Start) || range.Start < 0.0)
		{
			throw EditError("the export range is empty");
		}

		return range;
	}

	Json ToJson(const ExportStatus& s)
	{
		Json j = Json::MakeObject();
		j["state"] = ToString(s.State);
		j["frame"] = s.Frame;
		j["frames"] = s.Frames;
		j["progress"] = s.Frames > 0 ? double(s.Frame) / double(s.Frames) : 0.0;
		j["fps"] = s.Fps;
		j["elapsed"] = s.Elapsed;
		j["remaining"] = s.Remaining;
		j["encoder"] = s.Encoder;
		j["output"] = s.Output.generic_string();

		if (!s.Error.empty())
		{
			j["error"] = s.Error;
		}

		if (!s.Warnings.empty())
		{
			Json warnings = Json::MakeArray();

			for (const auto& w : s.Warnings)
			{
				warnings.Push(w);
			}

			j["warnings"] = warnings;
		}

		return j;
	}

} // namespace Swim::Replay
