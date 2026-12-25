#include "Engine/Runtime/StartupFilm.h"

// The Linux player: FFmpeg decodes, miniaudio plays the sound, and the picture goes to a layer of
// our own above the engine's window: a child window on X11, a subsurface on Wayland. Both libraries
// are found at run time, as SDL does, so the program still starts without them.
#if defined(__linux__) && defined(SWIM_STARTUP_FILM)

	#include "Engine/Logging/Log.h"
	#include "Engine/Platform/MappedFile.h"

	#include <X11/Xlib.h>
	#include <X11/Xutil.h>
	#include <X11/extensions/XShm.h>
	#include <dlfcn.h>
	#include <fcntl.h>
	#include <ft2build.h>
	#include <miniaudio.h>
	#include <sys/ipc.h>
	#include <sys/mman.h>
	#include <sys/shm.h>
	#include <unistd.h>
	#include FT_FREETYPE_H

extern "C"
{
	#include <libavcodec/avcodec.h>
	#include <libavformat/avformat.h>
	#include <libavutil/imgutils.h>
	#include <libavutil/opt.h>
	#include <libswresample/swresample.h>
	#include <libswscale/swscale.h>
}

	#include <algorithm>
	#include <array>
	#include <atomic>
	#include <chrono>
	#include <cmath>
	#include <cstdlib>
	#include <cstring>
	#include <span>
	#include <string>
	#include <thread>
	#include <vector>

namespace Engine
{

	namespace
	{

		// A picture in memory, blue first, four bytes a pixel.
		struct Canvas
		{
			std::uint8_t* Pixels = nullptr;
			int Width = 0;
			int Height = 0;
			int Stride = 0;
		};

		class Surface
		{

		  public:
			virtual ~Surface() = default;

			// Follows the window's size (pixels, and the desktop's units).
			virtual Canvas Begin(int width, int height, int logicalWidth, int logicalHeight) = 0;

			virtual void Show() = 0;

			// Whether it can let the engine's picture through.
			virtual bool SeeThrough() const = 0;
		};

		// Symbols of a library that may be absent.
		class Library
		{

		  public:
			explicit Library(const char* name) : handle(dlopen(name, RTLD_NOW | RTLD_LOCAL)) {}

			explicit operator bool() const { return handle && !missing; }

			template <typename T>
			void Find(T& pointer, const char* name)
			{
				pointer = handle ? reinterpret_cast<T>(dlsym(handle, name)) : nullptr;
				missing = missing || !pointer;
			}

		  private:
			void* handle; // Kept for the life of the program.
			bool missing = false;
		};

		class X11Surface final : public Surface
		{

		  public:
			explicit X11Surface(::Window parentWindow) : x("libX11.so.6"), ext("libXext.so.6"), parent(parentWindow)
			{
	#define SWIM_FIND(library, name) library.Find(name, #name)
				SWIM_FIND(x, XOpenDisplay);
				SWIM_FIND(x, XCloseDisplay);
				SWIM_FIND(x, XGetWindowAttributes);
				SWIM_FIND(x, XCreateWindow);
				SWIM_FIND(x, XDestroyWindow);
				SWIM_FIND(x, XMapRaised);
				SWIM_FIND(x, XMoveResizeWindow);
				SWIM_FIND(x, XCreateGC);
				SWIM_FIND(x, XFreeGC);
				SWIM_FIND(x, XCreateImage);
				SWIM_FIND(x, XPutImage);
				SWIM_FIND(x, XSync);
				SWIM_FIND(ext, XShmQueryExtension);
				SWIM_FIND(ext, XShmCreateImage);
				SWIM_FIND(ext, XShmAttach);
				SWIM_FIND(ext, XShmDetach);
				SWIM_FIND(ext, XShmPutImage);
	#undef SWIM_FIND

				// A connection of our own: nothing is shared with SDL's.
				if (x && ext)
				{
					display = XOpenDisplay(nullptr);
				}

				XWindowAttributes window{};

				if (display && XGetWindowAttributes(display, parent, &window) && window.depth >= 24)
				{
					visual = window.visual;
					depth = window.depth;
					XSetWindowAttributes attributes{};
					attributes.background_pixel = depth == 32 ? 0xff000000ul : 0ul;
					attributes.colormap = window.colormap;
					// Without an event mask, clicks and keys go on to the engine's window.
					child = XCreateWindow(display, parent, 0, 0, static_cast<unsigned>(std::max(window.width, 8)), static_cast<unsigned>(std::max(window.height, 8)), 0, depth,
						InputOutput, visual, CWBackPixel | CWBorderPixel | CWColormap, &attributes);
					context = XCreateGC(display, child, 0, nullptr);
					const char* where = std::getenv("DISPLAY");
					shared = where && (where[0] == ':' || std::strncmp(where, "unix:", 5) == 0) && XShmQueryExtension(display);
					XMapRaised(display, child);
				}
			}

