// Media Foundation: the encoders Windows and the GPU driver install (hardware H.264, HEVC and
// AV1 when the GPU has them, else Microsoft's software H.264/HEVC), written into MP4 with AAC
// audio by the sink writer. Nothing ships with the program: these are system components.
#include "Engine/Systems/Video/VideoEncoder.h"

#if defined(SWIM_VIDEO_MEDIA_FOUNDATION)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <codecapi.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>

namespace Engine
{

	namespace
	{

		using Microsoft::WRL::ComPtr;

		std::string Hr(const char* what, HRESULT hr)
		{
			char text[96];
			std::snprintf(text, sizeof(text), "%s failed (0x%08lX)", what, static_cast<unsigned long>(hr));
			return text;
		}

		// COM and Media Foundation for the calling thread, for the object's lifetime.
		struct MfScope
		{
			MfScope()
			{
				const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
				comOwned = SUCCEEDED(com);
				started = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
			}

			~MfScope()
			{
				if (started)
				{
					MFShutdown();
				}

				if (comOwned)
				{
					CoUninitialize();
				}
			}

			MfScope(const MfScope&) = delete;

			MfScope& operator=(const MfScope&) = delete;

			bool comOwned = false;
			bool started = false;
		};

		GUID CodecGuid(const std::string& codec)
		{
			if (codec == "hevc")
			{
				return MFVideoFormat_HEVC;
			}

			if (codec == "av1")
			{
				return MFVideoFormat_AV1;
			}

			return MFVideoFormat_H264;
		}

