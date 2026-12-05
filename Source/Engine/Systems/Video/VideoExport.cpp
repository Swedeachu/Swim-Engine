#include "Engine/Systems/Video/VideoExport.h"

#include "Engine/Systems/Renderer/RenderGraph/RenderGraphTransfers.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"
#include "Engine/Systems/Video/VideoEncoder.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>

namespace Engine
{

	namespace R = Swim::Render;
	namespace S = Swim::Rhi;
	using Swim::Replay::ExportState;
	using Swim::Replay::ExportStatus;
	using Clock = std::chrono::steady_clock;

	namespace
	{

		struct ConvertConstants
		{
			std::uint32_t Size[4];
		};

		// A frame converted and on its way back to the CPU.
		struct PendingFrame
		{
			std::int64_t Frame = 0;
			R::GraphReadback Readback;
			std::uint32_t Slot = 0;
			std::size_t Bytes = 0;
		};

		// The last feature: converts the finished frame for the encoder and reads it back.
		class CaptureFeature final : public RenderFeature
		{

		  public:
			explicit CaptureFeature(RenderDevice& deviceValue) : device(deviceValue) {}

			std::string_view GetName() const override { return "Video export capture"; }

			RenderFeatureStage GetStage() const override { return RenderFeatureStage::AfterPostProcess; }

			int GetOrder() const override { return 1000000; } // After every display-referred feature.

			void Record(RenderFeatureContext& context) override
			{
				if (!Armed)
				{
					return;
				}

				const std::int64_t frame = *Armed;
				Armed.reset();
				const auto& view = context.View();

				if (view.Width != Width || view.Height != Height)
				{
					Error = "the frame rendered at " + std::to_string(view.Width) + " x " + std::to_string(view.Height) +
						", not the export's " + std::to_string(Width) + " x " + std::to_string(Height);
					return;
				}

				const std::size_t bytes = VideoFrameBytes(Format, Width, Height);
				S::BufferDesc desc;
				desc.Size = bytes;
				desc.Usage = S::BufferUsage::Storage | S::BufferUsage::TransferSource;
				desc.DebugName = "Export frame";
				auto& graph = context.Graph();
				const auto buffer = graph.CreateBuffer(desc);
				const std::uint32_t layout = Format == VideoPixelFormat::Nv12 ? 0u : Format == VideoPixelFormat::P010 ? 1u : 2u;
				const std::uint32_t groupsX = layout == 0u ? Width / 4u : layout == 1u ? Width / 2u : Width;
				const std::uint32_t groupsY = layout == 2u ? Height : Height / 2u;
				ConvertConstants constants{ { Width, Height, layout, 0u } };
				context.Compute("ExportConvert")
					.Texture("Color", context.Color())
					.WriteBuffer("Output", buffer)
					.Constants(constants)
					.Dispatch(groupsX, groupsY);
				PendingFrame pending;
				pending.Frame = frame;
				pending.Readback = R::AddBufferReadback(graph, "Export frame readback", buffer, 0, bytes);
				pending.Slot = device.GetFrameSlot();
				pending.Bytes = bytes;
				Pending.push_back(pending);
			}

			std::optional<std::int64_t> Armed;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			VideoPixelFormat Format = VideoPixelFormat::Nv12;
			std::deque<PendingFrame> Pending;
			std::string Error;

		  private:
			RenderDevice& device;
		};

		void Fail(ExportStatus& status, std::string error)
		{
			if (status.Error.empty())
			{
				status.Error = std::move(error);
			}
		}

	} // namespace

	struct VideoExport::State
	{
		VideoExportDesc Desc;

		// Main thread.
		Swim::Replay::ExportRequest Request;
		std::shared_ptr<CaptureFeature> Capture;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		std::int64_t Frames = 0;
		std::int64_t Frame = 0; // Next to render (negative: preroll).
		std::uint32_t Sample = 0;
		std::uint32_t Waits = 0;
		double LastTime = 0.0;
		bool First = true;
		bool Running = false;
		std::optional<std::array<std::uint32_t, 2>> SavedSceneSize;
		R::SubframeSettings SavedSubframes;
		std::optional<float> SavedParticleDelta;
		std::thread Worker;

		// Shared with the worker (under Mutex).
		mutable std::mutex Mutex;
		std::condition_variable Wake;
		ExportStatus Status;
		std::deque<std::pair<std::int64_t, std::vector<std::byte>>> Queue;
		bool EncoderReady = false;
		VideoPixelFormat Format = VideoPixelFormat::Nv12;
		bool NoMoreFrames = false;
		bool Abort = false;
		bool WorkerDone = false;
		bool CancelRequested = false;
		Clock::time_point Started;
		std::deque<std::pair<Clock::time_point, std::uint64_t>> Rate; // Recent (time, frames encoded).