			~X11Surface() override
			{
				Release();

				if (child)
				{
					XFreeGC(display, context);
					XDestroyWindow(display, child);
					XSync(display, False);
				}

				if (display)
				{
					XCloseDisplay(display);
				}
			}

			bool IsReady() const { return child != 0; }

			Canvas Begin(int, int, int, int) override
			{
				XWindowAttributes window{};
				XGetWindowAttributes(display, parent, &window);
				const int width = std::max(window.width, 8);
				const int height = std::max(window.height, 8);

				if (!image || image->width != width || image->height != height)
				{
					Release();
					XMoveResizeWindow(display, child, 0, 0, static_cast<unsigned>(width), static_cast<unsigned>(height));

					if (shared)
					{
						image = XShmCreateImage(display, visual, static_cast<unsigned>(depth), ZPixmap, nullptr, &segment, static_cast<unsigned>(width), static_cast<unsigned>(height));
						segment.shmid = image ? shmget(IPC_PRIVATE, static_cast<std::size_t>(image->bytes_per_line) * static_cast<std::size_t>(height), IPC_CREAT | 0600) : -1;
						void* memory = segment.shmid >= 0 ? shmat(segment.shmid, nullptr, 0) : reinterpret_cast<void*>(-1);

						if (memory != reinterpret_cast<void*>(-1))
						{
							segment.shmaddr = image->data = static_cast<char*>(memory);
							segment.readOnly = False;
							XShmAttach(display, &segment);
							XSync(display, False);
							shmctl(segment.shmid, IPC_RMID, nullptr); // Goes with its last user.
						}
						else
						{
							if (segment.shmid >= 0)
							{
								shmctl(segment.shmid, IPC_RMID, nullptr);
							}

							shared = false;

							if (image)
							{
								image->data = nullptr;
								image->f.destroy_image(image);
								image = nullptr;
							}
						}
					}

					if (!shared)
					{
						plain.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0);
						image = XCreateImage(display, visual, static_cast<unsigned>(depth), ZPixmap, 0, reinterpret_cast<char*>(plain.data()), static_cast<unsigned>(width),
							static_cast<unsigned>(height), 32, width * 4);
					}
				}

				return image ? Canvas{ reinterpret_cast<std::uint8_t*>(image->data), width, height, image->bytes_per_line } : Canvas{};
			}

			void Show() override
			{
				if (shared)
				{
					XShmPutImage(display, child, context, image, 0, 0, 0, 0, static_cast<unsigned>(image->width), static_cast<unsigned>(image->height), False);
				}
				else
				{
					XPutImage(display, child, context, image, 0, 0, 0, 0, static_cast<unsigned>(image->width), static_cast<unsigned>(image->height));
				}

				XSync(display, False); // The server is done with the memory.
			}

			bool SeeThrough() const override { return false; }

		  private:
			void Release()
			{
				if (!image)
				{
					return;
				}

				if (shared)
				{
					XShmDetach(display, &segment);
					XSync(display, False);
					shmdt(segment.shmaddr);
				}

				image->data = nullptr;
				image->f.destroy_image(image);
				image = nullptr;
			}

			Library x;
			Library ext;
			::Window parent;
			Display* display = nullptr;
			::Window child = 0;
			GC context = nullptr;
			Visual* visual = nullptr;
			int depth = 24;
			bool shared = false;
			XImage* image = nullptr;
			XShmSegmentInfo segment{};
			std::vector<std::uint8_t> plain;
			decltype(&::XOpenDisplay) XOpenDisplay = nullptr;
			decltype(&::XCloseDisplay) XCloseDisplay = nullptr;
			decltype(&::XGetWindowAttributes) XGetWindowAttributes = nullptr;
			decltype(&::XCreateWindow) XCreateWindow = nullptr;
			decltype(&::XDestroyWindow) XDestroyWindow = nullptr;
			decltype(&::XMapRaised) XMapRaised = nullptr;
			decltype(&::XMoveResizeWindow) XMoveResizeWindow = nullptr;
			decltype(&::XCreateGC) XCreateGC = nullptr;
			decltype(&::XFreeGC) XFreeGC = nullptr;
			decltype(&::XCreateImage) XCreateImage = nullptr;
			decltype(&::XPutImage) XPutImage = nullptr;
			decltype(&::XSync) XSync = nullptr;
			decltype(&::XShmQueryExtension) XShmQueryExtension = nullptr;
			decltype(&::XShmCreateImage) XShmCreateImage = nullptr;
			decltype(&::XShmAttach) XShmAttach = nullptr;
			decltype(&::XShmDetach) XShmDetach = nullptr;
			decltype(&::XShmPutImage) XShmPutImage = nullptr;
		};

		// The part of libwayland-client's stable interface this needs, so that no Wayland headers are
		// needed to build. Requests are named by their numbers in the core protocol.
		class WaylandSurface final : public Surface
		{

