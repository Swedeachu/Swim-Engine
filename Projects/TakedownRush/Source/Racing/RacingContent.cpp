#include "Racing/RacingContent.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Racing/BoostMeter.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFiles.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		constexpr const char* PaintFile = "Materials/Cars/Paint.swimmat";
		constexpr const char* AccentFile = "Materials/Cars/Accent.swimmat";
		constexpr const char* RimsFile = "Materials/Cars/Rims.swimmat";
		constexpr const char* DetailsFile = "Materials/Cars/Details.swimmat";
		constexpr const char* TailLightsFile = "Materials/Cars/TailLights.swimmat";
		constexpr const char* BrakeLightsFile = "Materials/Cars/BrakeLights.swimmat";
		constexpr const char* BurntFile = "Materials/Cars/Burnt.swimmat";
		constexpr const char* CarMaterials[] = { PaintFile, AccentFile, RimsFile, DetailsFile, TailLightsFile, BrakeLightsFile, BurntFile };

		std::string RacerFile(BodyStyle style) { return std::string("Models/Cars/") + GetStyleFile(style) + ".glb"; }
		std::string RacerWreckFile(BodyStyle style) { return std::string("Models/Cars/Wrecks/") + GetStyleFile(style) + ".glb"; }
		std::string TrafficFile(BodyStyle style) { return std::string("Models/Traffic/") + GetStyleFile(style) + ".glb"; }
		std::string TrafficWreckFile(BodyStyle style) { return std::string("Models/Traffic/Wrecks/") + GetStyleFile(style) + ".glb"; }
		std::string TrafficPaintFile(int index)
		{
			constexpr int count = static_cast<int>(TrafficPaints.size());
			return std::string("Materials/Traffic/") + TrafficPaints[static_cast<std::size_t>(((index % count) + count) % count)] + ".swimmat";
		}

		Engine::MaterialDesc NeedMaterial(Engine::Scene& scene, const char* path)
		{
			Engine::MaterialDesc desc;

			if (Engine::SceneContent* content = scene.GetContent(); content && !content->GetMaterialDesc(path, desc))
			{
				content->Finish(scene);
				content->GetMaterialDesc(path, desc);
			}

			return desc;
		}

		CarParts PartsOf(const Engine::ModelKit& kit, const char* name)
		{
			CarParts out;

			if (const Engine::ModelPiece* piece = kit.Find(name))
			{
				for (std::size_t i = 0; i < std::min(piece->Parts.size(), piece->Geometry.size()); ++i)
				{
					if (const auto& corners = piece->Geometry[i]->Vertices; !corners.empty())
					{
						out.push_back({ piece->Parts[i].Mesh, CarPartOf(SwatchAt({ corners.front().TexCoord0[0], corners.front().TexCoord0[1] })) });
					}
				}
			}

			return out;
		}

		MeshHandle MeshOf(const Engine::ModelKit& kit, const char* name)
		{
			const Engine::ModelPiece* piece = kit.Find(name);
			return piece && !piece->Parts.empty() ? piece->Parts.front().Mesh : MeshHandle{};
		}

		// Kept as long as the content has the same kit: a model that is read again is taken over.
		template <typename Model>
		struct Kept
		{
			const Engine::ModelKit* From = nullptr;
			MeshHandle First;
			Model Made;
		};

		template <typename Model, typename Make>
		const Model& Keep(std::map<BodyStyle, Kept<Model>>& cache, BodyStyle style, const Engine::ModelKit& kit, Make&& make)
		{
			Kept<Model>& kept = cache[style];
			const MeshHandle first = MeshOf(kit, "Body");

			if (kept.From != &kit || !(kept.First == first))
			{
				kept = { &kit, first, make() };
			}

			return kept.Made;
		}

		float Linear(float srgb) { return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f); }

		std::array<float, 4> LinearColor(const glm::vec3& srgb) { return { Linear(srgb.r), Linear(srgb.g), Linear(srgb.b), 1.0f }; }

		// The surface of a finish: metal, roughness, how much flake.
		glm::vec3 SurfaceOf(PaintFinish finish)
		{
			switch (finish)
			{
			case PaintFinish::Metallic:
				return { 0.5f, 0.2f, 1.0f };
			case PaintFinish::Pearl:
				return { 0.18f, 0.12f, 0.5f };
			case PaintFinish::Candy:
				return { 0.78f, 0.13f, 0.3f };
			case PaintFinish::Satin:
				return { 0.4f, 0.4f, 0.0f };
			case PaintFinish::Matte:
				return { 0.0f, 0.68f, 0.0f };
			case PaintFinish::Chrome:
				return { 1.0f, 0.07f, 0.0f };
			case PaintFinish::Shift:
				return { 0.55f, 0.16f, 0.6f };
			default:
				return { 0.0f, 0.06f, 0.0f };
			}
		}

		struct RimLook
		{
			glm::vec3 Color;
			float Roughness;
			float Metallic;
		};

		RimLook LookOfRims(RimColor rims, const glm::vec3& body, const glm::vec3& accent)
		{
			switch (rims)
			{
			case RimColor::Gunmetal:
				return { { 0.36f, 0.37f, 0.4f }, 0.24f, 0.95f };
			case RimColor::Black:
				return { { 0.045f, 0.045f, 0.05f }, 0.16f, 0.2f };
			case RimColor::Gold:
				return { { 0.93f, 0.68f, 0.25f }, 0.2f, 1.0f };
			case RimColor::Bronze:
				return { { 0.62f, 0.4f, 0.24f }, 0.26f, 1.0f };
			case RimColor::Body:
				return { body, 0.14f, 0.25f };
			case RimColor::Accent:
				return { accent, 0.14f, 0.25f };
			default:
				return { { 0.84f, 0.85f, 0.88f }, 0.15f, 1.0f };
			}
		}

		// Whether a look shows an accent there (SwLivery on).
		bool Accented(int swatch, CarAccents accents)
		{
			const int bits = swatch - SwLivery + 1;

			switch (accents)
			{
			case CarAccents::Factory:
				return (bits & LiveryFactory) != 0;
			case CarAccents::Stripes:
				return (bits & LiveryStripes) != 0;
			case CarAccents::Flash:
				return (bits & LiveryFlash) != 0;
			case CarAccents::TwoTone:
				return (bits & LiveryTwoTone) != 0;
			case CarAccents::StripesAndFlash:
				return (bits & (LiveryStripes | LiveryFlash)) != 0;
			default:
				return false;
			}
		}

		std::array<float, 4> PaintEffectOf(const CarLook& look)
		{
			const PaintFinish finish = FinishOf(look);
			const glm::vec3 paint = GetPaint(look.Paint);
			glm::vec3 edge = paint;

			switch (finish)
			{
			case PaintFinish::Metallic:
				edge = paint * 0.5f;
				break;
			case PaintFinish::Pearl:
				// Toward a cool pink on light and cold colours, toward gold on warm ones.
				edge = glm::mix(paint, paint.r > paint.b + 0.2f ? glm::vec3(1.0f, 0.78f, 0.3f) : glm::vec3(0.7f, 0.62f, 0.95f), 0.5f);
				break;
			case PaintFinish::Candy:
				edge = paint * 0.38f;
				break;
			case PaintFinish::Satin:
				edge = paint * 0.75f;
				break;
			case PaintFinish::Shift:
				edge = glm::vec3(paint.b, paint.r, paint.g); // Round the colour wheel by a third.
				break;
			case PaintFinish::Gloss:
				edge = paint * 0.8f;
				break;
			default:
				break;
			}

			return { Linear(edge.r), Linear(edge.g), Linear(edge.b), SurfaceOf(finish).z };
		}

		// A variation of a material file, kept under its own name.
		std::uint32_t Vary(Engine::Scene& scene, const char* file, const std::string& name, const std::function<void(Engine::MaterialDesc&)>& change)
		{
			Engine::MaterialLibrary& library = *scene.GetRenderServices()->Materials;

			if (const std::uint32_t existing = library.FindByName(name); existing != library.GetDefault() && library.Find(existing))
			{
				return existing;
			}

			Engine::MaterialDesc desc = NeedMaterial(scene, file);
			desc.Name = name;
			change(desc);
			return library.Create(desc);
		}

	} // namespace

	const char* GetStyleFile(BodyStyle style)
	{
		constexpr const char* names[] = { "Hatch", "Coupe", "Muscle", "Super", "HotRod", "Monster", "Pickup", "Rally", "GrandTourer", "Interceptor", "Sedan", "Van", "Bus", "Truck", "Taxi" };
		static_assert(std::size(names) == static_cast<std::size_t>(BodyStyle::Count));
		return names[std::min(static_cast<std::size_t>(style), std::size(names) - 1)];
	}

	bool IsRacer(BodyStyle style) { return style < BodyStyle::Sedan; }

	bool IsTraffic(BodyStyle style)
	{
		return !IsRacer(style) || style == BodyStyle::Hatch || style == BodyStyle::Coupe || style == BodyStyle::Pickup;
	}

	int SwatchAt(const glm::vec2& uv)
	{
		const glm::ivec2 cell = glm::clamp(glm::ivec2(glm::floor(uv * static_cast<float>(PaletteGrid))), glm::ivec2(0), glm::ivec2(PaletteGrid - 1));
		return cell.y * PaletteGrid + cell.x;
	}

	int CarPartOf(int swatch)
	{
		if (swatch >= SwLivery)
		{
			return swatch;
		}

		switch (swatch)
		{
		case SwPaint:
		case SwPaintDark:
			return SwPaint;
		case SwDuo:
		case SwStripe:
		case SwAccent:
			return SwDuo;
		case SwRim:
		case SwTaillight:
			return swatch;
		default:
			return SwTrim;
		}
	}

	const CarModel& GetCarModel(Engine::Scene& scene, BodyStyle style)
	{
		static std::map<BodyStyle, Kept<CarModel>> cache;
		const Engine::ModelKit& whole = NeedKit(scene, RacerFile(style), true);
		return Keep(cache, style, whole,
			[&]
			{
				CarModel model;
				model.Body = PartsOf(whole, "Body");
				model.WheelFront = PartsOf(whole, "Wheel Front Right");
				model.WheelRear = PartsOf(whole, "Wheel Rear Right");
				model.Wreck = PartsOf(NeedKit(scene, RacerWreckFile(style), true), "Wreck");

				if (const Engine::ModelPiece* body = whole.Find("Body"))
				{
					model.Geometry = body->Geometry;
				}

				for (const Engine::ModelPiece& piece : whole.Pieces)
				{
					if (piece.Name.starts_with("Exhaust"))
					{
						model.Exhausts.emplace_back(piece.Rest[3]);
					}
				}

				return model;
			});
	}

	std::uint32_t CarPaint::Get(int part, bool braking) const
	{
		if (part >= SwLivery)
		{
			return Accented(part, Accents) ? Accent : Paint;
		}

		switch (part)
		{
		case SwPaint:
			return Paint;
		case SwDuo:
			return Accent;
		case SwRim:
			return Rims;
		case SwTaillight:
			return braking ? BrakeLights : TailLights;
		default:
			return Details;
		}
	}

	CarPaint GetCarPaint(Engine::Scene& scene, const CarLook& look)
	{
		CarPaint out;
		Engine::SceneContent* content = scene.GetContent();

		if (!content)
		{
			return out;
		}

		const PaintFinish finish = FinishOf(look);
		const glm::vec3 surface = SurfaceOf(finish);
		const glm::vec3 body = finish == PaintFinish::Chrome ? glm::mix(GetPaint(look.Paint), glm::vec3(0.95f), 0.25f) : GetPaint(look.Paint) * 0.96f;
		const glm::vec3 accent = AccentColorOf(look);
		const std::string name = "Racing/Paint/" + LookKey(look);
		out.Paint = Vary(scene, PaintFile, name,
			[&](Engine::MaterialDesc& desc)
			{
				desc.BaseColor = LinearColor(body);
				desc.Metallic = surface.x;
				desc.Roughness = surface.y;
				desc.PaintEffect = PaintEffectOf(look);
			});
		out.Accent = Vary(scene, AccentFile, name + "/accent",
			[&](Engine::MaterialDesc& desc)
			{
				// The accents lie under the same lacquer, but stay flat colour.
				desc.BaseColor = LinearColor(accent);
				desc.Roughness = std::max(surface.y, 0.08f);
			});
		out.Rims = Vary(scene, RimsFile, name + "/rims",
			[&](Engine::MaterialDesc& desc)
			{
				const RimLook rims = LookOfRims(RimsOf(look), body, accent);
				desc.BaseColor = LinearColor(rims.Color);
				desc.Metallic = rims.Metallic;
				desc.Roughness = rims.Roughness;
			});
		out.Details = content->GetMaterial(DetailsFile);
		out.TailLights = content->GetMaterial(TailLightsFile);
		out.BrakeLights = content->GetMaterial(BrakeLightsFile);
		out.Accents = look.Accents;
		return out;
	}

	CarPaint GetBurntPaint(Engine::Scene& scene)
	{
		CarPaint out;

		if (Engine::SceneContent* content = scene.GetContent())
		{
			out.Paint = out.Accent = out.Rims = out.Details = out.TailLights = out.BrakeLights = content->GetMaterial(BurntFile);
		}

		return out;
	}

	std::vector<Engine::MeshRendererPart> Dress(const CarParts& parts, const CarPaint& paint, bool braking)
	{
		std::vector<Engine::MeshRendererPart> out;
		out.reserve(parts.size());

		for (const CarPart& part : parts)
		{
			out.push_back({ part.Mesh, paint.Get(part.Swatch, braking) });
		}

		return out;
	}

	const TrafficModel& GetTrafficModel(Engine::Scene& scene, BodyStyle style)
	{
		static std::map<BodyStyle, Kept<TrafficModel>> cache;
		const Engine::ModelKit& whole = NeedKit(scene, TrafficFile(style));
		return Keep(cache, style, whole,
			[&]
			{
				TrafficModel model;
				model.Body = MeshOf(whole, "Body");
				model.WheelFront = MeshOf(whole, "Wheel Front Right");
				model.WheelRear = MeshOf(whole, "Wheel Rear Right");
				model.Wreck = MeshOf(NeedKit(scene, TrafficWreckFile(style)), "Wreck");

				for (const char* wheel : { "Wheel Front Right", "Wheel Rear Right" })
				{
					if (const Engine::ModelPiece* piece = whole.Find(wheel))
					{
						model.Bottom = std::min(model.Bottom, piece->Rest[3].y + piece->BoundsMin.y);
					}
				}

				return model;
			});
	}

	std::uint32_t GetTrafficMaterial(Engine::Scene& scene, int index)
	{
		Engine::SceneContent* content = scene.GetContent();
		return content ? content->GetMaterial(TrafficPaintFile(index)) : 0;
	}

	namespace
	{

		struct VehicleJob
		{
			std::vector<MeshHandle> Meshes;	 // On their way to the GPU.
			std::vector<TextureHandle> Textures;
			bool Started = false;
			bool Ready = false;
			std::uint64_t Serial = 0; // Of the UI (and renderer) they go to.
		};

		VehicleJob& Vehicles()
		{
			static VehicleJob job;
			return job;
		}

		// All the files, once each. False while any is still being read.
		bool ReadVehicles(Engine::Scene& scene, VehicleJob& job)
		{
			Engine::SceneContent& content = *scene.GetContent();
			bool all = true;
			std::vector<MeshHandle> meshes;
			std::vector<TextureHandle> textures;
			const auto kit = [&](const std::string& path, bool geometry)
			{
				const Engine::ModelKit* found = content.GetKit(path, geometry);
				all = all && found;

				for (const Engine::ModelPiece& piece : found ? found->Pieces : std::vector<Engine::ModelPiece>{})
				{
					for (const Engine::MeshRendererPart& part : piece.Parts)
					{
						meshes.push_back(part.Mesh);
					}
				}
			};
			const auto material = [&](const std::string& path)
			{
				Engine::MaterialDesc desc;
				all = content.GetMaterialDesc(path, desc) && all;
				textures.insert(textures.end(), { desc.BaseColorTexture, desc.MetallicRoughnessTexture, desc.EmissiveTexture });
			};

			for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
			{
				const auto style = static_cast<BodyStyle>(i);

				if (IsRacer(style))
				{
					kit(RacerFile(style), true);
					kit(RacerWreckFile(style), true);
				}

				if (IsTraffic(style))
				{
					kit(TrafficFile(style), false);
					kit(TrafficWreckFile(style), false);
				}
			}

			kit(FlameFile, false);
			kit(DriverFile, false);

			for (const char* file : CarMaterials)
			{
				material(file);
			}

			for (std::size_t i = 0; i < TrafficPaints.size(); ++i)
			{
				material(TrafficPaintFile(static_cast<int>(i)));
			}

			// The HUD's come along: nobody asks for them before the race is there.
			for (const char* file : BoostPictures)
			{
				all = content.GetPicture(file).has_value() && all;
			}

			if (all)
			{
				job.Meshes = std::move(meshes);
				job.Textures.insert(job.Textures.end(), textures.begin(), textures.end());
			}

			return all;
		}

	} // namespace

	bool HasPictures(Engine::Scene& scene, const Engine::MaterialDesc& material)
	{
		const Engine::MeshLibrary& library = *scene.GetRenderServices()->Meshes;
		const TextureHandle textures[] = { material.BaseColorTexture, material.NormalTexture, material.MetallicRoughnessTexture, material.EmissiveTexture };
		return std::all_of(std::begin(textures), std::end(textures), [&](TextureHandle texture) { return !texture || library.IsResident(texture); });
	}

	const Engine::ModelKit& NeedKit(Engine::Scene& scene, const std::string& path, bool geometry)
	{
		static const Engine::ModelKit none;
		Engine::SceneContent* content = scene.GetContent();

		if (!content)
		{
			return none;
		}

		if (const Engine::ModelKit* kit = content->GetKit(path, geometry))
		{
			return *kit;
		}

		content->Finish(scene);
		const Engine::ModelKit* kit = content->GetKit(path, geometry);

		if (!kit)
		{
			std::cerr << "[Racing] " << path << " cannot be shown: " << content->GetError() << '\n';
		}

		return kit ? *kit : none;
	}
	std::vector<Engine::MeshRendererPart> GetKitParts(Engine::Scene& scene, const char* file, const std::string& node)
	{
		const Engine::ModelPiece* piece = NeedKit(scene, file).Find(node);
		return piece ? piece->Parts : std::vector<Engine::MeshRendererPart>();
	}

	void VehicleContent::Start(Engine::Scene& scene)
	{
		VehicleJob& job = Vehicles();
		Engine::RenderServices* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer() || !scene.GetContent())
		{
			return;
		}

		// A renderer that started over (another device) has none of it any more.
		if (const std::uint64_t serial = render->Ui ? render->Ui->GetSerial() : 0; serial != job.Serial)
		{
			job.Serial = serial;
			job.Started = job.Ready = false;
		}

		if (!job.Started)
		{
			job.Started = true;
			job.Meshes.clear();
			job.Textures.clear();
			ReadVehicles(scene, job);
		}
	}

	bool VehicleContent::Update(Engine::Scene& scene)
	{
		VehicleJob& job = Vehicles();
		Engine::RenderServices* render = scene.GetRenderServices();

		if (!job.Ready && job.Started && render && render->HasRenderer())
		{
			job.Ready = ReadVehicles(scene, job);
		}

		return job.Ready;
	}

	bool VehicleContent::IsReady()
	{
		return Vehicles().Ready;
	}

	bool VehicleContent::IsResident(Engine::Scene& scene)
	{
		VehicleJob& job = Vehicles();
		const Engine::RenderServices* render = scene.GetRenderServices();

		if (!job.Ready)
		{
			return !render || !render->HasRenderer();
		}

		std::erase_if(job.Meshes, [&](MeshHandle mesh) { return !mesh || render->Meshes->IsResident(mesh); });
		std::erase_if(job.Textures, [&](TextureHandle texture) { return !texture || render->Meshes->IsResident(texture); });
		return job.Meshes.empty() && job.Textures.empty();
	}

} // namespace TakedownRush
