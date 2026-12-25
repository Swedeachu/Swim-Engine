#include "Engine/Runtime/StartupFilm.h"

#if defined(_WIN32) && defined(SWIM_STARTUP_FILM)

	#include "Engine/Logging/Log.h"

	#include <windows.h>
	#include <d2d1_1.h>
	#include <d3d11_4.h>
	#include <dcomp.h>
	#include <dwrite.h>
	#include <dxgi1_2.h>
	#include <mfapi.h>
	#include <mfmediaengine.h>
	#include <shlwapi.h>
	#include <wrl/client.h>

	#include <algorithm>
	#include <atomic>
	#include <chrono>
	#include <cmath>
	#include <string>
	#include <string_view>
	#include <thread>

namespace Engine
{

	namespace
	{

		using Microsoft::WRL::ComPtr;

		// Media Foundation is absent from the N editions of Windows: found at run time.
		struct MediaLibrary
		{
			HMODULE Module = nullptr;
			decltype(&MFStartup) Startup = nullptr;
			decltype(&MFShutdown) Shutdown = nullptr;
			decltype(&MFCreateAttributes) CreateAttributes = nullptr;
			decltype(&MFCreateDXGIDeviceManager) CreateDeviceManager = nullptr;
			decltype(&MFCreateMFByteStreamOnStreamEx) CreateByteStream = nullptr;
			decltype(&MFCreateFile) OpenFile = nullptr;
			bool Started = false;

			bool Load()
			{
				Module = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

				if (!Module)
				{
					return false;
				}

				const auto find = [&](auto& function, const char* name)
				{
					function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(reinterpret_cast<void*>(GetProcAddress(Module, name)));
					return function != nullptr;
				};

				if (!find(Startup, "MFStartup") || !find(Shutdown, "MFShutdown") || !find(CreateAttributes, "MFCreateAttributes") ||
					!find(CreateDeviceManager, "MFCreateDXGIDeviceManager") || !find(CreateByteStream, "MFCreateMFByteStreamOnStreamEx") ||
					!find(OpenFile, "MFCreateFile"))
				{
					return false;
				}

				Started = SUCCEEDED(Startup(MF_VERSION, MFSTARTUP_FULL));
				return Started;
			}

			~MediaLibrary()
			{
				if (Started)
				{
					Shutdown();
				}
				// The library stays loaded: its worker threads may still be leaving it.
			}
		};

		// What the media engine tells us, from its own threads.
		class Notify final : public IMFMediaEngineNotify
		{

		  public:
			std::atomic<bool> Ended{ false };
			std::atomic<bool> Failed{ false };

			STDMETHODIMP QueryInterface(REFIID id, void** out) override
			{
				if (id == __uuidof(IUnknown) || id == __uuidof(IMFMediaEngineNotify))
				{
					*out = static_cast<IMFMediaEngineNotify*>(this);
					AddRef();
					return S_OK;
				}

				*out = nullptr;
				return E_NOINTERFACE;
			}

			STDMETHODIMP_(ULONG) AddRef() override { return ++references; }

			STDMETHODIMP_(ULONG) Release() override
			{
				const ULONG left = --references;

				if (!left)
				{
					delete this;
				}

				return left;
			}

			STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD) override
			{
				if (event == MF_MEDIA_ENGINE_EVENT_ENDED)
				{
					Ended = true;
				}
				else if (event == MF_MEDIA_ENGINE_EVENT_ERROR)
				{
					Failed = true;
				}

				return S_OK;
			}

		  private:
			std::atomic<ULONG> references{ 1 };
		};

		class WindowsFilm final : public StartupFilm
		{

		  public:
			WindowsFilm(std::filesystem::path path, std::vector<std::byte> bytes) : file(std::move(path)), film(std::move(bytes))
			{
				// The main thread is not reading its messages while it loads; without this Windows
				// covers the window with a frozen, whitened copy after five seconds.
				DisableProcessWindowsGhosting();
				thread = std::thread(
					[this]
					{
						const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
						const char* step = "the media library";
						const bool played = Run(step);

						if (!played && Logging::GetDebugLevel() >= 1)
						{
							Logging::WriteDeferred(Logging::Level::Debug, std::string("[Engine] No startup film: ") + step);
						}

						over = true;
						gone = true;

						if (com)
						{
							CoUninitialize();
						}
					});
			}

			~WindowsFilm() override
			{
				quit = true;
				thread.join();
			}

			void Show(StartupFilmDesc desc) override
			{
				window = static_cast<HWND>(desc.Window.Window);
				volume = std::clamp(desc.Volume, 0.0f, 1.0f);
				shown = true;
			}

			bool IsRunning() const override { return running; }