		  public:
			WaylandSurface(void* waylandDisplay, void* parentSurface) : library("libwayland-client.so.0"), display(waylandDisplay), parent(parentSurface)
			{
				library.Find(marshal, "wl_proxy_marshal_flags");
				library.Find(listen, "wl_proxy_add_listener");
				library.Find(version, "wl_proxy_get_version");
				library.Find(wrap, "wl_proxy_create_wrapper");
				library.Find(unwrap, "wl_proxy_wrapper_destroy");
				library.Find(setQueue, "wl_proxy_set_queue");
				library.Find(destroy, "wl_proxy_destroy");
				library.Find(createQueue, "wl_display_create_queue");
				library.Find(destroyQueue, "wl_event_queue_destroy");
				library.Find(roundtrip, "wl_display_roundtrip_queue");
				library.Find(flush, "wl_display_flush");
				library.Find(registryType, "wl_registry_interface");
				library.Find(compositorType, "wl_compositor_interface");
				library.Find(subcompositorType, "wl_subcompositor_interface");
				library.Find(subsurfaceType, "wl_subsurface_interface");
				library.Find(surfaceType, "wl_surface_interface");
				library.Find(regionType, "wl_region_interface");
				library.Find(shmType, "wl_shm_interface");
				library.Find(poolType, "wl_shm_pool_interface");
				library.Find(bufferType, "wl_buffer_interface");

				if (!library || !display || !parent)
				{
					return;
				}

				// Everything of ours arrives on a queue of ours; SDL's events stay SDL's.
				queue = createQueue(display);
				void* wrapped = wrap(display);
				setQueue(wrapped, queue);
				registry = marshal(wrapped, 1, registryType, version(wrapped), 0, nullptr);
				unwrap(wrapped);
				static const RegistryEvents events{ &OnGlobal, &OnGlobalGone };
				listen(registry, reinterpret_cast<void (**)()>(const_cast<RegistryEvents*>(&events)), this);
				roundtrip(display, queue);

				if (!compositor || !subcompositor || !shm)
				{
					return;
				}

				surface = marshal(compositor, 0, surfaceType, version(compositor), 0, nullptr);
				subsurface = marshal(subcompositor, 1, subsurfaceType, version(subcompositor), 0, nullptr, surface, parent);
				marshal(subsurface, 5, nullptr, version(subsurface), 0); // Shows without waiting for the parent.
				void* nowhere = marshal(compositor, 1, regionType, version(compositor), 0, nullptr);
				marshal(surface, 5, nullptr, version(surface), 0, nowhere); // Clicks go through to the window.
				marshal(nowhere, 0, nullptr, version(nowhere), DestroyFlag);
			}

			~WaylandSurface() override
			{
				if (subsurface)
				{
					marshal(subsurface, 0, nullptr, version(subsurface), DestroyFlag);
					marshal(surface, 0, nullptr, version(surface), DestroyFlag);
				}

				Release();

				for (void* proxy : { compositor, subcompositor, shm, registry })
				{
					if (proxy)
					{
						destroy(proxy);
					}
				}

				if (queue)
				{
					flush(display);
					roundtrip(display, queue);
					destroyQueue(queue);
				}
			}

			bool IsReady() const { return subsurface != nullptr; }

			Canvas Begin(int width, int height, int logicalWidth, int logicalHeight) override
			{
				// Whole scales keep every pixel; for the ones between, the compositor scales.
				int scale = 1;

				if (logicalWidth > 0 && width % logicalWidth == 0 && height == logicalHeight * (width / logicalWidth) && version(surface) >= 3)
				{
					scale = width / logicalWidth;
				}
				else if (logicalWidth > 0)
				{
					width = logicalWidth;
					height = logicalHeight;
				}

				width = std::max(width, 8);
				height = std::max(height, 8);

				if (width != bufferWidth || height != bufferHeight)
				{
					Release();
					Allocate(width, height);

					if (!memory)
					{
						return {};
					}

					if (version(surface) >= 3)
					{
						marshal(surface, 8, nullptr, version(surface), 0, scale);
					}

					// A window shows once it has a picture, and the engine has none yet: a black one.
					if (!mapped)
					{
						mapped = true;
						marshal(parent, 1, nullptr, version(parent), 0, buffers[Count].Proxy, 0, 0);
						marshal(parent, 2, nullptr, version(parent), 0, 0, 0, width, height);
						marshal(parent, 6, nullptr, version(parent), 0);
					}
				}

				for (int tries = 0; tries < 50; ++tries)
				{
					for (int i = 0; i < Count; ++i)
					{
						if (!buffers[static_cast<std::size_t>(i)].Busy)
						{
							current = i;
							return { memory + static_cast<std::size_t>(i) * Bytes(), width, height, width * 4 };
						}
					}

					if (roundtrip(display, queue) < 0)
					{
						break;
					}

					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}

				return {};
			}

			void Show() override
			{
				Buffer& buffer = buffers[static_cast<std::size_t>(current)];
				buffer.Busy = true;
				marshal(surface, 1, nullptr, version(surface), 0, buffer.Proxy, 0, 0);
				marshal(surface, 2, nullptr, version(surface), 0, 0, 0, bufferWidth, bufferHeight);
				marshal(surface, 6, nullptr, version(surface), 0);
				roundtrip(display, queue);
			}

