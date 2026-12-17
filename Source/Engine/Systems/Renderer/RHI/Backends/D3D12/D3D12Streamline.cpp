#include "Engine/Systems/Renderer/RHI/Backends/D3D12/D3D12Streamline.h"

#include "Engine/Systems/Renderer/RHI/Backends/D3D12/D3D12CommandList.h"

#if SWIM_WITH_STREAMLINE

	#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineCore.h"

namespace Swim::RhiD3D12
{

	namespace
	{

		class StreamlineDevice final : public RhiStreamline::CoreDevice
		{

		  public:

			using CoreDevice::CoreDevice;

		  protected:

			sl::Resource ToResource(Rhi::Texture& texture, Rhi::ResourceState state) override
			{
				auto& native = static_cast<D3D12Texture&>(texture);
				return sl::Resource(sl::ResourceType::eTex2d, native.GetResource(), nullptr, nullptr,
					static_cast<std::uint32_t>(ToD3D12ResourceState(state, false)));
			}

			sl::CommandBuffer* NativeList(Rhi::CommandList& commands) override
			{
				return reinterpret_cast<sl::CommandBuffer*>(static_cast<D3D12CommandList&>(commands).GetList());
			}

			void RestoreList(Rhi::CommandList& commands) override { static_cast<D3D12CommandList&>(commands).ForgetNativeState(); }

		};

	} // namespace

	std::unique_ptr<RhiStreamline::Device> AttachStreamline(
		const std::shared_ptr<RhiStreamline::Runtime>& runtime, D3D12DeviceState& state, const LUID& luid)
	{
		if (!runtime)
		{
			return nullptr;
		}

		{
			std::scoped_lock lock(runtime->Mutex);

			if (runtime->Attached)
			{
				return nullptr;
			}

			runtime->Attached = true;
		}

		auto& r = *runtime;
		LUID adapterLuid = luid;
		sl::AdapterInfo adapter{};
		adapter.deviceLUID = reinterpret_cast<std::uint8_t*>(&adapterLuid);
		adapter.deviceLUIDSizeInBytes = sizeof(LUID);

		if (r.IsFeatureSupported(sl::kFeatureDLSS, adapter) != sl::Result::eOk &&
			r.IsFeatureSupported(sl::kFeatureDLSS_G, adapter) != sl::Result::eOk &&
			r.IsFeatureSupported(sl::kFeatureReflex, adapter) != sl::Result::eOk)
		{
			std::scoped_lock lock(runtime->Mutex);
			runtime->Attached = false;
			return nullptr;
		}

		if (const auto result = r.SetD3DDevice(state.Device.Get()); result != sl::Result::eOk)
		{
			Engine::Logging::Write(Engine::Logging::Level::Warning, "[Streamline] The device was not accepted: " + RhiStreamline::Detail::Describe(result));
			std::scoped_lock lock(runtime->Mutex);
			runtime->Attached = false;
			return nullptr;
		}

		// Proxies: an upgraded interface is a new reference to Streamline's wrapper.
		ComPtr<ID3D12Device> device;
		state.Device.As(&device);
		ID3D12Device* hookedDevice = device.Get();
		hookedDevice->AddRef();

		if (r.UpgradeInterface(reinterpret_cast<void**>(&hookedDevice)) != sl::Result::eOk)
		{
			hookedDevice->Release();
			hookedDevice = device.Get();
			hookedDevice->AddRef();
		}

		ComPtr<IDXGIFactory2> factory;
		state.Factory.As(&factory);
		IDXGIFactory2* hookedFactory = factory.Get();
		hookedFactory->AddRef();

		if (r.UpgradeInterface(reinterpret_cast<void**>(&hookedFactory)) != sl::Result::eOk)
		{
			hookedFactory->Release();
			hookedFactory = factory.Get();
			hookedFactory->AddRef();
		}

		state.StreamlineDevice.Attach(hookedDevice);
		state.StreamlineFactory.Attach(hookedFactory);
		auto attached = std::make_unique<StreamlineDevice>(runtime);
		DXGI_ADAPTER_DESC1 desc{};
		std::string name = "this adapter";

		if (state.Adapter && SUCCEEDED(state.Adapter->GetDesc1(&desc)))
		{
			name.clear();

			for (const wchar_t* c = desc.Description; *c; ++c)
			{
				name.push_back(*c < 128 ? static_cast<char>(*c) : '?');
			}
		}

		attached->Start(adapter, name);

		if (!attached->Useful())
		{
			state.StreamlineFactory.Reset();
			state.StreamlineDevice.Reset();
			return nullptr;
		}

		return attached;
	}

} // namespace Swim::RhiD3D12

#else

namespace Swim::RhiD3D12
{

	std::unique_ptr<RhiStreamline::Device> AttachStreamline(const std::shared_ptr<RhiStreamline::Runtime>&, D3D12DeviceState&, const LUID&)
	{
		return nullptr;
	}

} // namespace Swim::RhiD3D12

#endif