			void Cancel() override { quit = true; }

			// Graphics drivers and upscalers take seconds to load, and Windows loads one library at a time:
			// begun first, they would keep the film's own waiting behind a black window.
			void WaitUntilRunning() const override
			{
				for (const auto until = Clock::now() + std::chrono::seconds(4); !running && !gone && Clock::now() < until;)
				{
					MSG message;
					PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE); // Lets other threads' calls to the window through.
					Sleep(1);
				}
			}

			void SetSize(int, int, int, int) override {} // ClientSize asks the window.

			void SetLoaded() override { loaded = true; }

			void Skip() override { skip = loaded.load(); }

			bool IsOver() const override { return over; }

			void Reveal() override { reveal = true; }

			bool IsGone() const override { return gone; }

		  private:
			using Clock = std::chrono::steady_clock;

			bool Run(const char*& step)
			{
				MediaLibrary media;

				if (!media.Load())
				{
					return false;
				}

				// A small device on the default adapter (the display's), apart from the engine's.
				step = "the graphics device";
				ComPtr<ID3D11Device> device;
				ComPtr<ID3D11DeviceContext> context;
				const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;

				if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
				{
					return false;
				}

				ComPtr<ID3D11Multithread> threads;

				if (SUCCEEDED(device.As(&threads)))
				{
					threads->SetMultithreadProtected(TRUE);
				}

				ComPtr<IDXGIDevice> dxgi;

				if (SUCCEEDED(device.As(&dxgi)))
				{
					dxgi->SetGPUThreadPriority(7); // Before the frames the engine draws behind it.
				}

				UINT token = 0;
				ComPtr<IMFDXGIDeviceManager> manager;

				if (FAILED(media.CreateDeviceManager(&token, &manager)) || FAILED(manager->ResetDevice(device.Get(), token)))
				{
					return false;
				}

				step = "the media engine";
				ComPtr<IMFMediaEngineClassFactory> factory;
				ComPtr<IMFAttributes> attributes;
				ComPtr<IMFMediaEngine> engine;
				ComPtr<IMFMediaEngineEx> player;
				ComPtr<Notify> notify;
				notify.Attach(new Notify());

				if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
					FAILED(media.CreateAttributes(&attributes, 3)) || FAILED(attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify.Get())) ||
					FAILED(attributes->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager.Get())) ||
					FAILED(attributes->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM)) ||
					FAILED(factory->CreateInstance(0, attributes.Get(), &engine)) || FAILED(engine.As(&player)))
				{
					return false;
				}

				// However this function is left, the engine stops calling back before it is released.
				struct Closing
				{
					IMFMediaEngineEx* Player;
					~Closing() { Player->Shutdown(); }
				} closing{ player.Get() };

				step = "the film file";
				ComPtr<IMFByteStream> stream;

				if (film.empty())
				{
					media.OpenFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, file.c_str(), &stream);
				}
				else
				{
					ComPtr<IStream> memory;
					memory.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(film.data()), static_cast<UINT>(film.size())));
					film = {};

					if (memory)
					{
						media.CreateByteStream(memory.Get(), &stream);
					}
				}

				const BSTR name = SysAllocString(L"SwimEngine.mp4");
				player->SetPreload(MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC); // It gets ready while the window is made.
				const bool opened = stream && SUCCEEDED(player->SetSourceFromByteStream(stream.Get(), name));
				SysFreeString(name);

				// It begins now, unheard: until its first picture there is a window too.
				if (!opened || FAILED(player->SetVolume(0.0)) || FAILED(player->Play()))
				{
					return false;
				}

				const auto opening = Clock::now();

				step = "the window's composition";
				ComPtr<IDXGIAdapter> adapter;
				ComPtr<IDXGIFactory2> dxgiFactory;
				ComPtr<IDCompositionDevice> composition;
				ComPtr<IDCompositionTarget> target;
				ComPtr<IDCompositionVisual> visual;
				ComPtr<ID2D1Factory1> d2dFactory;
				ComPtr<ID2D1Device> d2dDevice;
				ComPtr<ID2D1DeviceContext> draw;
				ComPtr<IDWriteFactory> write;
				ComPtr<ID2D1SolidColorBrush> brush;

				if (!dxgi || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory))) ||
					FAILED(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition))) || FAILED(composition->CreateVisual(&visual)) ||
					FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&d2dFactory))) ||
					FAILED(d2dFactory->CreateDevice(dxgi.Get(), &d2dDevice)) ||
					FAILED(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &draw)))
				{
					return false;
				}

				DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write.GetAddressOf()));
				draw->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f), &brush);

				// All of the above is done beside the engine's own first steps. Now it needs the window.
				while (!shown)
				{
					if (quit)
					{
						return true;
					}

					Sleep(1);
				}

				const float early = std::chrono::duration<float>(Clock::now() - opening).count();
				player->SetVolume(volume);

				// The window took its time: from the beginning again.
				if (player->GetCurrentTime() > 0.25)
				{
					player->SetCurrentTime(0.0);
				}

				SIZE size = ClientSize();
				DXGI_SWAP_CHAIN_DESC1 desc{};
				desc.Width = static_cast<UINT>(size.cx);
				desc.Height = static_cast<UINT>(size.cy);
				desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
				desc.SampleDesc.Count = 1;
				desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
				desc.BufferCount = 2;
				desc.Scaling = DXGI_SCALING_STRETCH;
				desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
				desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
				ComPtr<IDXGISwapChain1> chain;

				// Topmost: above the engine's own swapchain, which appears in the same window later.
				if (FAILED(dxgiFactory->CreateSwapChainForComposition(device.Get(), &desc, nullptr, &chain)) ||
					FAILED(composition->CreateTargetForHwnd(window, TRUE, &target)) || FAILED(visual->SetContent(chain.Get())) ||
					FAILED(target->SetRoot(visual.Get())))
				{
					return false;
				}

				ComPtr<IDWriteTextFormat> format;
				step = "";
				ComPtr<ID3D11Texture2D> picture;
				ComPtr<ID2D1Bitmap1> bitmap;
				D2D1_SIZE_F pictureSize{};
				LONG formatHeight = 0;
				float black = 0.0f;		// How far the film has faded out.
				float cover = 1.0f;		// How much of the black still covers the engine.
				float hint = 0.0f;
				bool committed = false;
				auto before = Clock::now();
				const auto begin = before;
				// For the debug log: how smoothly it ran.
				int pictures = 0;
				float firstPicture = 0.0f;
				float longestGap = 0.0f;
				auto lastPicture = before;

				while (!quit)
				{
					const auto now = Clock::now();
					const float seconds = std::min(std::chrono::duration<float>(now - before).count(), 0.1f);
					before = now;

					if (notify->Failed)
					{
						step = "it cannot be decoded";
						return false;
					}

					// The next picture, when there is one.
					LONGLONG time = 0;

					if (!over && player->OnVideoStreamTick(&time) == S_OK)
					{
						if (!picture)
						{
							DWORD width = 0;
							DWORD height = 0;
							player->GetNativeVideoSize(&width, &height);
							D3D11_TEXTURE2D_DESC texture{};
							texture.Width = std::max<DWORD>(width, 1);
							texture.Height = std::max<DWORD>(height, 1);
							texture.MipLevels = texture.ArraySize = 1;
							texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
							texture.SampleDesc.Count = 1;
							texture.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
							ComPtr<IDXGISurface> surface;
							const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));

							if (FAILED(device->CreateTexture2D(&texture, nullptr, &picture)) || FAILED(picture.As(&surface)) ||
								FAILED(draw->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &bitmap)))
							{
								step = "its picture";
								return false;
							}

							pictureSize = D2D1::SizeF(static_cast<float>(width), static_cast<float>(height));
						}

						const RECT whole{ 0, 0, static_cast<LONG>(pictureSize.width), static_cast<LONG>(pictureSize.height) };
						const MFARGB none{};
						player->TransferVideoFrame(picture.Get(), nullptr, &whole, &none);
						firstPicture = pictures ? firstPicture : std::chrono::duration<float>(now - begin).count();
						longestGap = pictures ? std::max(longestGap, std::chrono::duration<float>(now - lastPicture).count()) : 0.0f;
						lastPicture = now;

						if (++pictures == 1 && Logging::GetDebugLevel() >= 2)
						{
							Logging::WriteDeferred(Logging::Level::Debug, "[Engine] Startup film: the first picture " + std::to_string(firstPicture) +
								" s after the window, begun " + std::to_string(early) + " s before it");
						}
					}

					running = pictures >= 3; // Sound too, by then.

					// Fades: a skip, the hint, and at the very end the black over the engine.
					if (skip && black < 1.0f)
					{
						black = std::min(1.0f, black + seconds / 0.30f);
						player->SetVolume(volume * (1.0f - black));
					}

					const bool ended = notify->Ended;

					if (!over && ((ended && loaded) || black >= 1.0f))
					{
						if (Logging::GetDebugLevel() >= 2)
						{
							Logging::WriteDeferred(Logging::Level::Debug, "[Engine] Startup film: " + std::to_string(pictures) + " pictures to " +
								std::to_string(player->GetCurrentTime()) + " s, first after " + std::to_string(firstPicture) + " s, longest gap " +
								std::to_string(longestGap) + " s" + (ended ? "" : ", skipped"));
						}

						player->Pause();
						black = 1.0f;
						over = true;
					}

					if (over && reveal)
					{
						cover -= seconds / 0.35f;

						if (cover <= 0.0f)
						{
							break;
						}
					}

					hint += ((!over && !skip && (loaded || ended) ? 1.0f : 0.0f) - hint) * std::min(1.0f, seconds * 5.0f);

					if (const SIZE current = ClientSize(); current.cx != size.cx || current.cy != size.cy)
					{
						draw->SetTarget(nullptr);

						if (FAILED(chain->ResizeBuffers(0, static_cast<UINT>(current.cx), static_cast<UINT>(current.cy), DXGI_FORMAT_UNKNOWN, 0)))
						{
							step = "the resized window";
							return false;
						}

						size = current;
					}

					ComPtr<IDXGISurface> back;
					ComPtr<ID2D1Bitmap1> canvas;
					const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
						D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

					if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&back))) || FAILED(draw->CreateBitmapFromDxgiSurface(back.Get(), &properties, &canvas)))
					{
						step = "the window's surface";
						return false;
					}

					const float width = static_cast<float>(size.cx);
					const float height = static_cast<float>(size.cy);
					draw->SetTarget(canvas.Get());
					draw->BeginDraw();
					draw->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, cover));

					if (bitmap && !over && !ended)
					{
						// Fill the window when that crops little, else keep bars.
						const float fill = std::max(width / pictureSize.width, height / pictureSize.height);
						const float fit = std::min(width / pictureSize.width, height / pictureSize.height);
						const float scale = fill < fit * 1.18f ? fill : fit;
						const float w = pictureSize.width * scale;
						const float h = pictureSize.height * scale;
						draw->DrawBitmap(bitmap.Get(), D2D1::RectF((width - w) * 0.5f, (height - h) * 0.5f, (width + w) * 0.5f, (height + h) * 0.5f),
							1.0f - black, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
					}

					if (hint > 0.01f && write && brush)
					{
						if (!format || formatHeight != size.cy)
						{
							format.Reset();
							write->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
								std::max(12.0f, height * 0.0185f), L"en-us", &format);
							formatHeight = size.cy;

							if (format)
							{
								format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
								format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
							}
						}

						const float pulse = 0.5f + 0.5f * std::sin(std::chrono::duration<float>(now - begin).count() * 3.0f);
						const std::wstring_view text = loaded ? L"Click to skip" : L"Loading";
						const float margin = height * 0.04f;

						if (format)
						{
							brush->SetOpacity(hint * (0.40f + 0.25f * pulse));
							draw->DrawText(text.data(), static_cast<UINT32>(text.size()), format.Get(), D2D1::RectF(0.0f, 0.0f, width - margin, height - margin), brush.Get());
						}
					}

					const HRESULT drawn = draw->EndDraw();
					draw->SetTarget(nullptr);

					if (FAILED(drawn) || FAILED(chain->Present(1, 0)))
					{
						step = "the graphics device was lost";
						return false;
					}

					if (!committed)
					{
						composition->Commit();
						committed = true;
					}
				}

				visual->SetContent(nullptr);
				target->SetRoot(nullptr);
				composition->Commit();
				composition->WaitForCommitCompletion();
				return true;
			}

			SIZE ClientSize() const
			{
				RECT rect{};
				GetClientRect(window, &rect);
				return { std::max<LONG>(rect.right - rect.left, 8), std::max<LONG>(rect.bottom - rect.top, 8) };
			}

			std::filesystem::path file;
			std::vector<std::byte> film; // Instead of the file.
			HWND window = nullptr;		 // From here to volume: once `shown`.
			float volume = 1.0f;
			std::atomic<bool> shown{ false };
			std::atomic<bool> running{ false };
			std::atomic<bool> loaded{ false };
			std::atomic<bool> skip{ false };
			std::atomic<bool> over{ false };
			std::atomic<bool> reveal{ false };
			std::atomic<bool> gone{ false };
			std::atomic<bool> quit{ false };
			std::thread thread;
		};

	} // namespace

	std::unique_ptr<StartupFilm> StartupFilm::Open(std::filesystem::path file, std::vector<std::byte> bytes)
	{
		return std::make_unique<WindowsFilm>(std::move(file), std::move(bytes));
	}

} // namespace Engine

#elif !defined(SWIM_STARTUP_FILM) // Linux: StartupFilmLinux.cpp.

namespace Engine
{

	std::unique_ptr<StartupFilm> StartupFilm::Open(std::filesystem::path, std::vector<std::byte>)
	{
		return nullptr;
	}

} // namespace Engine

#endif