			bool SeeThrough() const override { return true; }

		  private:
			static constexpr int Count = 3; // And one of plain black for the window itself.
			static constexpr std::uint32_t DestroyFlag = 1;

			struct Interface
			{
				const char* Name;
				int Version;
			};

			struct RegistryEvents
			{
				void (*Global)(void*, void*, std::uint32_t, const char*, std::uint32_t);
				void (*Gone)(void*, void*, std::uint32_t);
			};

			struct BufferEvents
			{
				void (*Release)(void*, void*);
			};

			struct Buffer
			{
				void* Proxy = nullptr;
				bool Busy = false;
			};

			static void OnGlobal(void* self, void* from, std::uint32_t name, const char* type, std::uint32_t offered)
			{
				auto& me = *static_cast<WaylandSurface*>(self);
				const auto bind = [&](const Interface* what, std::uint32_t wanted)
				{
					const std::uint32_t use = std::min(offered, wanted);
					return me.marshal(from, 0, what, use, 0, name, what->Name, use, nullptr);
				};

				if (std::strcmp(type, "wl_compositor") == 0)
				{
					me.compositor = bind(me.compositorType, 4);
				}
				else if (std::strcmp(type, "wl_subcompositor") == 0)
				{
					me.subcompositor = bind(me.subcompositorType, 1);
				}
				else if (std::strcmp(type, "wl_shm") == 0)
				{
					me.shm = bind(me.shmType, 1);
				}
			}

			static void OnGlobalGone(void*, void*, std::uint32_t) {}

			static void OnRelease(void* buffer, void*) { static_cast<Buffer*>(buffer)->Busy = false; }

			std::size_t Bytes() const { return static_cast<std::size_t>(bufferWidth) * static_cast<std::size_t>(bufferHeight) * 4; }

			void Allocate(int width, int height)
			{
				bufferWidth = width;
				bufferHeight = height;
				mappedBytes = Bytes() * (Count + 1);
				const int file = memfd_create("swim-startup-film", MFD_CLOEXEC);

				if (file < 0 || ftruncate(file, static_cast<off_t>(mappedBytes)) != 0)
				{
					if (file >= 0)
					{
						close(file);
					}

					return;
				}

				void* at = mmap(nullptr, mappedBytes, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);

				if (at != MAP_FAILED)
				{
					memory = static_cast<std::uint8_t*>(at);
					void* pool = marshal(shm, 0, poolType, version(shm), 0, nullptr, file, static_cast<int>(mappedBytes));
					static const BufferEvents events{ &OnRelease };

					for (int i = 0; i <= Count; ++i)
					{
						Buffer& buffer = buffers[static_cast<std::size_t>(i)];
						// Format 0: ARGB, premultiplied; 1 ignores the alpha.
						buffer.Proxy = marshal(pool, 0, bufferType, version(pool), 0, nullptr, static_cast<int>(static_cast<std::size_t>(i) * Bytes()), width, height, width * 4,
							i == Count ? 1u : 0u);
						buffer.Busy = false;
						listen(buffer.Proxy, reinterpret_cast<void (**)()>(const_cast<BufferEvents*>(&events)), &buffer);
					}

					marshal(pool, 1, nullptr, version(pool), DestroyFlag);
				}

				close(file);
			}

			void Release()
			{
				for (Buffer& buffer : buffers)
				{
					if (buffer.Proxy)
					{
						marshal(buffer.Proxy, 0, nullptr, version(buffer.Proxy), DestroyFlag);
						buffer = {};
					}
				}

				if (memory)
				{
					munmap(memory, mappedBytes);
					memory = nullptr;
				}

				bufferWidth = bufferHeight = 0;
			}

			Library library;
			void* display;
			void* parent;
			void* queue = nullptr;
			void* registry = nullptr;
			void* compositor = nullptr;
			void* subcompositor = nullptr;
			void* shm = nullptr;
			void* surface = nullptr;
			void* subsurface = nullptr;
			std::array<Buffer, Count + 1> buffers;
			std::uint8_t* memory = nullptr;
			std::size_t mappedBytes = 0;
			int bufferWidth = 0;
			int bufferHeight = 0;
			int current = 0;
			bool mapped = false;
			void* (*marshal)(void*, std::uint32_t, const Interface*, std::uint32_t, std::uint32_t, ...) = nullptr;
			int (*listen)(void*, void (**)(), void*) = nullptr;
			std::uint32_t (*version)(void*) = nullptr;
			void* (*wrap)(void*) = nullptr;
			void (*unwrap)(void*) = nullptr;
			void (*setQueue)(void*, void*) = nullptr;
			void (*destroy)(void*) = nullptr;
			void* (*createQueue)(void*) = nullptr;
			void (*destroyQueue)(void*) = nullptr;
			int (*roundtrip)(void*, void*) = nullptr;
			int (*flush)(void*) = nullptr;
			const Interface* registryType = nullptr;
			const Interface* compositorType = nullptr;
			const Interface* subcompositorType = nullptr;
			const Interface* subsurfaceType = nullptr;
			const Interface* surfaceType = nullptr;
			const Interface* regionType = nullptr;
			const Interface* shmType = nullptr;
			const Interface* poolType = nullptr;
			const Interface* bufferType = nullptr;
		};

