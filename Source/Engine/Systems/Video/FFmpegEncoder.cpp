// FFmpeg (static LGPL build, tools/ffmpeg/build-ffmpeg.sh): every codec and container of the
// presets. Hardware encoders first (NVENC, Quick Sync, AMF), then Windows' Media Foundation
// encoders and SVT-AV1; ProRes, DNxHR and FFV1 in software.
#include "Engine/Systems/Video/VideoEncoder.h"

#if defined(SWIM_VIDEO_FFMPEG)

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace Engine
{

	namespace
	{

		std::string AvError(int code)
		{
			char text[AV_ERROR_MAX_STRING_SIZE] = {};
			av_strerror(code, text, sizeof(text));
			return text;
		}

		struct Candidate
		{
			const char* Name;
			bool Hardware;
		};

		// The encoders to try for a codec, best first.
		std::vector<Candidate> CandidatesFor(const std::string& codec)
		{
			if (codec == "h264")
			{
				return { { "h264_nvenc", true }, { "h264_qsv", true }, { "h264_amf", true }, { "h264_mf", false } };
			}

			if (codec == "hevc")
			{
				return { { "hevc_nvenc", true }, { "hevc_qsv", true }, { "hevc_amf", true }, { "hevc_mf", false } };
			}

			if (codec == "av1")
			{
				return { { "av1_nvenc", true }, { "av1_qsv", true }, { "av1_amf", true }, { "libsvtav1", false } };
			}

			if (codec == "prores")
			{
				return { { "prores_ks", false } };
			}

			if (codec == "dnxhr")
			{
				return { { "dnxhd", false } };
			}

			if (codec == "ffv1")
			{
				return { { "ffv1", false } };
			}

			return {};
		}

		const char* MuxerFor(const std::string& container)
		{
			if (container == "mov")
			{
				return "mov";
			}

			if (container == "mkv")
			{
				return "matroska";
			}

			return "mp4";
		}

		bool Supports(const AVCodec* codec, AVPixelFormat format)
		{
			const void* list = nullptr;
			int count = 0;

			if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_PIX_FORMAT, 0, &list, &count) < 0 || !list)
			{
				return true; // Unknown: anything.
			}

			const auto* formats = static_cast<const AVPixelFormat*>(list);

			for (int i = 0; i < count; ++i)
			{
				if (formats[i] == format)
				{
					return true;
				}
			}

			return false;
		}

		AVPixelFormat FirstFormat(const AVCodec* codec, std::initializer_list<AVPixelFormat> wanted)
		{
			for (const AVPixelFormat format : wanted)
			{
				if (Supports(codec, format))
				{
					return format;
				}
			}

			return AV_PIX_FMT_NONE;
		}

		AVRational FrameRate(double fps)
		{
			const double ntsc = fps * 1.001;

			if (std::abs(ntsc - std::round(ntsc)) < 1.0e-3 && std::abs(fps - std::round(fps)) > 1.0e-3)
			{
				return { static_cast<int>(std::round(ntsc)) * 1000, 1001 };
			}

			return av_d2q(fps, 1000000);
		}

		class FFmpegEncoder final : public VideoEncoder
		{

		  public:
			explicit FFmpegEncoder(const VideoEncoderDesc& descValue) : desc(descValue) {}

			~FFmpegEncoder() override
			{
				if (format && !(format->oformat->flags & AVFMT_NOFILE) && format->pb)
				{
					avio_closep(&format->pb);
				}

				avcodec_free_context(&video);
				avcodec_free_context(&audio);
				avformat_free_context(format);
				av_frame_free(&videoFrame);
				av_frame_free(&audioFrame);
				av_packet_free(&packet);
				sws_freeContext(scale);
				swr_free(&resample);

				if (fifo)
				{
					av_audio_fifo_free(fifo);
				}
			}

			std::string GetName() const override { return name; }

			VideoPixelFormat GetInputFormat() const override { return input; }

			std::vector<std::string> GetWarnings() const override { return warnings; }

			bool Open(std::string& error)
			{
				const auto& preset = desc.Preset;
				const std::string output = desc.Output.string();
				int result = avformat_alloc_output_context2(&format, nullptr, MuxerFor(preset.Container), output.c_str());

				if (result < 0 || !format)
				{
					error = "cannot make a " + preset.Container + " file: " + AvError(result);
					return false;
				}

				if (!OpenVideo(error) || (desc.Audio && !OpenAudio(error)))
				{
					return false;
				}

				if (!(format->oformat->flags & AVFMT_NOFILE))
				{
					result = avio_open(&format->pb, output.c_str(), AVIO_FLAG_WRITE);

					if (result < 0)
					{
						error = "cannot write " + output + ": " + AvError(result);
						return false;
					}
				}

				AVDictionary* options = nullptr;

				if (preset.Container == "mp4" || preset.Container == "mov")
				{
					av_dict_set(&options, "movflags", "+faststart", 0);
				}

				result = avformat_write_header(format, &options);
				av_dict_free(&options);

				if (result < 0)
				{
					error = "cannot start the file: " + AvError(result);
					return false;
				}

				packet = av_packet_alloc();
				return true;
			}

			bool WriteVideo(std::span<const std::byte> bytes, std::uint64_t index, std::string& error) override
			{
				int result = av_frame_make_writable(videoFrame);

				if (result < 0)
				{
					error = AvError(result);
					return false;
				}

				const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
				const int w = static_cast<int>(desc.Width);
				const int h = static_cast<int>(desc.Height);

				if (scale)
				{
					const std::uint8_t* planes[4] = {};
					int strides[4] = {};
					av_image_fill_arrays(const_cast<std::uint8_t**>(planes), strides, data, sourceFormat, w, h, 1);
					sws_scale(scale, planes, strides, 0, h, videoFrame->data, videoFrame->linesize);
				}
				else
				{
					// The bytes are already the encoder's format: copy the planes row by row.
					std::uint8_t* planes[4] = {};
					int strides[4] = {};
					av_image_fill_arrays(planes, strides, data, sourceFormat, w, h, 1);
					av_image_copy(
						videoFrame->data, videoFrame->linesize, const_cast<const std::uint8_t**>(planes), strides, sourceFormat, w, h);
				}

				videoFrame->pts = static_cast<std::int64_t>(index);
				return Send(video, videoStream, videoFrame, error);
			}

			bool WriteAudio(std::span<const float> samples, std::string& error) override
			{
				if (!audio)
				{
					return true;
				}

				const int frames = static_cast<int>(samples.size() / 2);
				const auto* in = reinterpret_cast<const std::uint8_t*>(samples.data());
				// Converted to the encoder's sample format into the FIFO, then out in encoder-sized frames.
				std::uint8_t** converted = nullptr;
				int result =
					av_samples_alloc_array_and_samples(&converted, nullptr, audio->ch_layout.nb_channels, frames, audio->sample_fmt, 0);

				if (result < 0)
				{
					error = AvError(result);
					return false;
				}

				const int out = swr_convert(resample, converted, frames, &in, frames);
				const bool ok = out >= 0 && av_audio_fifo_write(fifo, reinterpret_cast<void**>(converted), out) == out;
				av_freep(&converted[0]);
				av_freep(&converted);

				if (!ok)
				{
					error = "audio conversion failed";
					return false;
				}

				return DrainAudio(false, error);
			}

			bool Finish(std::string& error) override
			{
				if (audio && (!DrainAudio(true, error) || !Send(audio, audioStream, nullptr, error)))
				{
					return false;
				}

				if (!Send(video, videoStream, nullptr, error))
				{
					return false;
				}

				const int result = av_write_trailer(format);

				if (result < 0)
				{
					error = "cannot finish the file: " + AvError(result);
					return false;
				}

				return true;
			}

		  private:
			bool OpenVideo(std::string& error)
			{
				const auto& preset = desc.Preset;
				const bool tenBit = preset.BitDepth >= 10;
				std::vector<Candidate> candidates = CandidatesFor(preset.Codec);
				const std::string wanted = preset.Encoder.starts_with("ffmpeg:") ? preset.Encoder.substr(7) : preset.Encoder;

				if (wanted == "hardware" || wanted == "software")
				{
					std::erase_if(candidates,
						[&](const Candidate& c)
						{
							return c.Hardware != (wanted == "hardware");
						});
				}
				else if (wanted != "auto" && !wanted.empty())
				{
					candidates = { { wanted.c_str(), false } };
				}

				std::string tried;

				for (const Candidate& candidate : candidates)
				{
					const AVCodec* codec = avcodec_find_encoder_by_name(candidate.Name);

					if (!codec)
					{
						continue;
					}

					std::string reason;

					if (TryVideo(codec, tenBit, reason))
					{
						name = candidate.Name;
						return true;
					}

					tried += std::string(tried.empty() ? "" : "; ") + candidate.Name + ": " + reason;
					avcodec_free_context(&video);
					sws_freeContext(scale);
					scale = nullptr;
					av_frame_free(&videoFrame);
				}

				error =
					"no " + preset.Codec + " encoder opened" + (tried.empty() ? std::string(" (none in this build)") : " (" + tried + ")");
				return false;
			}

			bool TryVideo(const AVCodec* codec, bool tenBit, std::string& reason)
			{
				const auto& preset = desc.Preset;
				AVPixelFormat target = AV_PIX_FMT_NONE;

				// The encoder's own format, then what the GPU hands over (NV12 / P010 for 4:2:0,
				// RGBA for 4:2:2 and 4:4:4 codecs, converted here).
				if (preset.Codec == "prores")
				{
					target = preset.Profile == "4444" || preset.Profile == "4444xq" ? AV_PIX_FMT_YUV444P10LE : AV_PIX_FMT_YUV422P10LE;
				}
				else if (preset.Codec == "dnxhr")
				{
					target = preset.Profile == "hqx" || preset.Profile == "444" ? AV_PIX_FMT_YUV422P10LE : AV_PIX_FMT_YUV422P;
					target = preset.Profile == "444" ? AV_PIX_FMT_YUV444P10LE : target;
				}
				else if (preset.Codec == "ffv1")
				{
					target = tenBit ? AV_PIX_FMT_YUV444P10LE : AV_PIX_FMT_YUV444P;
				}
				else
				{
					target = tenBit ? FirstFormat(codec, { AV_PIX_FMT_P010LE, AV_PIX_FMT_YUV420P10LE })
									: FirstFormat(codec, { AV_PIX_FMT_NV12, AV_PIX_FMT_YUV420P });
				}

				if (target == AV_PIX_FMT_NONE || !Supports(codec, target))
				{
					reason = "no matching pixel format";
					return false;
				}

				const bool subsampled = target == AV_PIX_FMT_NV12 || target == AV_PIX_FMT_YUV420P || target == AV_PIX_FMT_P010LE ||
					target == AV_PIX_FMT_YUV420P10LE;
				input = !subsampled ? VideoPixelFormat::Rgba8 : (tenBit ? VideoPixelFormat::P010 : VideoPixelFormat::Nv12);
				sourceFormat = input == VideoPixelFormat::Rgba8 ? AV_PIX_FMT_RGBA
					: input == VideoPixelFormat::P010			? AV_PIX_FMT_P010LE
																: AV_PIX_FMT_NV12;

				video = avcodec_alloc_context3(codec);
				const AVRational rate = FrameRate(desc.Fps);
				video->width = static_cast<int>(desc.Width);
				video->height = static_cast<int>(desc.Height);
				video->pix_fmt = target;
				video->time_base = av_inv_q(rate);
				video->framerate = rate;
				video->gop_size = std::max(1, static_cast<int>(std::lround(preset.KeyframeSeconds * desc.Fps)));
				video->color_primaries = AVCOL_PRI_BT709;
				video->color_trc = AVCOL_TRC_BT709;
				video->colorspace = AVCOL_SPC_BT709;
				video->color_range = AVCOL_RANGE_MPEG;
				video->thread_count = 0;

				if (format->oformat->flags & AVFMT_GLOBALHEADER)
				{
					video->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
				}

				AVDictionary* options = nullptr;
				SetRateControl(codec->name, options);
				SetProfileAndLevel(codec->name, options);
				const int result = avcodec_open2(video, codec, &options);
				av_dict_free(&options);

				if (result < 0)
				{
					reason = AvError(result);
					return false;
				}

				videoStream = avformat_new_stream(format, nullptr);
				avcodec_parameters_from_context(videoStream->codecpar, video);
				videoStream->time_base = video->time_base;
				videoStream->avg_frame_rate = rate;

				videoFrame = av_frame_alloc();
				videoFrame->format = target;
				videoFrame->width = video->width;
				videoFrame->height = video->height;
				videoFrame->color_primaries = AVCOL_PRI_BT709;
				videoFrame->color_trc = AVCOL_TRC_BT709;
				videoFrame->colorspace = AVCOL_SPC_BT709;
				videoFrame->color_range = AVCOL_RANGE_MPEG;

				if (av_frame_get_buffer(videoFrame, 0) < 0)
				{
					reason = "out of memory";
					return false;
				}

				if (sourceFormat != target)
				{
					scale = sws_getContext(video->width, video->height, sourceFormat, video->width, video->height, target,
						SWS_BICUBIC | SWS_ACCURATE_RND, nullptr, nullptr, nullptr);

					if (!scale)
					{
						reason = "no pixel conversion";
						return false;
					}

					// RGBA (full range sRGB) to BT.709 limited range.
					const int* bt709 = sws_getCoefficients(SWS_CS_ITU709);
					sws_setColorspaceDetails(scale, bt709, sourceFormat == AV_PIX_FMT_RGBA ? 1 : 0, bt709, 0, 0, 1 << 16, 1 << 16);
				}

				return true;
			}

			// H.264 / HEVC profile and level (ExportPreset Profile, Level). The context fields reach the
			// encoders that read them (Quick Sync, AMF, Media Foundation); NVENC and AMF also take
			// their own named options. Options an encoder does not have stay unused.
			void SetProfileAndLevel(const std::string& codec, AVDictionary*& options)
			{
				const auto& p = desc.Preset;
				const std::string profile = Swim::Replay::ExportVideoProfile(p);

				if (profile.empty())
				{
					return;
				}

				const bool h264 = p.Codec == "h264";

				if (h264)
				{
					video->profile = profile == "baseline" ? AV_PROFILE_H264_CONSTRAINED_BASELINE
						: profile == "main"				   ? AV_PROFILE_H264_MAIN
													   : AV_PROFILE_H264_HIGH;
				}
				else
				{
					video->profile = profile == "main10" ? AV_PROFILE_HEVC_MAIN_10 : AV_PROFILE_HEVC_MAIN;
				}

				if (codec.ends_with("_nvenc") || codec.ends_with("_amf"))
				{
					const bool amfBaseline = codec.ends_with("_amf") && profile == "baseline";
					av_dict_set(&options, "profile", amfBaseline ? "constrained_baseline" : profile.c_str(), 0);
				}

				if (!p.Level.empty())
				{
					// level_idc: H.264 is the level times 10 (4.1: 41), HEVC times 30 (5.1: 153).
					const double level = std::strtod(p.Level.c_str(), nullptr);
					video->level = static_cast<int>(std::lround(level * (h264 ? 10.0 : 30.0)));

					if (codec.ends_with("_nvenc"))
					{
						av_dict_set(&options, "level", p.Level.c_str(), 0);
					}
				}
			}

			void SetRateControl(const std::string& codec, AVDictionary*& options)
			{
				const auto& p = desc.Preset;
				using Swim::Replay::ExportRateControl;
				const std::string quality = std::to_string(p.Quality);
				const bool bitrate = p.RateControl != ExportRateControl::Quality;

				if (bitrate)
				{
					video->bit_rate = std::int64_t(p.BitrateKbps) * 1000;
					video->rc_max_rate = p.RateControl == ExportRateControl::Cbr
						? video->bit_rate
						: std::int64_t(std::max(p.MaxBitrateKbps, p.BitrateKbps)) * 1000;
					video->rc_buffer_size = static_cast<int>(std::min<std::int64_t>(video->rc_max_rate * 2, INT32_MAX));
				}

				if (codec.ends_with("_nvenc"))
				{
					av_dict_set(&options, "preset", "p5", 0);
					av_dict_set(&options, "tune", "hq", 0);
					av_dict_set(&options, "rc", p.RateControl == ExportRateControl::Cbr ? "cbr" : "vbr", 0);
					av_dict_set(&options, "multipass", p.RateControl == ExportRateControl::Vbr2Pass ? "fullres" : "disabled", 0);

					if (!bitrate)
					{
						av_dict_set(&options, "cq", quality.c_str(), 0);
						video->bit_rate = 0;
					}
				}
				else if (codec.ends_with("_qsv"))
				{
					av_dict_set(&options, "preset", "slower", 0);

					if (!bitrate)
					{
						video->global_quality = static_cast<int>(p.Quality);
					}
				}
				else if (codec.ends_with("_amf"))
				{
					av_dict_set(&options, "quality", "quality", 0);
					av_dict_set(&options, "rc", !bitrate ? "cqp" : p.RateControl == ExportRateControl::Cbr ? "cbr" : "vbr_peak", 0);

					if (!bitrate)
					{
						av_dict_set(&options, "qp_i", quality.c_str(), 0);
						av_dict_set(&options, "qp_p", quality.c_str(), 0);
						av_dict_set(&options, "qp_b", quality.c_str(), 0);
					}
				}
				else if (codec.ends_with("_mf"))
				{
					av_dict_set(&options, "hw_encoding", "1", 0);
					av_dict_set(&options, "rate_control",
						!bitrate									  ? "quality"
							: p.RateControl == ExportRateControl::Cbr ? "cbr"
																	  : "pc_vbr",
						0);

					if (!bitrate)
					{
						// Media Foundation quality is 0 (smallest) .. 100 (best).
						av_dict_set_int(&options, "quality", std::clamp(100 - int(p.Quality) * 2, 1, 100), 0);
					}
				}
				else if (codec == "libsvtav1")
				{
					av_dict_set(&options, "preset", "8", 0);

					if (!bitrate)
					{
						av_dict_set(&options, "crf", quality.c_str(), 0);
					}
				}
				else if (codec == "prores_ks")
				{
					av_dict_set(&options, "profile", p.Profile.empty() ? "hq" : p.Profile.c_str(), 0);
					video->bit_rate = 0;
				}
				else if (codec == "dnxhd")
				{
					av_dict_set(&options, "profile", ("dnxhr_" + (p.Profile.empty() ? std::string("hq") : p.Profile)).c_str(), 0);
					video->bit_rate = 0;
				}
				else if (codec == "ffv1")
				{
					av_dict_set(&options, "level", "3", 0);
					av_dict_set(&options, "slicecrc", "1", 0);
					video->bit_rate = 0;
				}
			}

			bool OpenAudio(std::string& error)
			{
				const auto& p = desc.Preset;
				std::string codecName = p.AudioCodec;

				if (codecName == "pcm")
				{
					codecName = p.Container == "mp4" ? "aac" : "pcm_s24le";

					if (p.Container == "mp4")
					{
						warnings.push_back("MP4 has no PCM audio: AAC instead");
					}
				}

				const AVCodec* codec = avcodec_find_encoder_by_name(codecName == "aac" ? "aac" : codecName.c_str());

				if (!codec)
				{
					error = "no " + codecName + " audio encoder in this build";
					return false;
				}

				audio = avcodec_alloc_context3(codec);
				audio->sample_rate = static_cast<int>(p.SampleRate);
				av_channel_layout_default(&audio->ch_layout, 2);
				audio->time_base = { 1, audio->sample_rate };
				audio->bit_rate = std::int64_t(p.AudioBitrateKbps) * 1000;
				audio->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL; // The native Opus encoder.
				const void* list = nullptr;
				int count = 0;
				avcodec_get_supported_config(audio, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0, &list, &count);
				audio->sample_fmt = list && count > 0 ? static_cast<const AVSampleFormat*>(list)[0] : AV_SAMPLE_FMT_FLTP;

				if (format->oformat->flags & AVFMT_GLOBALHEADER)
				{
					audio->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
				}

				int result = avcodec_open2(audio, codec, nullptr);

				if (result < 0)
				{
					error = "cannot open the " + codecName + " audio encoder: " + AvError(result);
					return false;
				}

				audioStream = avformat_new_stream(format, nullptr);
				avcodec_parameters_from_context(audioStream->codecpar, audio);
				audioStream->time_base = audio->time_base;

				AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
				result = swr_alloc_set_opts2(&resample, &audio->ch_layout, audio->sample_fmt, audio->sample_rate, &stereo,
					AV_SAMPLE_FMT_FLT, audio->sample_rate, 0, nullptr);

				if (result < 0 || swr_init(resample) < 0)
				{
					error = "cannot convert the audio";
					return false;
				}

				fifo = av_audio_fifo_alloc(audio->sample_fmt, audio->ch_layout.nb_channels, 4096);
				audioFrame = av_frame_alloc();
				return fifo && audioFrame;
			}

			// Encodes whole encoder frames from the FIFO (and, at the end, the short last one).
			bool DrainAudio(bool last, std::string& error)
			{
				const int size = audio->frame_size > 0 ? audio->frame_size : 1024;

				while (av_audio_fifo_size(fifo) >= size || (last && av_audio_fifo_size(fifo) > 0))
				{
					const int n = std::min(size, av_audio_fifo_size(fifo));
					av_frame_unref(audioFrame);
					audioFrame->nb_samples = n;
					audioFrame->format = audio->sample_fmt;
					audioFrame->sample_rate = audio->sample_rate;
					av_channel_layout_copy(&audioFrame->ch_layout, &audio->ch_layout);

					if (av_frame_get_buffer(audioFrame, 0) < 0 ||
						av_audio_fifo_read(fifo, reinterpret_cast<void**>(audioFrame->data), n) != n)
					{
						error = "audio buffer failed";
						return false;
					}

					audioFrame->pts = audioSamples;
					audioSamples += n;

					if (!Send(audio, audioStream, audioFrame, error))
					{
						return false;
					}
				}

				return true;
			}

			// One frame in (null: flush), every packet out to the file.
			bool Send(AVCodecContext* context, AVStream* stream, AVFrame* frame, std::string& error)
			{
				int result = avcodec_send_frame(context, frame);

				if (result < 0 && result != AVERROR_EOF)
				{
					error = "encoding failed: " + AvError(result);
					return false;
				}

				while (true)
				{
					result = avcodec_receive_packet(context, packet);

					if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
					{
						return true;
					}

					if (result < 0)
					{
						error = "encoding failed: " + AvError(result);
						return false;
					}

					av_packet_rescale_ts(packet, context->time_base, stream->time_base);
					packet->stream_index = stream->index;
					result = av_interleaved_write_frame(format, packet);

					if (result < 0)
					{
						error = "writing failed: " + AvError(result);
						return false;
					}
				}
			}

			VideoEncoderDesc desc;
			std::string name;
			std::vector<std::string> warnings;
			VideoPixelFormat input = VideoPixelFormat::Nv12;
			AVPixelFormat sourceFormat = AV_PIX_FMT_NV12;
			AVFormatContext* format = nullptr;
			AVCodecContext* video = nullptr;
			AVCodecContext* audio = nullptr;
			AVStream* videoStream = nullptr;
			AVStream* audioStream = nullptr;
			AVFrame* videoFrame = nullptr;
			AVFrame* audioFrame = nullptr;
			AVPacket* packet = nullptr;
			SwsContext* scale = nullptr;
			SwrContext* resample = nullptr;
			AVAudioFifo* fifo = nullptr;
			std::int64_t audioSamples = 0;
		};

	} // namespace

	std::unique_ptr<VideoEncoder> CreateFFmpegEncoder(const VideoEncoderDesc& desc, std::string& error)
	{
		av_log_set_level(AV_LOG_ERROR);
		auto encoder = std::make_unique<FFmpegEncoder>(desc);

		if (!encoder->Open(error))
		{
			return nullptr;
		}

		return encoder;
	}

	std::vector<std::string> FFmpegEncoders()
	{
		std::vector<std::string> names;

		for (const char* codec : { "h264", "hevc", "av1", "prores", "dnxhr", "ffv1" })
		{
			for (const Candidate& candidate : CandidatesFor(codec))
			{
				if (avcodec_find_encoder_by_name(candidate.Name))
				{
					names.push_back(candidate.Name);
				}
			}
		}

		return names;
	}

} // namespace Engine

#endif
