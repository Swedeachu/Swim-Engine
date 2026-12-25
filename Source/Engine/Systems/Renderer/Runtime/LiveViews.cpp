#include "Engine/Systems/Renderer/Runtime/LiveViews.h"

#include "Engine/Logging/Log.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace Engine
{

	namespace S = Swim::Rhi;
	namespace R = Swim::Render;

	namespace
	{

		// Extractions a retired picture outlives: the materials showing it are rewritten before
		// the next one, and the frame extracted now still draws with the old rows.
		constexpr std::uint64_t RetireFrames = 3;

		std::uint32_t NextGeneration()
		{
			static std::atomic<std::uint32_t> next{ 1 };
			return next.fetch_add(1);
		}

		bool Finite(const std::array<float, 3>& v)
		{
			return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
		}

		LiveViewDesc Sanitized(LiveViewDesc desc)
		{
			desc.Width = std::clamp(desc.Width, 16u, LiveViews::MaxSize);
			desc.Height = std::clamp(desc.Height, 16u, LiveViews::MaxSize);
			desc.Supersample = std::clamp(desc.Supersample, 1u, 3u);
			desc.Interval = std::max(desc.Interval, 1u);
			desc.ShadowResolution = desc.ShadowResolution >= 2048 ? 2048u : (desc.ShadowResolution >= 1024 ? 1024u : 512u);
			desc.ExposureCompensation = std::isfinite(desc.ExposureCompensation) ? std::clamp(desc.ExposureCompensation, -8.0f, 8.0f) : 0.0f;
			return desc;
		}

	} // namespace

	struct LiveViews::View
	{
		LiveViewHandle Handle;
		LiveViewDesc Desc;
		std::optional<LiveViewCamera> Camera;
		std::unique_ptr<Target> Current;		 // The picture shown.
		std::unique_ptr<Target> Next;			 // The one being made (the first, or after a resize).
		std::unique_ptr<R::PostProcessor> Post; // Its own exposure.
		// Written by the frame that draws the view; behind a pointer so it stays put.
		std::unique_ptr<double> LastTime = std::make_unique<double>(-1.0);
		std::uint64_t LastFrame = 0;
		std::uint64_t Pictures = 0;
		bool Cut = true;
		bool Failed = false; // Its GPU objects could not be made: not tried again before a resize.
	};

	struct LiveViews::Retired
	{
		std::unique_ptr<Target> Picture;
		std::unique_ptr<R::PostProcessor> Post;
		std::unique_ptr<double> LastTime;
		std::uint64_t After = 0;
		S::TimelinePoint LastUse{};
		bool Released = false;
	};

	LiveViews::LiveViews(S::Device& deviceValue, R::BindlessResourceTable& table, R::PostProcessorDesc post)
		: device(deviceValue), bindless(table), postDesc(std::move(post))
	{
	}

	LiveViews::~LiveViews()
	{
		// The renderer waited for the GPU.
		for (auto& view : views)
		{
			for (auto* target : { view ? view->Current.get() : nullptr, view ? view->Next.get() : nullptr })
			{
				if (target)
				{
					bindless.Release(target->Handle);
				}
			}
		}

		for (auto& entry : retired)
		{
			if (entry->Picture && !entry->Released)
			{
				bindless.Release(entry->Picture->Handle);
			}
		}

		if (sampler)
		{
			bindless.Release(samplerHandle);
		}

		bindless.Collect();
	}

	LiveViews::View* LiveViews::Find(LiveViewHandle view) const
	{
		if (view.Index >= views.size() || !views[view.Index] || views[view.Index]->Handle != view)
		{
			return nullptr;
		}

		return views[view.Index].get();
	}

	LiveViewHandle LiveViews::Create(const LiveViewDesc& desc)
	{
		auto view = std::make_unique<View>();
		view->Desc = Sanitized(desc);
		auto slot = std::find(views.begin(), views.end(), nullptr);

		if (slot == views.end())
		{
			slot = views.insert(views.end(), nullptr);
		}

		view->Handle = { static_cast<std::uint32_t>(slot - views.begin()), NextGeneration() };
		*slot = std::move(view);
		return (*slot)->Handle;
	}

	bool LiveViews::Destroy(LiveViewHandle handle)
	{
		auto* view = Find(handle);

		if (!view)
		{
			return false;
		}

		auto entry = std::make_unique<Retired>();
		entry->Post = std::move(view->Post);
		entry->LastTime = std::move(view->LastTime);
		entry->After = frame + RetireFrames;
		retired.push_back(std::move(entry));
		Retire(std::move(view->Current));
		Retire(std::move(view->Next));
		views[handle.Index].reset();
		++generation;

		while (!views.empty() && !views.back())
		{
			views.pop_back();
		}

		return true;
	}

	void LiveViews::Retire(std::unique_ptr<Target> target)
	{
		if (!target)
		{
			return;
		}

		auto entry = std::make_unique<Retired>();
		entry->Picture = std::move(target);
		entry->After = frame + RetireFrames;
		retired.push_back(std::move(entry));
	}

	void LiveViews::SetCamera(LiveViewHandle handle, const LiveViewCamera& camera, bool cut)
	{
		auto* view = Find(handle);

		if (!view)
		{
			return;
		}

		const auto& d = camera.Direction;
		const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);

		if (!Finite(camera.Position) || !Finite(camera.Up) || !std::isfinite(length) || length < 1.0e-6f || !std::isfinite(camera.VerticalFov) ||
			!std::isfinite(camera.Near) || !std::isfinite(camera.Far))
		{
			return; // Unusable: the view stays where it was.
		}

		LiveViewCamera next = camera;
		next.Direction = { d[0] / length, d[1] / length, d[2] / length };
		next.VerticalFov = std::clamp(camera.VerticalFov, 0.01f, 2.8f);
		next.Near = std::max(camera.Near, 0.001f);
		next.Far = std::max(camera.Far, next.Near * 2.0f);
		view->Camera = next;
		view->Cut |= cut;
	}

	void LiveViews::SetEnabled(LiveViewHandle handle, bool enabled)
	{
		if (auto* view = Find(handle))
		{
			view->Desc.Enabled = enabled;
		}
	}

	void LiveViews::SetInterval(LiveViewHandle handle, std::uint32_t frames)
	{
		if (auto* view = Find(handle))
		{
			view->Desc.Interval = std::max(frames, 1u);
		}
	}

	void LiveViews::Resize(LiveViewHandle handle, std::uint32_t width, std::uint32_t height)
	{
		if (auto* view = Find(handle))
		{
			auto desc = view->Desc;
			desc.Width = width;
			desc.Height = height;
			desc = Sanitized(desc);
			view->Failed &= desc.Width == view->Desc.Width && desc.Height == view->Desc.Height;
			view->Desc = desc; // Extract makes the new target.
		}
	}

	LiveViews::Shown LiveViews::Resolve(LiveViewHandle handle) const
	{
		const auto* view = Find(handle);

		if (!view || !view->Current)
		{
			return {};
		}

		return { bindless.GetIndex(view->Current->Handle), bindless.GetIndex(samplerHandle) };
	}

	LiveViewImage LiveViews::GetImage(LiveViewHandle handle) const
	{
		LiveViewImage image;
		const auto* view = Find(handle);

		if (!view)
		{
			return image;
		}

		const auto resolved = Resolve(handle);
		image.Texture = resolved.Texture;
		image.Sampler = resolved.Sampler;
		image.Width = view->Current ? view->Current->Width : view->Desc.Width;
		image.Height = view->Current ? view->Current->Height : view->Desc.Height;
		image.Ready = view->Current != nullptr;
		return image;
	}

	std::vector<LiveViewInfo> LiveViews::List() const
	{
		std::vector<LiveViewInfo> list;

		for (const auto& view : views)
		{
			if (view)
			{
				list.push_back({ view->Handle, view->Desc.Name, view->Desc.Width, view->Desc.Height, view->Desc.Interval, view->Pictures,
					view->Desc.Enabled, view->Current != nullptr });
			}
		}

		return list;
	}

	std::unique_ptr<LiveViews::Target> LiveViews::MakeTarget(const View& view)
	{
		if (!sampler)
		{
			// Clamped, so a screen's edge never shows the opposite one, and anisotropic: boards
			// are mostly seen from the side.
			S::SamplerDesc desc{};
			desc.AddressU = desc.AddressV = desc.AddressW = S::SamplerAddressMode::ClampToEdge;
			desc.EnableAnisotropy = true;
			desc.MaxAnisotropy = 8.0f;
			desc.DebugName = "Live view sampler";
			sampler = device.CreateSampler(desc);

			if (!sampler)
			{
				desc.EnableAnisotropy = false;
				sampler = device.CreateSampler(desc);
			}

			const auto handle = sampler ? bindless.TryRegisterSampler(*sampler) : std::nullopt;

			if (!handle)
			{
				sampler.reset();
				return nullptr;
			}

			samplerHandle = *handle;
		}

		auto target = std::make_unique<Target>();
		target->Width = view.Desc.Width;
		target->Height = view.Desc.Height;

		while (std::max(target->Width, target->Height) >> target->Mips >= 4)
		{
			++target->Mips;
		}

		S::TextureDesc textureDesc;
		textureDesc.Extent = { target->Width, target->Height, 1 };
		textureDesc.PixelFormat = S::Format::RGBA16Float;
		textureDesc.Usage = S::TextureUsage::Sampled | S::TextureUsage::TransferDestination;
		textureDesc.MipLevels = target->Mips;
		textureDesc.DebugName = view.Desc.Name;
		target->Texture = device.CreateTexture(textureDesc);

		if (!target->Texture)
		{
			return nullptr;
		}

		S::TextureViewDesc viewDesc;
		viewDesc.PixelFormat = textureDesc.PixelFormat;
		viewDesc.MipLevelCount = target->Mips;
		viewDesc.DebugName = view.Desc.Name;
		target->View = device.CreateTextureView(*target->Texture, viewDesc);
		const auto handle = target->View ? bindless.TryRegisterTexture(*target->View) : std::nullopt;

		if (!handle)
		{
			return nullptr;
		}

		target->Handle = *handle;
		return target;
	}

	void LiveViews::CollectRetired(const S::TimelinePoint& lastCompletion)
	{
		bool collected = false;

		for (auto& entry : retired)
		{
			if (!entry->Released && frame >= entry->After)
			{
				entry->Released = true;
				entry->LastUse = lastCompletion;

				if (entry->Picture)
				{
					bindless.Release(entry->Picture->Handle, lastCompletion);
				}
			}
			else if (entry->Released && (!entry->LastUse.Semaphore || entry->LastUse.Semaphore->GetCompletedValue() >= entry->LastUse.Value))
			{
				if (!collected)
				{
					bindless.Collect(); // The descriptor goes back to the fallback before its view goes.
					collected = true;
				}

				entry.reset();
			}
		}

		std::erase(retired, nullptr);
	}

	void LiveViews::Extract(const S::TimelinePoint& lastCompletion, bool shadows)
	{
		shown.clear();

		if (views.empty() && retired.empty() && !job)
		{
			return;
		}

		++frame;

		if (job)
		{
			if (auto* view = Find(job->View); view && job->Committed)
			{
				view->LastFrame = frame;
				++view->Pictures;

				if (view->Next.get() == job->Output)
				{
					Retire(std::move(view->Current));
					view->Current = std::move(view->Next);
					++generation;
				}

				job->Output->Written = true;
			}
			else if (view)
			{
				view->Cut |= job->Cut; // Never drawn: its exposure still starts over.
			}

			job.reset();
		}

		CollectRetired(lastCompletion);
		View* due = nullptr;
		std::uint64_t dueWait = 0;

		for (auto& entry : views)
		{
			if (!entry)
			{
				continue;
			}

			View& view = *entry;
			const Target* latest = view.Next ? view.Next.get() : view.Current.get();

			if (view.Desc.Enabled && view.Camera && !view.Failed && (!latest || latest->Width != view.Desc.Width || latest->Height != view.Desc.Height))
			{
				Retire(std::move(view.Next));
				view.Next = MakeTarget(view);

				if (view.Next && !view.Post)
				{
					auto desc = postDesc;
					desc.DebugName = "Live view post";
					view.Post = std::make_unique<R::PostProcessor>(device, desc);
				}

				if (!view.Next)
				{
					view.Failed = true;
					Logging::Write(Logging::Level::Warning, "[Render] Live view '" + view.Desc.Name + "' has no texture; it stays black");
				}
			}

			if (view.Current)
			{
				shown.push_back(view.Current.get());
			}

			if (!view.Desc.Enabled || !view.Camera || !view.Post || (!view.Next && !view.Current))
			{
				continue;
			}

			// Never drawn first, then a cut, then whoever waited longest past its interval.
			const std::uint64_t since = frame - view.LastFrame;

			if (view.Current && !view.Cut && since < view.Desc.Interval)
			{
				continue;
			}

			const std::uint64_t wait = 1 + since + (view.Current ? 0u : 1u << 30) + (view.Cut ? 1u << 20 : 0u);

			if (wait > dueWait)
			{
				due = &view;
				dueWait = wait;
			}
		}

		if (!due)
		{
			return;
		}

		Job next;
		next.View = due->Handle;
		next.Desc = due->Desc;
		next.Camera = *due->Camera;
		next.Output = due->Next ? due->Next.get() : due->Current.get();
		next.Post = due->Post.get();
		next.LastTime = due->LastTime.get();
		next.Cut = std::exchange(due->Cut, false);
		next.ShadowsOn = due->Desc.Shadows && shadows;
		job = std::move(next);
	}

	LiveViews* GetLiveViews(const RenderServices* services)
	{
		return services && services->Renderer ? &services->Renderer->GetLiveViews() : nullptr;
	}

} // namespace Engine