		// The film in memory: its pictures one after another, and its whole sound.
		class Reader
		{

		  public:
			explicit Reader(std::span<const std::byte> bytes) : data(bytes) {}

			~Reader()
			{
				av_frame_free(&frame);
				av_packet_free(&packet);
				avcodec_free_context(&video);
				avformat_close_input(&format);

				if (io)
				{
					av_freep(&io->buffer);
					avio_context_free(&io);
				}

				sws_freeContext(scaler);
			}

			bool Open()
			{
				av_log_set_level(AV_LOG_ERROR); // It wonders aloud about reading from memory.
				constexpr int Chunk = 1 << 16;
				io = avio_alloc_context(static_cast<unsigned char*>(av_malloc(Chunk)), Chunk, 0, this, &Read, nullptr, &Seek);
				format = avformat_alloc_context();
				format->pb = io;

				if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0)
				{
					return false;
				}

				packet = av_packet_alloc();
				frame = av_frame_alloc();
				const int sound = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

				if (sound >= 0)
				{
					ReadSound(sound);
					av_seek_frame(format, -1, 0, AVSEEK_FLAG_BACKWARD);
				}

				picture = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
				video = picture >= 0 ? OpenDecoder(picture, std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 2, 8)) : nullptr;
				return video != nullptr;
			}

			// The next picture stays in Frame() until the one after it.
			bool Next()
			{
				while (true)
				{
					const int got = avcodec_receive_frame(video, frame);

					if (got == 0)
					{
						Time = static_cast<double>(frame->best_effort_timestamp) * av_q2d(format->streams[picture]->time_base);
						return true;
					}

					if (got != AVERROR(EAGAIN))
					{
						return false;
					}

					if (av_read_frame(format, packet) < 0)
					{
						avcodec_send_packet(video, nullptr);
						continue;
					}

					if (packet->stream_index == picture)
					{
						avcodec_send_packet(video, packet);
					}

					av_packet_unref(packet);
				}
			}

			// Onto the middle of the canvas, over all of it when that crops little.
			bool Draw(const Canvas& canvas)
			{
				const double fill = std::max(double(canvas.Width) / frame->width, double(canvas.Height) / frame->height);
				const double fit = std::min(double(canvas.Width) / frame->width, double(canvas.Height) / frame->height);
				const double scale = fill < fit * 1.18 ? fill : fit;
				// What of the picture is seen, and where it goes.
				const int cutX = std::max(0, static_cast<int>((frame->width - canvas.Width / scale) * 0.5)) & ~1;
				const int cutY = std::max(0, static_cast<int>((frame->height - canvas.Height / scale) * 0.5)) & ~1;
				const int fromWidth = frame->width - cutX * 2;
				const int fromHeight = frame->height - cutY * 2;
				const int toWidth = std::min(canvas.Width, static_cast<int>(std::lround(fromWidth * scale)));
				const int toHeight = std::min(canvas.Height, static_cast<int>(std::lround(fromHeight * scale)));

				if (toWidth != scaledWidth || toHeight != scaledHeight)
				{
					sws_freeContext(scaler);
					scaler = sws_alloc_context();
					av_opt_set_int(scaler, "srcw", fromWidth, 0);
					av_opt_set_int(scaler, "srch", fromHeight, 0);
					av_opt_set_int(scaler, "src_format", frame->format, 0);
					av_opt_set_int(scaler, "dstw", toWidth, 0);
					av_opt_set_int(scaler, "dsth", toHeight, 0);
					av_opt_set_int(scaler, "dst_format", AV_PIX_FMT_BGRA, 0);
					av_opt_set_int(scaler, "sws_flags", SWS_BILINEAR, 0);
					av_opt_set_int(scaler, "threads", std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 4, 1, 4), 0);
					const int* colors = sws_getCoefficients(SWS_CS_ITU709);

					if (sws_init_context(scaler, nullptr, nullptr) < 0)
					{
						return false;
					}

					sws_setColorspaceDetails(scaler, colors, 0, colors, 1, 0, 1 << 16, 1 << 16);
					scaledWidth = toWidth;
					scaledHeight = toHeight;
				}

				const std::uint8_t* from[4] = { frame->data[0] + cutY * frame->linesize[0] + cutX, frame->data[1] + cutY / 2 * frame->linesize[1] + cutX / 2,
					frame->data[2] + cutY / 2 * frame->linesize[2] + cutX / 2, nullptr };
				std::uint8_t* to[4] = { canvas.Pixels + (canvas.Height - toHeight) / 2 * canvas.Stride + (canvas.Width - toWidth) / 2 * 4, nullptr, nullptr, nullptr };
				const int strides[4] = { canvas.Stride, 0, 0, 0 };
				return sws_scale(scaler, from, frame->linesize, 0, fromHeight, to, strides) > 0;
			}

			double Time = 0.0;
			std::vector<float> Sound; // Stereo, 48 kHz.

		  private:
			static int Read(void* self, std::uint8_t* out, int size)
			{
				auto& me = *static_cast<Reader*>(self);
				const auto left = static_cast<std::int64_t>(me.data.size()) - me.at;
				const auto count = std::min<std::int64_t>(left, size);

				if (count <= 0)
				{
					return AVERROR_EOF;
				}

				std::memcpy(out, me.data.data() + me.at, static_cast<std::size_t>(count));
				me.at += count;
				return static_cast<int>(count);
			}

			static std::int64_t Seek(void* self, std::int64_t offset, int from)
			{
				auto& me = *static_cast<Reader*>(self);
				const auto size = static_cast<std::int64_t>(me.data.size());

				if (from == AVSEEK_SIZE)
				{
					return size;
				}

				from &= ~AVSEEK_FORCE;
				me.at = std::clamp(offset + (from == SEEK_CUR ? me.at : from == SEEK_END ? size : 0), std::int64_t{ 0 }, size);
				return me.at;
			}

			AVCodecContext* OpenDecoder(int stream, int threads)
			{
				const AVCodecParameters* parameters = format->streams[stream]->codecpar;
				const AVCodec* codec = avcodec_find_decoder(parameters->codec_id);
				AVCodecContext* context = codec ? avcodec_alloc_context3(codec) : nullptr;

				if (!context)
				{
					return nullptr;
				}

				avcodec_parameters_to_context(context, parameters);
				context->thread_count = threads;

				if (avcodec_open2(context, codec, nullptr) < 0)
				{
					avcodec_free_context(&context);
				}

				return context;
			}

			void ReadSound(int stream)
			{
				AVCodecContext* decoder = OpenDecoder(stream, 1);

				if (!decoder)
				{
					return;
				}

				SwrContext* resampler = nullptr;
				const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
				swr_alloc_set_opts2(&resampler, &stereo, AV_SAMPLE_FMT_FLT, 48000, &decoder->ch_layout, decoder->sample_fmt, decoder->sample_rate, 0, nullptr);

				if (resampler && swr_init(resampler) >= 0)
				{
					while (av_read_frame(format, packet) >= 0)
					{
						if (packet->stream_index == stream && avcodec_send_packet(decoder, packet) >= 0)
						{
							while (avcodec_receive_frame(decoder, frame) >= 0)
							{
								const int room = swr_get_out_samples(resampler, frame->nb_samples);
								const std::size_t start = Sound.size();
								Sound.resize(start + static_cast<std::size_t>(room) * 2);
								auto* out = reinterpret_cast<std::uint8_t*>(Sound.data() + start);
								const int made = swr_convert(resampler, &out, room, const_cast<const std::uint8_t**>(frame->extended_data), frame->nb_samples);
								Sound.resize(start + static_cast<std::size_t>(std::max(made, 0)) * 2);
							}
						}

						av_packet_unref(packet);
					}
				}

				swr_free(&resampler);
				avcodec_free_context(&decoder);
			}

			std::span<const std::byte> data;
			std::int64_t at = 0;
			AVIOContext* io = nullptr;
			AVFormatContext* format = nullptr;
			AVCodecContext* video = nullptr;
			AVPacket* packet = nullptr;
			AVFrame* frame = nullptr;
			SwsContext* scaler = nullptr;
			int picture = -1;
			int scaledWidth = 0;
			int scaledHeight = 0;
		};

		class Speaker
		{

		  public:
			explicit Speaker(std::vector<float> samples, float loudness) : sound(std::move(samples)), volume(loudness)
			{
				if (sound.empty() || loudness <= 0.0f)
				{
					return;
				}

				ma_device_config config = ma_device_config_init(ma_device_type_playback);
				config.playback.format = ma_format_f32;
				config.playback.channels = 2;
				config.sampleRate = 48000;
				config.dataCallback = &Fill;
				config.pUserData = this;
				ready = ma_device_init(nullptr, &config, &device) == MA_SUCCESS;
			}

			~Speaker()
			{
				if (ready)
				{
					ma_device_uninit(&device);
				}
			}

			void Start()
			{
				if (ready)
				{
					ma_device_start(&device);
				}
			}

			void SetVolume(float value) { volume = value; }

		  private:
			static void Fill(ma_device* from, void* out, const void*, ma_uint32 frames)
			{
				auto& me = *static_cast<Speaker*>(from->pUserData);
				auto* to = static_cast<float*>(out); // Silent already.
				const float target = me.volume;
				const std::size_t count = std::min<std::size_t>(std::size_t(frames) * 2, me.sound.size() - me.at);

				for (std::size_t i = 0; i < count; ++i)
				{
					me.level += (target - me.level) * 0.002f;
					to[i] = me.sound[me.at + i] * me.level;
				}

				me.at += count;
			}

			std::vector<float> sound;
			std::size_t at = 0;
			std::atomic<float> volume;
			float level = 0.0f;
			ma_device device{};
			bool ready = false;
		};

		// A line of text as coverage, drawn into the bottom right corner.
		class Words
		{

		  public:
			explicit Words(const std::string& font)
			{
				if (FT_Init_FreeType(&library) != 0 || FT_New_Face(library, font.c_str(), 0, &face) != 0)
				{
					face = nullptr;
				}
			}

			~Words()
			{
				if (face)
				{
					FT_Done_Face(face);
				}

				if (library)
				{
					FT_Done_FreeType(library);
				}
			}

			void Draw(const Canvas& canvas, const char* text, float opacity)
			{
				if (!face)
				{
					return;
				}

				FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(std::max(12.0f, float(canvas.Height) * 0.0185f)));
				int width = 0;

				for (const char* c = text; *c; ++c)
				{
					if (FT_Load_Char(face, static_cast<FT_ULong>(*c), FT_LOAD_DEFAULT) == 0)
					{
						width += static_cast<int>(face->glyph->advance.x >> 6);
					}
				}

				const int margin = canvas.Height / 25;
				int x = canvas.Width - margin - width;
				const int base = canvas.Height - margin;

				for (const char* c = text; *c; ++c)
				{
					if (FT_Load_Char(face, static_cast<FT_ULong>(*c), FT_LOAD_RENDER) != 0)
					{
						continue;
					}

					const FT_GlyphSlot glyph = face->glyph;

					for (int row = 0; row < static_cast<int>(glyph->bitmap.rows); ++row)
					{
						for (int column = 0; column < static_cast<int>(glyph->bitmap.width); ++column)
						{
							const int px = x + glyph->bitmap_left + column;
							const int py = base - glyph->bitmap_top + row;

							if (px < 0 || py < 0 || px >= canvas.Width || py >= canvas.Height)
							{
								continue;
							}

							const float ink = float(glyph->bitmap.buffer[row * glyph->bitmap.pitch + column]) / 255.0f * opacity;
							std::uint8_t* pixel = canvas.Pixels + py * canvas.Stride + px * 4;

							for (int channel = 0; channel < 3; ++channel)
							{
								pixel[channel] = static_cast<std::uint8_t>(float(pixel[channel]) * (1.0f - ink) + 255.0f * ink);
							}
						}
					}

					x += static_cast<int>(glyph->advance.x >> 6);
				}
			}

		  private:
			FT_Library library = nullptr;
			FT_Face face = nullptr;
		};

		// Everything on the canvas darker; its alpha as given.
		void Shade(const Canvas& canvas, float light, std::uint8_t alpha)
		{
			const auto scale = static_cast<std::uint32_t>(std::clamp(light, 0.0f, 1.0f) * 256.0f);

			for (int y = 0; y < canvas.Height; ++y)
			{
				std::uint8_t* row = canvas.Pixels + y * canvas.Stride;

				for (int x = 0; x < canvas.Width * 4; x += 4)
				{
					row[x] = static_cast<std::uint8_t>(row[x] * scale >> 8);
					row[x + 1] = static_cast<std::uint8_t>(row[x + 1] * scale >> 8);
					row[x + 2] = static_cast<std::uint8_t>(row[x + 2] * scale >> 8);
					row[x + 3] = alpha;
				}
			}
		}

		void Fill(const Canvas& canvas, std::uint8_t alpha)
		{
			for (int y = 0; y < canvas.Height; ++y)
			{
				auto* row = reinterpret_cast<std::uint32_t*>(canvas.Pixels + y * canvas.Stride);
				std::fill(row, row + canvas.Width, std::uint32_t(alpha) << 24);
			}
		}

		class LinuxFilm final : public StartupFilm
		{

		  public:
			LinuxFilm(std::filesystem::path path, std::vector<std::byte> bytes) : file(std::move(path)), film(std::move(bytes))
			{
				thread = std::thread(
					[this]
					{
						const char* step = "";
						const bool played = Run(step);

						if (!played && Logging::GetDebugLevel() >= 1)
						{
							Logging::WriteDeferred(Logging::Level::Debug, std::string("[Engine] No startup film: ") + step);
						}

						over = true;
						gone = true;
					});
			}

			~LinuxFilm() override
			{
				quit = true;
				thread.join();
			}

			void Show(StartupFilmDesc value) override
			{
				desc = std::move(value);
				desc.Volume = std::clamp(desc.Volume, 0.0f, 1.0f);
				SetSize(desc.Width, desc.Height, desc.LogicalWidth, desc.LogicalHeight);
				shown = true;
			}

			bool IsRunning() const override { return running; }

			void Cancel() override { quit = true; }

			void WaitUntilRunning() const override
			{
				for (const auto until = Clock::now() + std::chrono::seconds(4); !running && !gone && Clock::now() < until;)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			}

			void SetSize(int pixelWidth, int pixelHeight, int widthInUnits, int heightInUnits) override
			{
				width = pixelWidth;
				height = pixelHeight;
				logicalWidth = widthInUnits;
				logicalHeight = heightInUnits;
			}

			void SetLoaded() override { loaded = true; }

			void Skip() override { skip = loaded.load(); }

			bool IsOver() const override { return over; }

			void Reveal() override { reveal = true; }

			bool IsGone() const override { return gone; }

		  private:
			using Clock = std::chrono::steady_clock;

			bool Run(const char*& step)
			{
				// All that needs no window, beside the engine's own first steps.
				step = "the film file";
				Swim::Platform::MappedFile mapped;

				if (film.empty() && !mapped.OpenReadOnly(file))
				{
					return false;
				}

				Reader reader(film.empty() ? mapped.Bytes() : std::span<const std::byte>(film));

				if (!reader.Open() || !reader.Next())
				{
					return false;
				}

				while (!shown)
				{
					if (quit)
					{
						return true;
					}

					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}

				step = "the window's layer";
				std::unique_ptr<Surface> surface;

				if (!desc.Window.IsValid())
				{
					return false;
				}

				if (desc.Window.Type == Swim::Platform::NativeWindowType::Wayland)
				{
					auto wayland = std::make_unique<WaylandSurface>(desc.Window.Display, desc.Window.Window);
					surface = wayland->IsReady() ? std::move(wayland) : nullptr;
				}
				else if (desc.Window.Type == Swim::Platform::NativeWindowType::X11)
				{
					auto x11 = std::make_unique<X11Surface>(static_cast<::Window>(reinterpret_cast<std::uintptr_t>(desc.Window.Window)));
					surface = x11->IsReady() ? std::move(x11) : nullptr;
				}

				if (!surface)
				{
					return false;
				}

				step = "drawing it";
				Speaker speaker(std::move(reader.Sound), desc.Volume);
				Words words(desc.Font);
				constexpr double Frame = 1.0 / 60.0;
				const auto begin = Clock::now();
				auto before = begin;
				speaker.Start();
				float black = 0.0f;
				float cover = 1.0f;
				float hint = 0.0f;
				bool ended = false;
				int pictures = 0;
				double longestGap = 0.0;

				while (!quit)
				{
					const auto now = Clock::now();
					const double clock = std::chrono::duration<double>(now - begin).count();
					const float seconds = std::min(std::chrono::duration<float>(now - before).count(), 0.1f);
					longestGap = pictures > 1 && !ended && !over ? std::max(longestGap, std::chrono::duration<double>(now - before).count()) : longestGap;
					before = now;

					// To the picture whose time it is; late ones are passed over.
					while (!ended && !over && reader.Time + Frame <= clock)
					{
						ended = !reader.Next();
					}

					if (skip && black < 1.0f)
					{
						black = std::min(1.0f, black + seconds / 0.30f);
						speaker.SetVolume(desc.Volume * (1.0f - black));
					}

					if (!over && ((ended && loaded) || black >= 1.0f))
					{
						if (Logging::GetDebugLevel() >= 2)
						{
							Logging::WriteDeferred(Logging::Level::Debug, "[Engine] Startup film: " + std::to_string(pictures) + " pictures to " + std::to_string(reader.Time) +
								" s, longest gap " + std::to_string(longestGap) + " s" + (ended ? "" : ", skipped"));
						}

						speaker.SetVolume(0.0f);
						black = 1.0f;
						over = true;
					}

					if (over && reveal)
					{
						cover -= surface->SeeThrough() ? seconds / 0.35f : 1.0f;

						if (cover <= 0.0f)
						{
							break;
						}
					}

					hint += ((!over && !skip && (loaded || ended) ? 1.0f : 0.0f) - hint) * std::min(1.0f, seconds * 5.0f);
					const Canvas canvas = surface->Begin(width, height, logicalWidth, logicalHeight);

					if (!canvas.Pixels)
					{
						return false;
					}

					Fill(canvas, static_cast<std::uint8_t>(cover * 255.0f));

					if (!over && !ended)
					{
						if (!reader.Draw(canvas))
						{
							return false;
						}

						if (black > 0.0f)
						{
							Shade(canvas, 1.0f - black, 255);
						}

						++pictures;
					}

					if (hint > 0.01f)
					{
						const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(clock) * 3.0f);
						words.Draw(canvas, loaded ? "Click to skip" : "Loading", hint * (0.40f + 0.25f * pulse));
					}

					surface->Show();
					running = running || pictures > 0;
					std::this_thread::sleep_until(ended || over ? now + std::chrono::milliseconds(16)
																: begin + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(reader.Time + Frame)));
				}

				return true;
			}

			std::filesystem::path file;
			std::vector<std::byte> film; // Instead of the file.
			StartupFilmDesc desc;		 // Once `shown`.
			std::atomic<int> width{ 0 };
			std::atomic<int> height{ 0 };
			std::atomic<int> logicalWidth{ 0 };
			std::atomic<int> logicalHeight{ 0 };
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
		return std::make_unique<LinuxFilm>(std::move(file), std::move(bytes));
	}

} // namespace Engine

#endif
