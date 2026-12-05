#include "Engine/Systems/ShaderLab/ShaderLab.h"

#include "Engine/Platform/Thread.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/ShaderLab/ShaderLabSources.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Tools/ShaderCompiler/ShaderLabParams.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace Engine
{

	namespace
	{

		namespace fs = std::filesystem;
		namespace R = Swim::Replay;
		namespace SC = Swim::ShaderCompiler;
		using Swim::Tooling::Json;

		constexpr std::uint32_t MaxImages = 4;
		constexpr std::uint32_t NoiseSize = 64;

		// LabFrameData in ShaderLab.slang (std430: matrices, then float4s and uint4s).
		struct alignas(16) FrameData
		{
			glm::mat4 InvViewProjection{ 1.0f };
			glm::mat4 ViewProjection{ 1.0f };
			glm::mat4 PrevViewProjection{ 1.0f };
			glm::mat4 ToObject{ 1.0f };
			glm::mat4 FromObject{ 1.0f };
			glm::vec4 Camera{ 0.0f };
			glm::vec4 Sun{ 0.0f, 1.0f, 0.0f, 0.0f };
			glm::vec4 SunColor{ 1.0f };
			glm::vec4 Viewport{ 0.0f };
			glm::vec4 Clip{ 0.0f };
			glm::uvec4 Info{ 0u };
			glm::uvec4 Images[MaxImages]{};
		};

		static_assert(sizeof(FrameData) == 480);

		std::string ReadText(const fs::path& path)
		{
			std::ifstream file(path, std::ios::binary);
			std::ostringstream text;
			text << file.rdbuf();
			return text.str();
		}

		bool WriteText(const fs::path& path, std::string_view text)
		{
			std::error_code error;
			fs::create_directories(path.parent_path(), error);
			const auto temporary = fs::path(path).concat(".tmp");

			{
				std::ofstream file(temporary, std::ios::binary | std::ios::trunc);

				if (!file)
				{
					return false;
				}

				file.write(text.data(), static_cast<std::streamsize>(text.size()));

				if (!file)
				{
					return false;
				}
			}

			fs::rename(temporary, path, error);
			return !error;
		}

		fs::file_time_type WriteTime(const fs::path& path)
		{
			std::error_code error;
			const auto time = fs::last_write_time(path, error);
			return error ? fs::file_time_type{} : time;
		}

		bool ValidId(std::string_view id)
		{
			return !id.empty() && id.size() <= 64 &&
				std::all_of(id.begin(), id.end(),
					[](char c)
					{
						return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
					});
		}

		const char* KindName(SC::ShaderLabParamKind kind)
		{
			switch (kind)
			{
			case SC::ShaderLabParamKind::Vector:
				return "vector";
			case SC::ShaderLabParamKind::Color:
				return "color";
			case SC::ShaderLabParamKind::Bool:
				return "bool";
			case SC::ShaderLabParamKind::Enum:
				return "enum";
			case SC::ShaderLabParamKind::Texture:
				return "texture";
			default:
				return "float";
			}
		}

		const char* BasicTemplate(R::ShaderKind kind)
		{
			switch (kind)
			{
			case R::ShaderKind::Volume:
				return "smoke";
			case R::ShaderKind::Object:
				return "hologram";
			default:
				return "screen-basic";
			}
		}

		const ShaderLabSources::Template* FindTemplate(std::string_view id)
		{
			for (const auto& entry : ShaderLabSources::Templates())
			{
				if (id == entry.Id)
				{
					return &entry;
				}
			}

			return nullptr;
		}

		glm::mat4 FromRowMajor(const std::array<float, 16>& m)
		{
			return glm::transpose(glm::make_mat4(m.data()));
		}

		// A tiling value-noise image: the fallback for image parameters.
		std::vector<std::uint32_t> NoiseImage()
		{
			std::vector<std::uint32_t> texels(NoiseSize * NoiseSize);
			std::uint32_t state = 0x9E3779B9u;

			for (auto& texel : texels)
			{
				state ^= state << 13;
				state ^= state >> 17;
				state ^= state << 5;
				const std::uint32_t v = 64u + (state & 127u);
				texel = v | (v << 8) | (v << 16) | (255u << 24);
			}

			return texels;
		}

	} // namespace

	struct ShaderLab::Impl
	{
		struct Shader
		{
			std::string Id;
			std::string Name;
			R::ShaderKind Kind = R::ShaderKind::Screen;
			fs::file_time_type SourceTime{};
			fs::file_time_type MetaTime{};
			std::vector<fs::path> Files; // The last compile's inputs (the source and its includes).
			std::vector<fs::file_time_type> FileTimes;
			std::uint64_t Version = 0;
			bool Queued = false;	// Compile again (edited while compiling, or written).
			bool Compiling = false; // On the worker or waiting for the renderer's swap.
			bool Disabled = false;
			std::string DisabledReason;
			SC::ShaderLabParamLayout Layout; // Of the version drawing.
			std::string Program; // The drawing version's bytecode and reflection: a save that compiles to the same is no new version.
			std::vector<R::ShaderDiagnostic> Errors;
			std::vector<std::function<void(const R::ShaderStatus&)>> Waiters;
		};

		struct Finished
		{
			std::string Id;
			R::ShaderKind Kind = R::ShaderKind::Screen;
			ShaderCompileResult Result;
			std::vector<fs::path> Files;
		};

		struct Image
		{
			std::vector<std::uint32_t> Texels;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			fs::file_time_type Time{};
		};

		class Feature final : public RenderFeature
		{

		  public:
			Feature(Impl& lab, RenderFeatureStage stage) : lab(lab), stage(stage) {}

			std::string_view GetName() const override
			{
				return stage == RenderFeatureStage::AfterPostProcess ? "Shader lab (screen)" : "Shader lab (scene)";
			}

			RenderFeatureStage GetStage() const override { return stage; }

			int GetOrder() const override { return 1000; }

			bool UsesRenderMask() const override { return true; }

			void Record(RenderFeatureContext& context) override { lab.Record(context, stage); }

		  private:
			Impl& lab;
			RenderFeatureStage stage;
		};

		ShaderLabDesc Desc;
		fs::path IncludeFolder;
		bool Active = false;
		std::string Inactive = "no shader compiler (set the lab's slangc path)"; // Why it does not compile.

		mutable std::mutex Mutex;
		std::condition_variable Wake;
		std::map<std::string, Shader, std::less<>> Shaders;
		std::vector<Finished> Done;
		bool RescanNow = true;
		bool Stopping = false;
		std::thread Worker;

		std::vector<ShaderLabInstance> Instances;
		std::map<std::string, Image> Images; // By path.
		std::vector<std::uint32_t> Noise = NoiseImage();
		std::shared_ptr<RenderFeature> ScreenFeature;
		std::shared_ptr<RenderFeature> SceneFeature;
		std::shared_ptr<int> Alive = std::make_shared<int>(0);

		R::ShaderStatus StatusOf(const Shader& shader) const
		{
			R::ShaderStatus status;
			status.Id = shader.Id;
			status.Name = shader.Name;
			status.Kind = shader.Kind;
			status.Version = shader.Version;
			status.Compiling = shader.Compiling || shader.Queued;
			status.Disabled = shader.Disabled;
			status.DisabledReason = shader.DisabledReason;
			status.Errors = shader.Errors;

			for (const auto& p : shader.Layout.Params)
			{
				R::ShaderParamInfo info;
				info.Id = p.Id;
				info.Label = p.Label;
				info.Kind = KindName(p.Kind);
				info.Components = p.Components;
				info.Min = static_cast<float>(p.Min);
				info.Max = static_cast<float>(p.Max);
				info.Options = p.Options;
				info.Aliases = p.Aliases;

				for (const double value : p.Default)
				{
					info.Default.push_back(static_cast<float>(value));
				}

				status.Params.push_back(std::move(info));
			}

			return status;
		}

		// Reads a shader folder's effect.json (name and kind). Worker or owner, under the lock.
		void ReadMeta(Shader& shader) const
		{
			const auto folder = Desc.Folder / shader.Id;
			shader.Name = shader.Id;

			if (auto json = Json::TryParse(ReadText(folder / "effect.json")))
			{
				shader.Name = (*json)["name"].AsString(shader.Id);
				R::ParseShaderKind((*json)["kind"].AsString(), shader.Kind);
			}
		}

		// Worker: finds new, removed and edited shaders and queues their compiles.
		void Scan()
		{
			std::error_code error;
			std::vector<std::string> found;

			for (fs::directory_iterator it(Desc.Folder, error), end; !error && it != end; it.increment(error))
			{
				const auto id = it->path().filename().string();

				if (it->is_directory(error) && ValidId(id) && fs::is_regular_file(it->path() / "shader.slang", error))
				{
					found.push_back(id);
				}
			}

			std::lock_guard lock(Mutex);

			for (auto it = Shaders.begin(); it != Shaders.end();)
			{
				const bool gone = std::find(found.begin(), found.end(), it->first) == found.end();
				it = gone && !it->second.Compiling && !it->second.Queued ? Shaders.erase(it) : std::next(it);
			}

			for (const auto& id : found)
			{
				auto [it, added] = Shaders.try_emplace(id);
				auto& shader = it->second;
				const auto folder = Desc.Folder / id;
				const auto sourceTime = WriteTime(folder / "shader.slang");
				const auto metaTime = WriteTime(folder / "effect.json");
				bool changed = added || sourceTime != shader.SourceTime || metaTime != shader.MetaTime;

				for (std::size_t i = 0; !changed && i < shader.Files.size(); ++i)
				{
					changed = WriteTime(shader.Files[i]) != shader.FileTimes[i];
				}

				if (added)
				{
					shader.Id = id;
				}

				if (changed)
				{
					shader.SourceTime = sourceTime;
					shader.MetaTime = metaTime;
					ReadMeta(shader);
					shader.Queued = true;
				}
			}
		}

		void Run()
		{
			Swim::Platform::SetCurrentThreadName("Shader lab");
			auto lastScan = std::chrono::steady_clock::time_point{};

			while (true)
			{
				{
					std::unique_lock lock(Mutex);
					const auto poll = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
						std::chrono::duration<double>(std::max(Desc.PollSeconds, 0.02)));
					Wake.wait_until(lock, lastScan + poll,
						[&]
						{
							return Stopping || RescanNow ||
								std::any_of(Shaders.begin(), Shaders.end(),
									[](const auto& s)
									{
										return s.second.Queued && !s.second.Compiling;
									});
						});

					if (Stopping)
					{
						return;
					}

					RescanNow = false;
				}

				Scan();
				lastScan = std::chrono::steady_clock::now();

				// One compile at a time, so a burst of saves costs one compile per shader.
				while (true)
				{
					Finished job;
					ShaderCompileJob compile;

					{
						std::lock_guard lock(Mutex);

						if (Stopping)
						{
							return;
						}

						auto it = std::find_if(Shaders.begin(), Shaders.end(),
							[](const auto& s)
							{
								return s.second.Queued && !s.second.Compiling;
							});

						if (it == Shaders.end())
						{
							break;
						}

						auto& shader = it->second;
						shader.Queued = false;
						shader.Compiling = true;
						job.Id = shader.Id;
						job.Kind = shader.Kind;
						compile.Name = ProgramName(shader.Id);
						compile.Source = Desc.Folder / shader.Id / "shader.slang";
						compile.Entry = "computeMain";
						compile.Includes = { IncludeFolder.string() };
						compile.Defines = { "LAB_KIND=" + std::to_string(static_cast<int>(shader.Kind)) };
						compile.Files = shader.Files.empty() ? std::vector<fs::path>{ compile.Source } : shader.Files;
					}

					if (Active)
					{
						job.Result = CompileShaderProgram(Desc.Compiler, compile);
					}
					else
					{
						job.Result.Log = Inactive;
					}

					job.Files = std::move(compile.Files);
					std::lock_guard lock(Mutex);
					Done.push_back(std::move(job));
				}
			}
		}

		// Owner thread: a compile came back.
		void Deliver(Finished finished)
		{
			std::unique_lock lock(Mutex);
			auto it = Shaders.find(finished.Id);

			if (it == Shaders.end())
			{
				return;
			}

			auto& shader = it->second;
			shader.Files = finished.Files;
			shader.FileTimes.clear();

			for (const auto& file : shader.Files)
			{
				shader.FileTimes.push_back(WriteTime(file));
			}

			if (!finished.Result.Compiled)
			{
				shader.Errors = R::ParseSlangDiagnostics(finished.Result.Log);

				for (auto& diagnostic : shader.Errors)
				{
					diagnostic.File =
						fs::path(diagnostic.File).filename() == "shader.slang" ? "" : fs::path(diagnostic.File).filename().string();
				}

				if (shader.Errors.empty())
				{
					shader.Errors.push_back(
						{ "error", "", 0, 0, finished.Result.Log.empty() ? "the shader did not compile" : finished.Result.Log });
				}

				Settle(shader, lock);
				return;
			}

			auto layout = SC::FindShaderLabParams(ReadText(finished.Result.Reflection));
			std::vector<R::ShaderDiagnostic> warnings;

			for (const auto& message : layout.Errors)
			{
				warnings.push_back({ "warning", "", 0, 0, message });
			}

			// The same program again (a save without changes): no new version.
			auto artifacts = ReadText(finished.Result.Bytecode) + ReadText(finished.Result.Reflection);

			if (shader.Version > 0 && artifacts == shader.Program && finished.Kind == shader.Kind)
			{
				shader.Errors = std::move(warnings);
				Settle(shader, lock);
				return;
			}

			shader.Program = std::move(artifacts);

			if (Desc.Renderer == nullptr)
			{
				Apply(shader, finished.Kind, std::move(layout), std::move(warnings));
				Settle(shader, lock);
				return;
			}

			RuntimeShaderDesc program;
			program.Name = ProgramName(shader.Id);
			program.Bytecode = finished.Result.Bytecode;
			program.Reflection = finished.Result.Reflection;
			std::weak_ptr<int> alive = Alive;
			const auto id = shader.Id;
			const auto kind = finished.Kind;
			lock.unlock();
			// Swapped in at the start of the next Render, before the features record.
			Desc.Renderer->ReplaceProgram(std::move(program),
				[this, alive, id, kind, layout = std::move(layout), warnings = std::move(warnings)](std::string_view error) mutable
				{
					if (alive.expired())
					{
						return;
					}

					std::unique_lock relock(Mutex);
					auto found = Shaders.find(id);

					if (found == Shaders.end())
					{
						return;
					}

					if (error.empty())
					{
						Apply(found->second, kind, std::move(layout), std::move(warnings));
					}
					else
					{
						found->second.Errors = { { "error", "", 0, 0, std::string(error) } };
						found->second.Program.clear();
					}

					Settle(found->second, relock);
				});
		}

		void Apply(Shader& shader, R::ShaderKind kind, SC::ShaderLabParamLayout layout, std::vector<R::ShaderDiagnostic> warnings)
		{
			++shader.Version;
			shader.Kind = kind;
			shader.Layout = std::move(layout);
			shader.Errors = std::move(warnings);
			shader.Disabled = false;
			shader.DisabledReason.clear();
		}

		// Ends a compile: answers the waiters unless another compile is already queued.
		void Settle(Shader& shader, std::unique_lock<std::mutex>& lock)
		{
			shader.Compiling = false;

			if (shader.Queued)
			{
				Wake.notify_one();
				return;
			}

			auto waiters = std::move(shader.Waiters);
			shader.Waiters.clear();
			const auto status = StatusOf(shader);
			lock.unlock();

			for (auto& waiter : waiters)
			{
				waiter(status);
			}
		}

		void Disable(std::string_view id, std::string reason)
		{
			std::lock_guard lock(Mutex);

			if (auto it = Shaders.find(id); it != Shaders.end() && !it->second.Disabled)
			{
				it->second.Disabled = true;
				it->second.DisabledReason = std::move(reason);
				std::cerr << "[Shader lab] " << id << " disabled: " << it->second.DisabledReason << "\n";
			}
		}

		const Image& ImageAt(const fs::path& path)
		{
			const auto key = path.string();
			const auto time = WriteTime(path);
			auto& image = Images[key];

			if (image.Width != 0 && image.Time == time)
			{
				return image;
			}

			image = {};
			image.Time = time;
			std::vector<std::uint8_t> rgba;
			std::uint32_t width = 0;
			std::uint32_t height = 0;

			if (!path.empty() && Desc.DecodeImage && Desc.DecodeImage(path, rgba, width, height) && width > 0 && height > 0 &&
				rgba.size() >= std::size_t(width) * height * 4)
			{
				image.Texels.resize(std::size_t(width) * height);
				std::memcpy(image.Texels.data(), rgba.data(), image.Texels.size() * 4);
				image.Width = width;
				image.Height = height;
			}
			else
			{
				image.Texels = Noise;
				image.Width = NoiseSize;
				image.Height = NoiseSize;
			}

			return image;
		}

		std::vector<std::byte> Pack(const SC::ShaderLabParamLayout& layout, const std::map<std::string, float>& values) const
		{
			std::vector<std::byte> bytes((std::max<std::uint32_t>(layout.Size, 16) + 15) & ~15u);

			for (const auto& p : layout.Params)
			{
				for (std::uint32_t c = 0; c < p.Components; ++c)
				{
					double value = c < p.Default.size() ? p.Default[c] : 0.0;

					if (p.Kind == SC::ShaderLabParamKind::Texture)
					{
						value = p.Slot;
					}
					else
					{
						const auto suffix = p.Components == 1 ? std::string() : "." + std::to_string(c);
						auto found = values.find(p.Id + suffix);

						for (std::size_t a = 0; found == values.end() && a < p.Aliases.size(); ++a)
						{
							found = values.find(p.Aliases[a] + suffix);
						}

						if (found != values.end())
						{
							value = found->second;
						}
					}

					const std::size_t at = p.Offset + c * 4;

					if (at + 4 > bytes.size())
					{
						continue;
					}

					if (p.ScalarType == "float32")
					{
						const float f = static_cast<float>(value);
						std::memcpy(bytes.data() + at, &f, 4);
					}
					else if (p.ScalarType == "int32")
					{
						const std::int32_t i = static_cast<std::int32_t>(std::lround(value));
						std::memcpy(bytes.data() + at, &i, 4);
					}
					else
					{
						const std::uint32_t u = p.Kind == SC::ShaderLabParamKind::Bool
							? (value >= 0.5 ? 1u : 0u)
							: static_cast<std::uint32_t>(std::max<long>(std::lround(value), 0));
						std::memcpy(bytes.data() + at, &u, 4);
					}
				}
			}

			return bytes;
		}

		void Record(RenderFeatureContext& context, RenderFeatureStage stage)
		{
			const auto& view = context.View();

			if (Instances.empty() || view.Width == 0 || view.Height == 0)
			{
				return;
			}

			std::optional<Swim::Render::GraphTexture> mask;
			bool maskAvailable = false;

			for (const auto& instance : Instances)
			{
				R::ShaderKind kind;
				SC::ShaderLabParamLayout layout;

				{
					std::lock_guard lock(Mutex);
					auto it = Shaders.find(instance.Shader);

					if (it == Shaders.end() || it->second.Version == 0 || it->second.Disabled)
					{
						continue;
					}

					kind = it->second.Kind;
					layout = it->second.Layout;
				}

				const bool screen = kind == R::ShaderKind::Screen;

				if (screen != (stage == RenderFeatureStage::AfterPostProcess))
				{
					continue;
				}

				try
				{
					auto& graph = context.Graph();

					if (!mask)
					{
						mask = context.Mask();
						maskAvailable = mask.has_value();

						if (!mask)
						{
							mask = context.CreateTexture(Swim::Rhi::Format::R32Uint, 1, 1, "Shader lab mask (none)");
							context.Compute("LookFillMask").Storage("Output", *mask).Dispatch(1, 1);
						}
					}

					FrameData frame;
					frame.ViewProjection = FromRowMajor(view.ViewProjection);
					frame.InvViewProjection = glm::inverse(frame.ViewProjection);
					frame.PrevViewProjection = FromRowMajor(view.PreviousViewProjection);
					frame.FromObject = instance.Transform;
					frame.ToObject = glm::inverse(instance.Transform);
					frame.Camera = { view.Position[0], view.Position[1], view.Position[2], view.Time };
					frame.Sun = { view.SunDirection[0], view.SunDirection[1], view.SunDirection[2], 0.0f };
					frame.SunColor = { view.SunColor[0], view.SunColor[1], view.SunColor[2], 1.0f };
					frame.Viewport = { float(view.Width), float(view.Height), 1.0f / float(view.Width), 1.0f / float(view.Height) };
					frame.Clip = { instance.Local, instance.Progress, instance.Opacity, float(view.Frame) };
					frame.Info = { instance.Shape == R::ShaderShape::Sphere ? 1u : 0u, std::clamp(instance.Steps, 1u, 256u),
						maskAvailable ? 1u : 0u, instance.Mask };

					std::vector<std::uint32_t> texels;

					for (const auto& p : layout.Params)
					{
						if (p.Kind != SC::ShaderLabParamKind::Texture || p.Slot >= MaxImages)
						{
							continue;
						}

						fs::path path;

						if (auto found = instance.Images.find(p.Id); found != instance.Images.end())
						{
							path = found->second;
						}

						const auto& image = ImageAt(path);
						frame.Images[p.Slot] = { static_cast<std::uint32_t>(texels.size()), image.Width, image.Height, 0u };
						texels.insert(texels.end(), image.Texels.begin(), image.Texels.end());
					}

					if (texels.empty())
					{
						texels.push_back(0u);
					}

					const auto params = Pack(layout, instance.Values);
					const auto usage = Swim::Rhi::BufferUsage::Storage;
					const auto frameBuffer = graph.CreateUpload(std::as_bytes(std::span(&frame, 1)), "Shader lab frame", usage, 16);
					const auto paramBuffer = graph.CreateUpload(std::span(params), "Shader lab params", usage, 16);
					const auto imageBuffer = graph.CreateUpload(std::as_bytes(std::span(texels)), "Shader lab images", usage, 4);
					const auto source = context.Color();
					const auto target = context.CreateColorTarget("Shader lab " + instance.Shader);
					context.Compute(ProgramName(instance.Shader))
						.Buffer("LabFrame", frameBuffer)
						.Buffer("LabParams", paramBuffer)
						.Buffer("LabImages", imageBuffer)
						.Texture("LabSource", source)
						.Texture("LabDepth", context.Depth())
						.Texture("LabMask", *mask)
						.Sampler("LabLinear", "LinearClamp")
						.Storage("LabOutput", target)
						.Dispatch(view.Width, view.Height);
					context.SetColor(target);
				}
				catch (const std::exception& error)
				{
					Disable(instance.Shader, error.what());
				}
			}
		}

		// Shaders whose pass ran over budget on the GPU last frame.
		void Watch()
		{
			std::map<std::string, double> spent;
			constexpr std::string_view prefix = "Feature Lab_";

			for (const auto& pass : Desc.Renderer->GetStats().GpuPasses)
			{
				if (pass.Name.starts_with(prefix))
				{
					spent[pass.Name.substr(prefix.size())] += pass.Milliseconds;
				}
			}

			for (const auto& [id, milliseconds] : spent)
			{
				if (milliseconds > Desc.DisableMilliseconds)
				{
					char text[96];
					std::snprintf(
						text, sizeof(text), "%.1f ms on the GPU in one frame (budget %.0f ms)", milliseconds, Desc.DisableMilliseconds);
					Disable(id, text);
				}
			}
		}
	};

	ShaderLab::ShaderLab(ShaderLabDesc desc) : impl(std::make_unique<Impl>())
	{
		impl->Desc = std::move(desc);
		std::error_code error;
		auto& compiler = impl->Desc.Compiler;

		if (compiler.CacheRoot.empty())
		{
			compiler.CacheRoot = fs::temp_directory_path(error) / "shader-lab-cache";
		}

		impl->Active = !compiler.Compiler.empty() && fs::is_regular_file(compiler.Compiler, error);

		// The bytecode the renderer runs: DXIL only on D3D12 (a DXC folder alone must not make a
		// SPIR-V renderer load DXIL), and D3D12 cannot run the lab without one.
		if (impl->Desc.Renderer != nullptr)
		{
			if (impl->Desc.Renderer->GetRenderDevice().GetAdapterInfo().Api != Swim::Rhi::GraphicsApi::D3D12)
			{
				compiler.DxcDirectory.clear();
			}
			else if (compiler.DxcDirectory.empty())
			{
				impl->Active = false;
				impl->Inactive = "no DXC folder (set the lab's DxcDirectory; this renderer runs DXIL)";
			}
		}
		impl->IncludeFolder = compiler.CacheRoot / "lab-include";
		const auto include = impl->IncludeFolder / "ShaderLab.slang";

		// Rewritten only when it changed, so cached compiles stay valid.
		if (ReadText(include) != ShaderLabSources::Include())
		{
			WriteText(include, ShaderLabSources::Include());
		}

		fs::create_directories(impl->Desc.Folder, error);

		if (impl->Desc.Renderer != nullptr)
		{
			impl->SceneFeature = std::make_shared<Impl::Feature>(*impl, RenderFeatureStage::BeforePostProcess);
			impl->ScreenFeature = std::make_shared<Impl::Feature>(*impl, RenderFeatureStage::AfterPostProcess);
			impl->Desc.Renderer->AddFeature(impl->SceneFeature);
			impl->Desc.Renderer->AddFeature(impl->ScreenFeature);
		}

		impl->Worker = std::thread(
			[lab = impl.get()]
			{
				lab->Run();
			});
	}

	ShaderLab::~ShaderLab()
	{
		{
			std::lock_guard lock(impl->Mutex);
			impl->Stopping = true;
		}

		impl->Wake.notify_all();

		if (impl->Worker.joinable())
		{
			impl->Worker.join();
		}

		if (impl->Desc.Renderer != nullptr)
		{
			impl->Desc.Renderer->RemoveFeature(impl->SceneFeature.get());
			impl->Desc.Renderer->RemoveFeature(impl->ScreenFeature.get());
		}
	}

	bool ShaderLab::IsActive() const
	{
		return impl->Active;
	}

	void ShaderLab::Update()
	{
		std::vector<Impl::Finished> done;

		{
			std::lock_guard lock(impl->Mutex);
			done.swap(impl->Done);
		}

		for (auto& finished : done)
		{
			impl->Deliver(std::move(finished));
		}

		if (impl->Desc.Renderer != nullptr)
		{
			impl->Watch();
		}
	}

	void ShaderLab::SetInstances(std::vector<ShaderLabInstance> instances)
	{
		impl->Instances = std::move(instances);
	}

	ShaderLabInstance ShaderLab::FromView(const R::EditShaderView& view, const fs::path& root)
	{
		ShaderLabInstance instance;
		instance.Shader = view.Shader;
		instance.Local = static_cast<float>(view.Local);
		instance.Progress = static_cast<float>(view.Progress);
		instance.Opacity = view.Opacity;
		instance.Values = view.Values;
		instance.Shape = view.Shape;
		instance.Steps = view.Steps;
		instance.Mask = view.Mask;

		for (const auto& [id, path] : view.Images)
		{
			const fs::path file(path);
			instance.Images[id] = file.is_absolute() || root.empty() ? file : root / file;
		}

		auto transform = glm::translate(glm::mat4(1.0f), glm::vec3(view.Position[0], view.Position[1], view.Position[2]));
		transform = glm::rotate(transform, glm::radians(view.Rotation[1]), glm::vec3(0.0f, 1.0f, 0.0f));
		transform = glm::rotate(transform, glm::radians(view.Rotation[0]), glm::vec3(1.0f, 0.0f, 0.0f));
		transform = glm::rotate(transform, glm::radians(view.Rotation[2]), glm::vec3(0.0f, 0.0f, 1.0f));
		instance.Transform = glm::scale(transform, glm::max(glm::vec3(view.Scale[0], view.Scale[1], view.Scale[2]), glm::vec3(1e-4f)));
		return instance;
	}

	std::vector<std::byte> ShaderLab::PackParams(std::string_view shader, const std::map<std::string, float>& values) const
	{
		SC::ShaderLabParamLayout layout;

		{
			std::lock_guard lock(impl->Mutex);
			auto it = impl->Shaders.find(shader);

			if (it == impl->Shaders.end() || it->second.Version == 0)
			{
				return {};
			}

			layout = it->second.Layout;
		}

		return impl->Pack(layout, values);
	}

	std::string ShaderLab::ProgramName(std::string_view shader)
	{
		return "Lab_" + std::string(shader);
	}

	std::vector<std::string> ShaderLab::List() const
	{
		std::lock_guard lock(impl->Mutex);
		std::vector<std::string> ids;

		for (const auto& [id, shader] : impl->Shaders)
		{
			ids.push_back(id);
		}

		return ids;
	}

	std::optional<R::ShaderStatus> ShaderLab::Status(std::string_view id) const
	{
		std::lock_guard lock(impl->Mutex);
		auto it = impl->Shaders.find(id);

		if (it == impl->Shaders.end())
		{
			return std::nullopt;
		}

		return impl->StatusOf(it->second);
	}

	std::vector<R::ShaderTemplate> ShaderLab::Templates() const
	{
		std::vector<R::ShaderTemplate> templates;

		for (const auto& entry : ShaderLabSources::Templates())
		{
			templates.push_back({ entry.Id, entry.Name, entry.Kind, entry.Description });
		}

		return templates;
	}

	R::ShaderStatus ShaderLab::Create(const R::ShaderCreateDesc& desc)
	{
		if (!ValidId(desc.Id))
		{
			throw std::invalid_argument("shader ids are letters, digits, '-' and '_' (up to 64)");
		}

		const auto folder = impl->Desc.Folder / desc.Id;
		std::error_code error;

		if (fs::exists(folder, error))
		{
			throw std::invalid_argument("a shader named '" + desc.Id + "' already exists");
		}

		auto kind = desc.Kind;
		std::string source = desc.Source;

		if (source.empty())
		{
			const auto* entry = FindTemplate(desc.Template.empty() ? BasicTemplate(kind) : desc.Template);

			if (entry == nullptr)
			{
				throw std::invalid_argument("no template '" + desc.Template + "'");
			}

			kind = entry->Kind;
			source = entry->Source;
		}

		// effect.json is the package manifest the effect library reads as is.
		auto meta = Json::MakeObject();
		meta["id"] = desc.Id;
		meta["name"] = desc.Name.empty() ? desc.Id : desc.Name;
		meta["kind"] = R::ToString(kind);
		meta["folder"] = "Shader Lab";
		meta["description"] = "";
		meta["tags"] = Json::MakeArray();
		meta["version"] = "0.1.0";
		meta["shader"] = "shader.slang";

		std::lock_guard lock(impl->Mutex);

		if (!WriteText(folder / "effect.json", meta.Dump(2) + "\n") || !WriteText(folder / "shader.slang", source))
		{
			throw std::runtime_error("cannot write " + folder.string());
		}

		auto& shader = impl->Shaders[desc.Id];
		shader.Id = desc.Id;
		shader.Name = meta["name"].AsString();
		shader.Kind = kind;
		shader.SourceTime = WriteTime(folder / "shader.slang");
		shader.MetaTime = WriteTime(folder / "effect.json");
		shader.Queued = true;
		impl->Wake.notify_one();
		return impl->StatusOf(shader);
	}

	std::string ShaderLab::Read(std::string_view id) const
	{
		return ValidId(id) ? ReadText(impl->Desc.Folder / std::string(id) / "shader.slang") : std::string();
	}

	void ShaderLab::Write(std::string_view id, std::string_view source)
	{
		const auto path = impl->Desc.Folder / std::string(id) / "shader.slang";
		std::error_code error;

		if (!ValidId(id) || !fs::is_regular_file(path, error))
		{
			throw std::invalid_argument("no shader '" + std::string(id) + "'");
		}

		std::lock_guard lock(impl->Mutex);

		if (!WriteText(path, source))
		{
			throw std::runtime_error("cannot write " + path.string());
		}

		auto& shader = impl->Shaders[std::string(id)];

		if (shader.Id.empty())
		{
			shader.Id = std::string(id);
			impl->ReadMeta(shader);
		}

		shader.SourceTime = WriteTime(path);
		shader.Queued = true;
		impl->Wake.notify_one();
	}

	void ShaderLab::WhenCompiled(std::string_view id, std::function<void(const R::ShaderStatus&)> done)
	{
		std::unique_lock lock(impl->Mutex);
		auto it = impl->Shaders.find(id);

		if (it == impl->Shaders.end())
		{
			lock.unlock();
			R::ShaderStatus missing;
			missing.Id = std::string(id);
			missing.Errors.push_back({ "error", "", 0, 0, "no shader '" + std::string(id) + "'" });
			done(missing);
			return;
		}

		if (it->second.Compiling || it->second.Queued)
		{
			it->second.Waiters.push_back(std::move(done));
			return;
		}

		const auto status = impl->StatusOf(it->second);
		lock.unlock();
		done(status);
	}

	void ShaderLab::Rescan()
	{
		std::lock_guard lock(impl->Mutex);
		impl->RescanNow = true;
		impl->Wake.notify_one();
	}

} // namespace Engine
