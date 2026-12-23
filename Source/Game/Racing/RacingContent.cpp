#include "Game/Racing/RacingContent.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Platform/Thread.h"
#include "Game/Racing/BoostMeter.h"
#include "Game/Racing/CarDamage.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/RacingWork.h"

#include <glm/gtc/matrix_transform.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <cmath>
#include <utility>

namespace Game::Racing
{

	namespace
	{

		PreparedMaterial::Image PrepareImage(const std::string& name, const TextureImage* image, const std::vector<std::uint8_t>* pixels, int size, bool srgb, bool mips, std::uint32_t levels = 32)
		{
			if (image)
			{
				return { name, Engine::MakeTextureAsset(static_cast<std::uint32_t>(image->Width), static_cast<std::uint32_t>(image->Height),
								   std::span<const std::uint8_t>(image->Pixels), srgb, mips, levels) };
			}

			if (pixels)
			{
				return { name, Engine::MakeTextureAsset(static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size), std::span<const std::uint8_t>(*pixels), srgb, mips) };
			}

			return {};
		}

		TextureHandle Publish(Engine::RenderServices& render, PreparedMaterial::Image& image)
		{
			return image.Name.empty() ? TextureHandle{} : render.Meshes->RegisterTexture(image.Name, std::move(image.Asset));
		}

		std::uint32_t Upsert(Engine::RenderServices& render, const Engine::MaterialDesc& desc)
		{
			const std::uint32_t existing = render.Materials->FindByName(desc.Name);

			if (existing != render.Materials->GetDefault() && render.Materials->Find(existing))
			{
				render.Materials->Update(existing, desc);
				return existing;
			}

			return render.Materials->Create(desc);
		}

		std::map<BodyStyle, CarMeshes>& CarCache()
		{
			static std::map<BodyStyle, CarMeshes> cache;
			return cache;
		}

		std::map<std::string, std::uint32_t>& MaterialCache()
		{
			static std::map<std::string, std::uint32_t> cache;
			return cache;
		}