		void Work(Swim::Replay::ExportRequest request, std::uint32_t width, std::uint32_t height)
		{
			std::string error;
			std::vector<float> audio;

			if (Desc.MixAudio && request.Preset.AudioCodec != "none")
			{
				audio = Desc.MixAudio(request, error);

				if (!error.empty())
				{
					std::lock_guard lock(Mutex);
					Status.Warnings.push_back("no audio: " + error);
					audio.clear();
				}
			}

			VideoEncoderDesc encoderDesc;
			encoderDesc.Preset = request.Preset;
			encoderDesc.Output = request.Output;
			encoderDesc.Width = width;
			encoderDesc.Height = height;
			encoderDesc.Fps = request.Preset.Fps;
			encoderDesc.Audio = !audio.empty();
			error.clear();
			auto encoder = CreateVideoEncoder(encoderDesc, error);

			{
				std::lock_guard lock(Mutex);

				if (!encoder)
				{
					Fail(Status, error.empty() ? "no encoder" : error);
					WorkerDone = true;
					return;
				}

				Status.Encoder = encoder->GetName();

				for (auto& warning : encoder->GetWarnings())
				{
					Status.Warnings.push_back(warning);
				}

				Format = encoder->GetInputFormat();
				EncoderReady = true;
			}

			const double fps = request.Preset.Fps;
			const std::uint32_t rate = request.Preset.SampleRate;
			const std::size_t audioFrames = audio.size() / 2;
			std::size_t audioWritten = 0;
			bool ok = true;

			// Audio up to a time, in about frame-sized pieces.
			const auto writeAudio = [&](double seconds)
			{
				const std::size_t until = std::min(audioFrames, static_cast<std::size_t>(std::llround(seconds * rate)));

				if (ok && until > audioWritten)
				{
					ok = encoder->WriteAudio(std::span(audio).subspan(audioWritten * 2, (until - audioWritten) * 2), error);
					audioWritten = until;
				}
			};

			while (ok)
			{
				std::pair<std::int64_t, std::vector<std::byte>> item;

				{
					std::unique_lock lock(Mutex);
					Wake.wait(lock,
						[&]
						{
							return Abort || NoMoreFrames || !Queue.empty();
						});

					if (Abort)
					{
						break;
					}

					if (Queue.empty())
					{
						break; // NoMoreFrames.
					}

					item = std::move(Queue.front());
					Queue.pop_front();
				}

				Wake.notify_all(); // Room in the queue.
				ok = encoder->WriteVideo(item.second, static_cast<std::uint64_t>(item.first), error);
				writeAudio((item.first + 1) / fps);
				std::lock_guard lock(Mutex);
				Status.Frame = static_cast<std::uint64_t>(item.first + 1);
				const auto now = Clock::now();
				Rate.emplace_back(now, Status.Frame);

				while (Rate.size() > 2 && now - Rate.front().first > std::chrono::seconds(3))
				{
					Rate.pop_front();
				}

				const double span = std::chrono::duration<double>(now - Rate.front().first).count();
				Status.Fps = span > 0.05 ? double(Rate.back().second - Rate.front().second) / span : Status.Fps;
				Status.Elapsed = std::chrono::duration<double>(now - Started).count();
				Status.Remaining = Status.Fps > 0.0 ? double(Status.Frames - Status.Frame) / Status.Fps : 0.0;
			}

			bool aborted = false;

			{
				std::lock_guard lock(Mutex);
				aborted = Abort;
			}

			if (ok && !aborted)
			{
				writeAudio(double(audioFrames) / rate);
				ok = encoder->Finish(error);
			}

			encoder.reset();
			std::lock_guard lock(Mutex);

			if (!ok)
			{
				Fail(Status, error);
			}

			WorkerDone = true;
		}

		// Reads back the converted frames whose frame slot records next (or all of them), oldest first.
		void Collect(bool all)
		{
			auto& device = Desc.Renderer->GetRenderDevice();
			const std::uint32_t next = (device.GetFrameSlot() + 1) % std::max(device.GetFramesInFlight(), 1u);

			while (!Capture->Pending.empty())
			{
				PendingFrame& pending = Capture->Pending.front();

				if (!all && pending.Slot != next)
				{
					break;
				}

				auto& executor = device.GetExecutor(pending.Slot);
				std::vector<std::byte> bytes(pending.Bytes);
				auto status = executor.TryReadback(pending.Readback.Buffer, bytes);

				if (status == S::ReadbackStatus::NotReady)
				{
					executor.Wait();
					status = executor.TryReadback(pending.Readback.Buffer, bytes);
				}

				const std::int64_t frame = pending.Frame;
				Capture->Pending.pop_front();
				std::lock_guard lock(Mutex);

				if (status != S::ReadbackStatus::Ready)
				{
					Fail(Status, "the pixels of frame " + std::to_string(frame) + " were lost (a GPU frame failed)");
					return;
				}

				Queue.emplace_back(frame, std::move(bytes));
				Wake.notify_all();
			}
		}