		// Encoders for codec from 8-bit NV12 (or 10-bit P010) input.
		UINT32 CountEncoders(const GUID& codec, bool tenBit, UINT32 flags)
		{
			MFT_REGISTER_TYPE_INFO input{ MFMediaType_Video, tenBit ? MFVideoFormat_P010 : MFVideoFormat_NV12 };
			MFT_REGISTER_TYPE_INFO output{ MFMediaType_Video, codec };
			IMFActivate** found = nullptr;
			UINT32 count = 0;

			if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, &input, &output, &found, &count)))
			{
				return 0;
			}

			for (UINT32 i = 0; i < count; ++i)
			{
				found[i]->Release();
			}

			CoTaskMemFree(found);
			return count;
		}

		// fps as a ratio (59.94 -> 60000/1001).
		std::array<UINT32, 2> FrameRate(double fps)
		{
			const double ntsc = fps * 1001.0 / 1000.0;

			if (std::abs(ntsc - std::round(ntsc)) < 1.0e-3 && std::abs(fps - std::round(fps)) > 1.0e-3)
			{
				return { static_cast<UINT32>(std::lround(ntsc) * 1000), 1001 };
			}

			UINT32 numerator = static_cast<UINT32>(std::lround(fps * 1000.0));
			UINT32 denominator = 1000;
			const UINT32 divisor = std::gcd(numerator, denominator);
			return { numerator / divisor, denominator / divisor };
		}

		void SetColour(IMFMediaType& type)
		{
			type.SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
			type.SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
			type.SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
			type.SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
		}

		class MediaFoundationEncoder final : public VideoEncoder
		{

		  public:
			explicit MediaFoundationEncoder(const VideoEncoderDesc& descValue) : desc(descValue), rate(FrameRate(descValue.Fps)) {}

			~MediaFoundationEncoder() override
			{
				writer.Reset();
				manager.Reset();
				device.Reset();
			}

			std::string GetName() const override { return name; }

			VideoPixelFormat GetInputFormat() const override { return tenBit ? VideoPixelFormat::P010 : VideoPixelFormat::Nv12; }

			std::vector<std::string> GetWarnings() const override { return warnings; }

			bool Open(std::string& error)
			{
				const auto& preset = desc.Preset;
				tenBit = preset.BitDepth == 10;

				if (!scope.started)
				{
					error = "Media Foundation is not available";
					return false;
				}

				const GUID codec = CodecGuid(preset.Codec);
				const bool hardware = preset.Encoder != "software";

				if (preset.Encoder == "hardware" && CountEncoders(codec, tenBit, MFT_ENUM_FLAG_HARDWARE) == 0)
				{
					error = "no hardware " + preset.Codec + (tenBit ? " 10-bit" : "") + " encoder on this machine";
					return false;
				}

				if (CountEncoders(codec, tenBit, MFT_ENUM_FLAG_ALL) == 0)
				{
					error = "no Media Foundation " + preset.Codec + (tenBit ? " 10-bit" : "") + " encoder on this machine";
					return false;
				}

				ComPtr<IMFAttributes> attributes;
				MFCreateAttributes(&attributes, 4);
				attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware ? TRUE : FALSE);
				attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
				attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);

				// Hardware encoders take their frames through a D3D11 device of their own.
				if (hardware)
				{
					const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };

					if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels,
							2, D3D11_SDK_VERSION, &device, nullptr, nullptr)))
					{
						ComPtr<ID3D10Multithread> multithread;

						if (SUCCEEDED(device.As(&multithread)))
						{
							multithread->SetMultithreadProtected(TRUE);
						}

						UINT token = 0;

						if (SUCCEEDED(MFCreateDXGIDeviceManager(&token, &manager)) && SUCCEEDED(manager->ResetDevice(device.Get(), token)))
						{
							attributes->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, manager.Get());
						}
					}
				}

				HRESULT hr = MFCreateSinkWriterFromURL(desc.Output.wstring().c_str(), nullptr, attributes.Get(), &writer);

				if (FAILED(hr))
				{
					error = Hr("creating the MP4 writer", hr) + " for " + desc.Output.string();
					return false;
				}

				const UINT32 bitrate = std::clamp<UINT32>(preset.BitrateKbps, 100, 800000) * 1000;
				ComPtr<IMFMediaType> output;
				MFCreateMediaType(&output);
				output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
				output->SetGUID(MF_MT_SUBTYPE, codec);
				output->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
				output->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
				MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, desc.Width, desc.Height);
				MFSetAttributeRatio(output.Get(), MF_MT_FRAME_RATE, rate[0], rate[1]);
				MFSetAttributeRatio(output.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
				SetColour(*output.Get());

				// Profile and level (ExportPreset Profile, Level); the level is left to the encoder when unset.
				const std::string profile = Swim::Replay::ExportVideoProfile(preset);
				const double level = preset.Level.empty() ? 0.0 : std::strtod(preset.Level.c_str(), nullptr);

				if (preset.Codec == "h264")
				{
					output->SetUINT32(MF_MT_MPEG2_PROFILE,
						profile == "baseline" ? eAVEncH264VProfile_ConstrainedBase
							: profile == "main"	? eAVEncH264VProfile_Main
												: eAVEncH264VProfile_High);

					if (level > 0.0)
					{
						// eAVEncH264VLevel values are the level times 10 (4.1: 41).
						output->SetUINT32(MF_MT_MPEG2_LEVEL, static_cast<UINT32>(std::lround(level * 10.0)));
					}
				}
				else if (preset.Codec == "hevc")
				{
					output->SetUINT32(
						MF_MT_MPEG2_PROFILE, profile == "main10" || tenBit ? eAVEncH265VProfile_Main_420_10 : eAVEncH265VProfile_Main_420_8);

					if (level > 0.0)
					{
						// eAVEncH265VLevel values are the level times 30 (5.1: 153).
						output->SetUINT32(MF_MT_MPEG2_LEVEL, static_cast<UINT32>(std::lround(level * 30.0)));
					}
				}

				hr = writer->AddStream(output.Get(), &videoStream);

				if (FAILED(hr))
				{
					error = Hr(("the " + preset.Codec + " stream").c_str(), hr);
					return false;
				}

				ComPtr<IMFMediaType> input;
				MFCreateMediaType(&input);
				input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
				input->SetGUID(MF_MT_SUBTYPE, tenBit ? MFVideoFormat_P010 : MFVideoFormat_NV12);
				input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
				input->SetUINT32(MF_MT_DEFAULT_STRIDE, desc.Width * (tenBit ? 2 : 1));
				MFSetAttributeSize(input.Get(), MF_MT_FRAME_SIZE, desc.Width, desc.Height);
				MFSetAttributeRatio(input.Get(), MF_MT_FRAME_RATE, rate[0], rate[1]);
				MFSetAttributeRatio(input.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
				SetColour(*input.Get());

				// Rate control and GOP, as encoder properties.
				ComPtr<IMFAttributes> config;
				MFCreateAttributes(&config, 6);
				UINT32 mode = eAVEncCommonRateControlMode_PeakConstrainedVBR;

				switch (preset.RateControl)
				{
				case Swim::Replay::ExportRateControl::Cbr:
					mode = eAVEncCommonRateControlMode_CBR;
					break;
				case Swim::Replay::ExportRateControl::Quality:
					mode = eAVEncCommonRateControlMode_Quality;
					config->SetUINT32(CODECAPI_AVEncCommonQuality, 100u - std::min(preset.Quality, 51u) * 100u / 51u);
					break;
				case Swim::Replay::ExportRateControl::Vbr2Pass:
					warnings.push_back("Media Foundation encodes in one pass: peak-constrained VBR instead of 2-pass");
					break;
				default:
					break;
				}

				config->SetUINT32(CODECAPI_AVEncCommonRateControlMode, mode);
				config->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, bitrate);
				config->SetUINT32(
					CODECAPI_AVEncCommonMaxBitRate, std::max(bitrate, std::clamp<UINT32>(preset.MaxBitrateKbps, 100, 800000) * 1000));
				config->SetUINT32(CODECAPI_AVEncCommonQualityVsSpeed, 100);
				config->SetUINT32(CODECAPI_AVEncMPVGOPSize,
					std::max<UINT32>(1, static_cast<UINT32>(std::lround(desc.Fps * std::max(preset.KeyframeSeconds, 1u)))));
				hr = writer->SetInputMediaType(videoStream, input.Get(), config.Get());

				if (FAILED(hr))
				{
					error = Hr(("the " + preset.Codec + (tenBit ? " 10-bit" : "") + " encoder input").c_str(), hr);
					return false;
				}

				if (desc.Audio && preset.AudioCodec != "none" && !OpenAudio(error))
				{
					return false;
				}

				hr = writer->BeginWriting();

				if (FAILED(hr))
				{
					error = Hr("starting the MP4 writer", hr);
					return false;
				}

				name = preset.Codec + " (" + EncoderName() + ")";
				return true;
			}

			bool WriteVideo(std::span<const std::byte> frame, std::uint64_t index, std::string& error) override
			{
				const LONGLONG time = Time(index);
				return Write(videoStream, frame, time, Time(index + 1) - time, error);
			}

			bool WriteAudio(std::span<const float> samples, std::string& error) override
			{
				if (audioStream == MAXDWORD || samples.empty())
				{
					return true;
				}

				pcm.resize(samples.size());

				for (std::size_t i = 0; i < samples.size(); ++i)
				{
					pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(samples[i], -1.0f, 1.0f) * 32767.0f));
				}

				const std::uint64_t frames = samples.size() / 2;
				const auto rateHz = desc.Preset.SampleRate;
				const LONGLONG time = static_cast<LONGLONG>(audioFrames * 10'000'000ull / rateHz);
				audioFrames += frames;
				const LONGLONG end = static_cast<LONGLONG>(audioFrames * 10'000'000ull / rateHz);
				return Write(audioStream, std::as_bytes(std::span(pcm)), time, end - time, error);
			}

			bool Finish(std::string& error) override
			{
				if (!writer)
				{
					return true;
				}

				const HRESULT hr = writer->Finalize();
				writer.Reset();

				if (FAILED(hr))
				{
					error = Hr("finishing the MP4", hr);
					return false;
				}

				return true;
			}

		  private:
			bool OpenAudio(std::string& error)
			{
				const auto& preset = desc.Preset;

				if (preset.AudioCodec != "aac")
				{
					warnings.push_back("MP4 through Media Foundation carries AAC audio, not " + preset.AudioCodec);
				}

				// The AAC encoder takes 96, 128, 160 or 192 kbps.
				const std::array<UINT32, 4> rates{ 12000, 16000, 20000, 24000 };
				const UINT32 wanted = preset.AudioBitrateKbps * 125;
				UINT32 bytes = rates.back();

				for (const UINT32 r : rates)
				{
					if (r >= wanted)
					{
						bytes = r;
						break;
					}
				}

				if (bytes != wanted)
				{
					warnings.push_back("AAC at " + std::to_string(bytes / 125) + " kbps (Media Foundation's nearest rate)");
				}

				ComPtr<IMFMediaType> output;
				MFCreateMediaType(&output);
				output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
				output->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
				output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
				output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, preset.SampleRate);
				output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
				output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytes);
				HRESULT hr = writer->AddStream(output.Get(), &audioStream);

				if (FAILED(hr))
				{
					audioStream = MAXDWORD;
					error = Hr("the AAC stream", hr);
					return false;
				}

				ComPtr<IMFMediaType> input;
				MFCreateMediaType(&input);
				input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
				input->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
				input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
				input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, preset.SampleRate);
				input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
				input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
				input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, preset.SampleRate * 4);
				hr = writer->SetInputMediaType(audioStream, input.Get(), nullptr);

				if (FAILED(hr))
				{
					audioStream = MAXDWORD;
					error = Hr("the AAC encoder input", hr);
					return false;
				}

				return true;
			}

			// The video encoder's friendly name ("NVIDIA HEVC Encoder MFT"...).
			std::string EncoderName() const
			{
				ComPtr<IMFSinkWriterEx> extended;

				if (FAILED(writer.As(&extended)))
				{
					return "Media Foundation";
				}

				for (DWORD i = 0;; ++i)
				{
					GUID category{};
					ComPtr<IMFTransform> transform;

					if (FAILED(extended->GetTransformForStream(videoStream, i, &category, &transform)))
					{
						break;
					}

					ComPtr<IMFAttributes> attributes;
					WCHAR* text = nullptr;
					UINT32 length = 0;

					if (category == MFT_CATEGORY_VIDEO_ENCODER && SUCCEEDED(transform->GetAttributes(&attributes)) &&
						SUCCEEDED(attributes->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &text, &length)))
					{
						const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
						std::string utf8(static_cast<std::size_t>(std::max(bytes, 0)), '\0');
						WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), utf8.data(), bytes, nullptr, nullptr);
						CoTaskMemFree(text);
						return utf8;
					}
				}

				return "Media Foundation";
			}

			LONGLONG Time(std::uint64_t frame) const
			{
				// 100 ns units: frame * denominator / numerator seconds.
				return static_cast<LONGLONG>((static_cast<long double>(frame) * rate[1] * 10'000'000.0L) / rate[0] + 0.5L);
			}

			bool Write(DWORD stream, std::span<const std::byte> bytes, LONGLONG time, LONGLONG duration, std::string& error)
			{
				ComPtr<IMFMediaBuffer> buffer;
				HRESULT hr = MFCreateMemoryBuffer(static_cast<DWORD>(bytes.size()), &buffer);
				BYTE* data = nullptr;

				if (SUCCEEDED(hr))
				{
					hr = buffer->Lock(&data, nullptr, nullptr);
				}

				if (SUCCEEDED(hr))
				{
					std::memcpy(data, bytes.data(), bytes.size());
					buffer->Unlock();
					buffer->SetCurrentLength(static_cast<DWORD>(bytes.size()));
				}

				ComPtr<IMFSample> sample;

				if (SUCCEEDED(hr))
				{
					hr = MFCreateSample(&sample);
				}

				if (SUCCEEDED(hr))
				{
					sample->AddBuffer(buffer.Get());
					sample->SetSampleTime(time);
					sample->SetSampleDuration(duration);
					hr = writer->WriteSample(stream, sample.Get());
				}

				if (FAILED(hr))
				{
					error = Hr(stream == videoStream ? "encoding a frame" : "encoding audio", hr);
					return false;
				}

				return true;
			}

			MfScope scope;
			VideoEncoderDesc desc;
			std::array<UINT32, 2> rate;
			bool tenBit = false;
			ComPtr<ID3D11Device> device;
			ComPtr<IMFDXGIDeviceManager> manager;
			ComPtr<IMFSinkWriter> writer;
			DWORD videoStream = MAXDWORD;
			DWORD audioStream = MAXDWORD;
			std::uint64_t audioFrames = 0;
			std::vector<std::int16_t> pcm;
			std::string name = "Media Foundation";
			std::vector<std::string> warnings;
		};

	} // namespace

	std::unique_ptr<VideoEncoder> CreateMediaFoundationEncoder(const VideoEncoderDesc& desc, std::string& error)
	{
		auto encoder = std::make_unique<MediaFoundationEncoder>(desc);

		if (!encoder->Open(error))
		{
			return nullptr;
		}

		return encoder;
	}

	std::vector<std::string> MediaFoundationEncoders()
	{
		MfScope scope;
		std::vector<std::string> names;

		if (!scope.started)
		{
			return names;
		}

		for (const char* codec : { "h264", "hevc", "av1" })
		{
			const GUID guid = CodecGuid(codec);

			if (CountEncoders(guid, false, MFT_ENUM_FLAG_HARDWARE) > 0)
			{
				names.push_back(std::string(codec) + " (hardware)");
			}
			else if (CountEncoders(guid, false, MFT_ENUM_FLAG_ALL) > 0)
			{
				names.push_back(std::string(codec) + " (software)");
			}
		}

		return names;
	}

} // namespace Engine

#endif