		const char* StyleKey(BodyStyle style)
		{
			static const char* names[] = { "hatch", "coupe", "muscle", "super", "hotrod", "monster", "pickup", "rally", "gt", "interceptor", "sedan", "van", "bus",
				"truck", "taxi" };
			const int i = static_cast<int>(style);
			return i >= 0 && i < static_cast<int>(BodyStyle::Count) ? names[i] : "car";
		}

	} // namespace

	PreparedMaterial PrepareMaterial(const MaterialSpec& spec)
	{
		PreparedMaterial out;
		Engine::MaterialDesc& desc = out.Desc;
		desc.Name = spec.Name;
		desc.BaseColor = { spec.Tint.r, spec.Tint.g, spec.Tint.b, 1.0f };
		desc.Metallic = spec.Metallic;
		desc.Roughness = spec.Roughness;
		desc.Emissive = { spec.EmissiveFactor.r, spec.EmissiveFactor.g, spec.EmissiveFactor.b };
		desc.PointSampled = spec.PointSampled;
		desc.Atlas = spec.Cells > 0;
		desc.DoubleSided = spec.DoubleSided;
		desc.Rain = spec.Masked ? Engine::SurfaceRain::None : spec.Body ? Engine::SurfaceRain::Body : Engine::SurfaceRain::World;

		if (spec.Masked)
		{
			desc.Blend = Engine::MaterialBlend::Masked;
			desc.AlphaCutoff = spec.Cutoff;
		}

		desc.NormalScale = spec.NormalScale;
		desc.Water = spec.Water;
		desc.WaterFlow = spec.Flow;
		desc.LandTile = spec.LandTile;
		desc.CarPaint = spec.CarPaint;
		desc.PaintEffect = { spec.PaintEffect.r, spec.PaintEffect.g, spec.PaintEffect.b, spec.PaintEffect.a };
		// Down to 8 texels a cell: any fewer and the blend at its rim reaches the next one.
		const auto levelsOf = [&](const TextureImage* image) { return spec.Cells > 0 && image ? static_cast<std::uint32_t>(std::max(1, static_cast<int>(std::log2(static_cast<float>(image->Width / spec.Cells))) - 2)) : 32u; };
		out.Color = PrepareImage(spec.Name + "/color", spec.Color, spec.ColorPixels, spec.PixelsSize, true, spec.Mips, levelsOf(spec.Color));
		out.Surface = PrepareImage(spec.Name + "/surface", spec.Surface, spec.SurfacePixels, spec.PixelsSize, false, spec.Mips, levelsOf(spec.Surface));
		out.Emissive = PrepareImage(spec.Name + "/emissive", spec.Emissive, spec.EmissivePixels, spec.PixelsSize, true, spec.Mips, levelsOf(spec.Emissive));
		out.Normal = PrepareImage(spec.Name + "/normal", spec.Normal, nullptr, 0, false, spec.Mips);
		return out;
	}

	std::uint32_t RegisterMaterial(Engine::RenderServices& render, PreparedMaterial material)
	{
		material.Desc.BaseColorTexture = Publish(render, material.Color);
		material.Desc.MetallicRoughnessTexture = Publish(render, material.Surface);
		material.Desc.EmissiveTexture = Publish(render, material.Emissive);
		material.Desc.NormalTexture = Publish(render, material.Normal);
		return Upsert(render, material.Desc);
	}

	std::uint32_t MakeMaterial(Engine::RenderServices& render, const MaterialSpec& spec)
	{
		return RegisterMaterial(render, PrepareMaterial(spec));
	}

	std::uint32_t MakeColorMaterial(Engine::RenderServices& render, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive, bool transparent, float alpha)
	{
		return RegisterMaterial(render, PrepareColorMaterial(name, color, metallic, roughness, emissive, transparent, alpha));
	}

	PreparedMaterial PrepareColorMaterial(const std::string& name, const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive,
		bool transparent, float alpha)
	{
		PreparedMaterial out;
		Engine::MaterialDesc& desc = out.Desc;
		desc.Name = name;
		desc.BaseColor = { color.r, color.g, color.b, alpha };
		desc.Metallic = metallic;
		desc.Roughness = roughness;
		desc.Emissive = { emissive.r, emissive.g, emissive.b };
		desc.Blend = transparent ? Engine::MaterialBlend::Transparent : Engine::MaterialBlend::Opaque;
		desc.DoubleSided = transparent;
		return out;
	}

	MeshHandle RegisterMesh(Engine::RenderServices& render, const std::string& name, const FlatMesh& mesh, float tileMetres)
	{
		return render.Meshes->Register(name, mesh.ToMeshData(tileMetres));
	}

	PreparedMesh PrepareMesh(std::string name, const FlatMesh& mesh, float tileMetres)
	{
		return { std::move(name), Engine::ProceduralMeshes::ToMeshAsset(mesh.ToMeshData(tileMetres)) };
	}

	namespace
	{

		// In the order of CarMeshes and TrafficMeshes.
		std::vector<PreparedMesh> PrepareCar(BodyStyle style)
		{
			const std::string base = std::string("Racing/Car/") + StyleKey(style);
			const FlatMesh body = BuildCarBody(style, false);
			std::vector<PreparedMesh> out;
			out.push_back(PrepareMesh(base, body));
			out.push_back(PrepareMesh(base + "/wreck", CrumpleBody(body, style, 7u)));
			out.push_back(PrepareMesh(base + "/wheelF", BuildWheel(style, false)));
			out.push_back(PrepareMesh(base + "/wheelR", BuildWheel(style, true)));
			return out;
		}

		std::vector<PreparedMesh> PrepareTraffic(BodyStyle style)
		{
			const std::string base = std::string("Racing/Traffic/") + StyleKey(style);
			const FlatMesh body = BuildCarBody(style, true);
			std::vector<PreparedMesh> out;
			out.push_back(PrepareMesh(base, body));
			out.push_back(PrepareMesh(base + "/wreck", CrumpleBody(body, style, 11u)));
			out.push_back(PrepareMesh(base + "/bare", BuildCarBody(style, false)));
			out.push_back(PrepareMesh(base + "/wheelF", BuildWheel(style, false)));
			out.push_back(PrepareMesh(base + "/wheelR", BuildWheel(style, true)));
			return out;
		}

		MeshHandle Publish(Engine::RenderServices& render, PreparedMesh& mesh)
		{
			return render.Meshes->Register(mesh.Name, std::move(mesh.Asset));
		}

		const CarMeshes& RegisterCar(Engine::RenderServices& render, BodyStyle style, std::vector<PreparedMesh> meshes)
		{
			return CarCache()[style] = { Publish(render, meshes[0]), Publish(render, meshes[1]), Publish(render, meshes[2]), Publish(render, meshes[3]) };
		}

		std::map<BodyStyle, TrafficMeshes>& TrafficCache()
		{
			static std::map<BodyStyle, TrafficMeshes> cache;
			return cache;
		}

		const TrafficMeshes& RegisterTraffic(Engine::RenderServices& render, BodyStyle style, std::vector<PreparedMesh> meshes)
		{
			const float bottom = meshes[0].Asset.Bounds.Min[1];
			return TrafficCache()[style] = { Publish(render, meshes[0]), Publish(render, meshes[1]), Publish(render, meshes[2]), Publish(render, meshes[3]),
					   Publish(render, meshes[4]), bottom };
		}

	} // namespace

	const CarMeshes& GetCarMeshes(Engine::RenderServices& render, BodyStyle style)
	{
		auto& cache = CarCache();
		const auto found = cache.find(style);

		if (found != cache.end() && render.Meshes->Find(std::string("Racing/Car/") + StyleKey(style)))
		{
			return found->second;
		}

		return RegisterCar(render, style, PrepareCar(style));
	}

	namespace
	{

		PreparedMaterial PreparePaint(const std::string& name, const PaletteImages& images, bool brake, const glm::vec4* effect)
		{
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &images.Color;
			spec.Cells = PaletteGrid;
			spec.Surface = &images.Surface;
			spec.Emissive = &images.Emissive;
			spec.EmissiveFactor = glm::vec3(brake ? 9.0f : 6.0f);
			spec.Body = true;
			spec.CarPaint = effect != nullptr;
			spec.PaintEffect = effect ? *effect : glm::vec4(0.0f);
			spec.Metallic = 1.0f;
			spec.Roughness = 1.0f;
			return PrepareMaterial(spec);
		}

		PreparedMaterial PrepareTrafficPaint(const std::string& name, const glm::vec3& paint) { return PreparePaint(name, MakeCarPalette(paint, paint * 0.7f, false, 0.4f), false, nullptr); }

		std::string LookName(const CarLook& look, bool brake) { return "Racing/Paint/" + LookKey(look) + (brake ? "/brake" : ""); }

		PreparedMaterial PrepareLook(const CarLook& look, bool brake)
		{
			const glm::vec4 effect = PaintEffectOf(look);
			return PreparePaint(LookName(look, brake), MakeCarPalette(look, brake), brake, &effect);
		}

		std::uint32_t KeptMaterial(Engine::RenderServices& render, const std::string& name, const std::function<PreparedMaterial()>& prepare)
		{
			auto& cache = MaterialCache();
			const auto found = cache.find(name);

			if (found != cache.end() && render.Materials->Find(found->second))
			{
				return found->second;
			}

			const std::uint32_t id = RegisterMaterial(render, prepare());
			cache[name] = id;
			return id;
		}

	} // namespace

	std::uint32_t GetCarMaterial(Engine::RenderServices& render, const CarLook& look)
	{
		return KeptMaterial(render, LookName(look, false), [&] { return PrepareLook(look, false); });
	}

	std::uint32_t GetCarBrakeMaterial(Engine::RenderServices& render, const CarLook& look)
	{
		return KeptMaterial(render, LookName(look, true), [&] { return PrepareLook(look, true); });
	}

	std::uint32_t GetPlainCarMaterial(Engine::RenderServices& render, const std::string& key, const glm::vec3& paint, const glm::vec3& stripe)
	{
		const std::string name = "Racing/Paint/" + key;
		return KeptMaterial(render, name, [&] { return PreparePaint(name, MakeCarPalette(paint, stripe, false, 0.1f), false, nullptr); });
	}

	std::uint32_t GetBurntCarMaterial(Engine::RenderServices& render)
	{
		const std::string name = "Racing/Paint/burnt";
		return KeptMaterial(render, name, [&] { return PreparePaint(name, MakeBurntPalette(), false, nullptr); });
	}

	const TrafficMeshes& GetTrafficMeshes(Engine::RenderServices& render, BodyStyle style)
	{
		auto& cache = TrafficCache();
		const std::string base = std::string("Racing/Traffic/") + StyleKey(style);
		const auto found = cache.find(style);

		if (found != cache.end() && render.Meshes->Find(base))
		{
			return found->second;
		}

		return RegisterTraffic(render, style, PrepareTraffic(style));
	}

	namespace
	{

		glm::vec3 TrafficPaint(int index)
		{
			static const glm::vec3 paints[TrafficPaintCount] = {
				{ 0.42f, 0.44f, 0.46f }, // Gunmetal.
				{ 0.62f, 0.6f, 0.55f },	 // Faded beige.
				{ 0.2f, 0.26f, 0.38f },	 // Navy.
				{ 0.45f, 0.12f, 0.1f },	 // Oxblood.
				{ 0.25f, 0.33f, 0.22f }, // Olive.
				{ 0.78f, 0.77f, 0.72f }, // Dirty white.
				{ 0.1f, 0.1f, 0.11f },	 // Black.
				{ 0.55f, 0.47f, 0.3f },	 // Bronze-brown.
				{ 0.35f, 0.42f, 0.5f },	 // Slate blue.
				{ 0.6f, 0.52f, 0.18f },	 // Mustard.
			};
			return paints[((index % TrafficPaintCount) + TrafficPaintCount) % TrafficPaintCount];
		}

		std::string TrafficPaintName(int index)
		{
			return "Racing/Paint/traffic" + std::to_string(((index % TrafficPaintCount) + TrafficPaintCount) % TrafficPaintCount);
		}

	} // namespace

	std::uint32_t GetTrafficMaterial(Engine::RenderServices& render, int index)
	{
		const glm::vec3 paint = TrafficPaint(index);
		return KeptMaterial(render, TrafficPaintName(index), [&] { return PrepareTrafficPaint(TrafficPaintName(index), paint); });
	}

	namespace
	{

		struct VehicleJob
		{
			struct Part
			{
				enum class Kind : std::uint8_t
				{
					Car,
					Traffic,
					Paint,
					Hud,
				};

				Kind What = Kind::Car;
				BodyStyle Style = BodyStyle::Hatch;
				std::vector<PreparedMesh> Meshes;
				std::vector<PreparedMaterial> Paints;
				std::vector<PreparedPicture> Pictures;
			};

			Swim::Jobs::BackgroundTask<bool> Task;
			std::mutex Lock;
			std::vector<Part> Finished; // Under Lock: made, not published yet.
			std::vector<MeshHandle> Published;
			std::vector<TextureHandle> Textures;
			bool Started = false;
			bool Ready = false;
			std::uint64_t Serial = 0; // Of the UI (and renderer) they go to.
		};

		VehicleJob& Vehicles()
		{
			static VehicleJob job;
			static const bool stops = (AtShutdown([] { job.Task.Stop(); }), true);
			(void)stops;
			return job;
		}

	} // namespace

	void VehicleContent::Start(Engine::RenderServices& render, const std::filesystem::path& textures, std::vector<MaterialMaker> extras)
	{
		VehicleJob& job = Vehicles();

		// A renderer that started over (another device) has none of it any more.
		if (const std::uint64_t serial = render.Ui ? render.Ui->GetSerial() : 0; serial != job.Serial)
		{
			job.Serial = serial;
			job.Task.Stop();
			job.Finished.clear();
			job.Started = job.Ready = false;
		}

		if (job.Started || !render.HasRenderer())
		{
			return;
		}

		job.Started = true;
		job.Published.clear();
		job.Textures.clear();
		job.Task.Start("Racing vehicles",
			[&job, textures, extras = std::move(extras)](const std::atomic<bool>& cancelled)
			{
				Swim::Platform::SetCurrentThreadBackground();
				LoadTimer timer("vehicles, made");
				LoadTextureDetail(textures);
				const int styles = static_cast<int>(BodyStyle::Count);
				const int count = styles * 2 + TrafficPaintCount + PaintCount * 2 + static_cast<int>(extras.size());
				ForEachTask(count + 1,
					[&](int i)
					{
						if (cancelled.load(std::memory_order_relaxed))
						{
							return;
						}

						VehicleJob::Part part;

						if (i == count)
						{
							part.What = VehicleJob::Part::Kind::Hud;
							part.Pictures = PrepareBoostMeter(textures);
						}
						else if (i < styles)
						{
							part.Style = static_cast<BodyStyle>(i);
							part.Meshes = PrepareCar(part.Style);
							WholeBody(part.Style); // For the dents.
						}
						else if (i < styles * 2)
						{
							part.What = VehicleJob::Part::Kind::Traffic;
							part.Style = static_cast<BodyStyle>(i - styles);
							part.Meshes = PrepareTraffic(part.Style);
						}
						else
						{
							part.What = VehicleJob::Part::Kind::Paint;
							const int k = i - styles * 2;

							if (k < TrafficPaintCount)
							{
								const glm::vec3 paint = TrafficPaint(k);
								part.Paints.push_back(PrepareTrafficPaint(TrafficPaintName(k), paint));
							}
							else if (k >= TrafficPaintCount + PaintCount * 2)
							{
								part.Paints = extras[static_cast<std::size_t>(k - TrafficPaintCount - PaintCount * 2)]();
							}
							else
							{
								// The paint shop, with the brake lights off and on, as the cars name them.
								const int paint = (k - TrafficPaintCount) / 2;
								const bool brake = (k - TrafficPaintCount) % 2 == 1;
								part.Paints.push_back(PrepareLook(CarLook{ paint }, brake));
							}
						}

						const std::lock_guard guard(job.Lock);
						job.Finished.push_back(std::move(part));
					});
				return true;
			});
	}

	bool VehicleContent::Update(Engine::RenderServices& render, double seconds)
	{
		VehicleJob& job = Vehicles();

		if (job.Ready || !job.Started)
		{
			return job.Ready;
		}

		// Read before looking at the list: what finishes after this is seen next time.
		const bool finished = job.Task.IsReady();
		const auto start = std::chrono::steady_clock::now();

		while (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < seconds)
		{
			VehicleJob::Part part;
			{
				const std::lock_guard guard(job.Lock);

				if (job.Finished.empty())
				{
					if (finished)
					{
						job.Ready = true;
						job.Task.Take();
					}

					return job.Ready;
				}

				part = std::move(job.Finished.back());
				job.Finished.pop_back();
			}

			switch (part.What)
			{
			case VehicleJob::Part::Kind::Car:
				if (!render.Meshes->Find(part.Meshes.front().Name)) // Else something needed it before.
				{
					const CarMeshes& meshes = RegisterCar(render, part.Style, std::move(part.Meshes));
					job.Published.insert(job.Published.end(), { meshes.Body, meshes.Wreck, meshes.WheelFront, meshes.WheelRear });
				}

				break;
			case VehicleJob::Part::Kind::Traffic:
				if (!render.Meshes->Find(part.Meshes.front().Name))
				{
					const TrafficMeshes& meshes = RegisterTraffic(render, part.Style, std::move(part.Meshes));
					job.Published.insert(job.Published.end(), { meshes.Body, meshes.Wreck, meshes.Bare, meshes.WheelFront, meshes.WheelRear });
				}

				break;
			case VehicleJob::Part::Kind::Hud:
				for (PreparedPicture& picture : part.Pictures)
				{
					if (!render.Meshes->FindTexture(picture.Name))
					{
						job.Textures.push_back(render.Meshes->RegisterTexture(picture.Name, std::move(picture.Asset)));
					}
				}

				break;
			case VehicleJob::Part::Kind::Paint:
			{
				auto& cache = MaterialCache();

				for (PreparedMaterial& material : part.Paints)
				{
					const std::string name = material.Desc.Name;

					if (const auto found = cache.find(name); found == cache.end() || !render.Materials->Find(found->second))
					{
						cache[name] = RegisterMaterial(render, std::move(material));
						job.Textures.push_back(render.Meshes->FindTexture(name + "/color"));
					}
				}

				break;
			}
			}
		}

		return false;
	}

	bool VehicleContent::IsReady()
	{
		return Vehicles().Ready;
	}

	bool VehicleContent::IsResident(Engine::RenderServices& render)
	{
		VehicleJob& job = Vehicles();

		if (!job.Ready)
		{
			return !render.HasRenderer();
		}

		std::erase_if(job.Published, [&](MeshHandle mesh) { return render.Meshes->IsResident(mesh); });
		std::erase_if(job.Textures, [&](TextureHandle texture) { return !texture || render.Meshes->IsResident(texture); });
		return job.Published.empty() && job.Textures.empty();
	}

	MeshHandle GetDebrisMesh(Engine::RenderServices& render, int kind)
	{
		const std::string name = "Racing/Debris/" + std::to_string(kind % 4);

		if (auto existing = render.Meshes->Find(name))
		{
			return existing;
		}

		return RegisterMesh(render, name, BuildDebrisPanel(kind));
	}

	MeshHandle GetTrophyMesh(Engine::RenderServices& render, int place)
	{
		const int swatch = place <= 0 ? SwGold : (place == 1 ? SwSilver : SwBronze);
		const std::string name = "Racing/Trophy/" + std::to_string(place);

		if (auto existing = render.Meshes->Find(name))
		{
			return existing;
		}

		return RegisterMesh(render, name, BuildTrophy(swatch));
	}

	MeshHandle GetCubeMesh(Engine::RenderServices& render)
	{
		return render.Meshes->Get(Engine::BuiltinMesh::Cube);
	}

	std::uint32_t GetTrophyMaterial(Engine::RenderServices& render)
	{
		return GetPlainCarMaterial(render, "trophy", glm::vec3(0.9f, 0.1f, 0.1f), glm::vec3(1.0f));
	}

} // namespace Game::Racing