		void Restore()
		{
			auto& settings = Desc.Renderer->GetSettings();
			settings.Subframes = SavedSubframes;
			settings.ParticleDeltaTime = SavedParticleDelta;
			Desc.Renderer->SetSceneSize(SavedSceneSize);

			if (Capture)
			{
				Desc.Renderer->RemoveFeature(Capture.get());
				Capture.reset();
			}
		}

		void End(ExportState state)
		{
			{
				std::lock_guard lock(Mutex);
				Abort = Abort || state != ExportState::Done;
				NoMoreFrames = true;
			}

			Wake.notify_all();

			if (Worker.joinable())
			{
				Worker.join();
			}

			Restore();
			Running = false;
			ExportStatus finished;

			{
				std::lock_guard lock(Mutex);
				Status.State = !Status.Error.empty() ? ExportState::Failed : state;
				Status.Elapsed = std::chrono::duration<double>(Clock::now() - Started).count();
				Status.Remaining = 0.0;
				finished = Status;
			}

			if (finished.State != ExportState::Done && Request.Preset.Container != "png")
			{
				std::error_code ignored;
				std::filesystem::remove(Request.Output, ignored);
			}

			if (Desc.Finished)
			{
				Desc.Finished(finished);
			}
		}
	};

	VideoExport::VideoExport(VideoExportDesc desc) : state(std::make_shared<State>())
	{
		state->Desc = std::move(desc);
	}

	VideoExport::~VideoExport()
	{
		if (state->Running)
		{
			state->End(ExportState::Cancelled);
		}
	}

	std::vector<Swim::Replay::ExportPreset> VideoExport::GetPresets() const
	{
		return Swim::Replay::LoadExportPresets(state->Desc.PresetFolder);
	}

	std::vector<std::string> VideoExport::GetEncoders() const
	{
		return AvailableVideoEncoders();
	}

	std::string VideoExport::Start(const Swim::Replay::ExportRequest& request)
	{
		auto& s = *state;

		if (s.Running)
		{
			return "an export is running";
		}

		if (!s.Desc.Renderer || !s.Desc.Prepare)
		{
			return "the export has no renderer or Prepare callback";
		}

		const auto& preset = request.Preset;
		std::uint32_t width = preset.Width;
		std::uint32_t height = preset.Height;

		if (width == 0 || height == 0)
		{
			const auto view = s.Desc.ViewSize ? s.Desc.ViewSize() : std::array<std::uint32_t, 2>{ 1920, 1080 };
			width = view[0] & ~3u;
			height = view[1] & ~1u;
		}

		if (width < 16 || height < 16)
		{
			return "the export size is too small";
		}

		if (!(request.Range.End > request.Range.Start) || !(preset.Fps > 0.0))
		{
			return "the export range is empty";
		}

		if (request.Output.empty())
		{
			return "no output path";
		}

		std::error_code error;
		const auto folder = preset.Container == "png" ? request.Output : request.Output.parent_path();

		if (!folder.empty())
		{
			std::filesystem::create_directories(folder, error);
		}

		s.Request = request;
		s.Width = width;
		s.Height = height;
		s.Frames = std::max<std::int64_t>(
			1, static_cast<std::int64_t>(std::ceil((request.Range.End - request.Range.Start) * preset.Fps - 1.0e-6)));
		s.Frame = -static_cast<std::int64_t>(preset.PrerollFrames);
		s.Sample = 0;
		s.Waits = 0;
		s.First = true;
		s.LastTime = request.Range.Start + s.Frame / preset.Fps;

		{
			std::lock_guard lock(s.Mutex);
			s.Status = {};
			s.Status.State = ExportState::Preparing;
			s.Status.Frames = static_cast<std::uint64_t>(s.Frames);
			s.Status.Output = request.Output;
			s.Queue.clear();
			s.Rate.clear();
			s.EncoderReady = false;
			s.NoMoreFrames = false;
			s.Abort = false;
			s.WorkerDone = false;
			s.CancelRequested = false;
			s.Started = Clock::now();
		}

		auto& renderer = *s.Desc.Renderer;
		s.SavedSceneSize = renderer.GetSceneSize();
		s.SavedSubframes = renderer.GetSettings().Subframes;
		s.SavedParticleDelta = renderer.GetSettings().ParticleDeltaTime;
		s.Capture = std::make_shared<CaptureFeature>(renderer.GetRenderDevice());
		s.Capture->Width = width;
		s.Capture->Height = height;
		renderer.AddFeature(s.Capture);
		renderer.SetSceneSize(std::array<std::uint32_t, 2>{ width, height });
		s.Running = true;
		s.Worker = std::thread(
			[st = state.get(), request, width, height]
			{
				st->Work(request, width, height);
			});
		return {};
	}

	ExportStatus VideoExport::GetStatus() const
	{
		std::lock_guard lock(state->Mutex);
		auto status = state->Status;

		if (status.Running())
		{
			status.Elapsed = std::chrono::duration<double>(Clock::now() - state->Started).count();
		}

		return status;
	}

	void VideoExport::Cancel()
	{
		std::lock_guard lock(state->Mutex);
		state->CancelRequested = true;
	}

	bool VideoExport::IsRunning() const
	{
		return state->Running;
	}

	void VideoExport::Update()
	{
		auto& s = *state;

		if (!s.Running)
		{
			return;
		}

		bool cancel = false;
		bool failed = false;
		bool ready = false;
		bool workerDone = false;
		std::size_t queued = 0;

		{
			std::lock_guard lock(s.Mutex);
			cancel = s.CancelRequested;
			failed = !s.Status.Error.empty();
			ready = s.EncoderReady;
			workerDone = s.WorkerDone;
			queued = s.Queue.size();

			if (!s.Capture->Error.empty())
			{
				Fail(s.Status, s.Capture->Error);
				failed = true;
			}
		}

		if (cancel || failed || (workerDone && !ready))
		{
			s.End(cancel ? ExportState::Cancelled : ExportState::Failed);
			return;
		}

		auto& renderer = *s.Desc.Renderer;
		auto& settings = renderer.GetSettings();

		// The armed frame did not render (a skipped frame): it renders again as it is.
		if (s.Capture->Armed)
		{
			return;
		}

		const bool rendered = s.Frame >= s.Frames;
		s.Collect(rendered);

		if (rendered)
		{
			// Every frame is converted: the worker finishes the file.
			settings.Subframes = {};

			if (s.Capture->Pending.empty())
			{
				bool done = false;

				{
					std::lock_guard lock(s.Mutex);
					s.NoMoreFrames = true;
					s.Status.State = ExportState::Finishing;
					done = s.WorkerDone;
				}

				s.Wake.notify_all();

				if (done)
				{
					s.End(ExportState::Done);
				}
			}

			return;
		}

		{
			std::lock_guard lock(s.Mutex);

			if (ready)
			{
				s.Status.State = ExportState::Rendering;
				s.Capture->Format = s.Format;
			}
		}

		// Not before the encoder knows its input, and not past the queue.
		if (!ready || queued + s.Capture->Pending.size() >= s.Desc.QueueFrames)
		{
			settings.Subframes = {};
			s.Sample = 0; // A sum interrupted between samples starts over.
			return;
		}

		const auto& preset = s.Request.Preset;
		const bool preroll = s.Frame < 0;
		const std::uint32_t samples = preroll ? 1u : std::clamp(preset.Samples, 1u, 64u);
		// Samples spread over the shutter, centred on the frame's time.
		const double shutter = std::clamp(double(preset.Shutter), 0.0, 360.0) / 360.0;
		const double offset = samples > 1 ? shutter * ((s.Sample + 0.5) / samples - 0.5) : 0.0;
		VideoExportFrame frame;
		frame.Time = s.Request.Range.Start + (double(s.Frame) + offset) / preset.Fps;
		frame.Delta = s.First ? 1.0 / preset.Fps : frame.Time - s.LastTime;
		frame.Frame = s.Frame;
		frame.Sample = s.Sample;
		frame.Samples = samples;
		frame.Width = s.Width;
		frame.Height = s.Height;
		frame.First = s.First;

		if (!s.Desc.Prepare(frame, s.Request))
		{
			settings.Subframes = {};
			s.Sample = 0;

			if (++s.Waits > s.Desc.TimeoutFrames)
			{
				std::lock_guard lock(s.Mutex);
				Fail(s.Status, "the frame at " + std::to_string(frame.Time) + " s was never ready");
			}

			return;
		}

		s.Waits = 0;
		s.First = false;
		s.LastTime = frame.Time;
		settings.Subframes.Count = samples;
		settings.Subframes.Index = s.Sample;
		settings.ParticleDeltaTime = static_cast<float>(std::max(frame.Delta, 0.0));

		if (!preroll && s.Sample + 1 == samples)
		{
			s.Capture->Armed = s.Frame;
		}

		if (++s.Sample >= samples)
		{
			s.Sample = 0;
			++s.Frame;
		}
	}

} // namespace Engine
