#include "Engine/Systems/SceneFile/SceneContent.h"

#include "Engine/Assets/AssetSystem.h"
#include "Engine/Assets/SassetDecodedAsset.h"
#include "Engine/Assets/SassetFormat.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/DataAssets.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
#include "Tools/AssetCompiler/DevelopmentAssetPipeline.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <utility>
#include <deque>
#include <functional>
#include <thread>

namespace Engine
{

	namespace
	{

		std::uint8_t ToByte(float linear)
		{
			const float value = std::clamp(linear, 0.0f, 1.0f);
			const float encoded = value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
			return static_cast<std::uint8_t>(encoded * 255.0f + 0.5f);
		}

		// A two-colour picture that repeats: squares, or lines between them.
		std::vector<std::uint8_t> DrawPattern(const MaterialAsset& material, int size)
		{
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
			const int cells = std::clamp(material.PatternCells, 1, 64);

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * static_cast<float>(cells);
					const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * static_cast<float>(cells);
					bool second = false;

					if (material.Pattern == MaterialPattern::Checker)
					{
						second = (static_cast<int>(u) + static_cast<int>(v)) % 2 != 0;
					}
					else
					{
						const float width = 0.03f;
						const auto edge = [&](float t)
						{
							const float part = t - std::floor(t);
							return part < width || part > 1.0f - width;
						};
						second = edge(u) || edge(v);
					}

					const glm::vec4& color = second ? material.PatternColor : material.BaseColor;
					std::uint8_t* out = pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)) * 4;
					out[0] = ToByte(color.r);
					out[1] = ToByte(color.g);
					out[2] = ToByte(color.b);
					out[3] = static_cast<std::uint8_t>(std::clamp(color.a, 0.0f, 1.0f) * 255.0f + 0.5f);
				}
			}

			return pixels;
		}

	} // namespace

	// --- Reading ----------------------------------------------------------------------

	namespace
	{

		// The files helper threads are to read, first come first served.
		class ReadingQueue
		{

		  public:

			static ReadingQueue& Get()
			{
				static ReadingQueue queue;
				return queue;
			}

			void Add(std::function<void()> work)
			{
				const std::scoped_lock lock(mutex);
				waiting.push_back(std::move(work));
			}

			// Any thread: reads until nothing waits.
			void Run()
			{
				while (true)
				{
					std::function<void()> work;
					{
						const std::scoped_lock lock(mutex);

						if (waiting.empty())
						{
							return;
						}

						work = std::move(waiting.front());
						waiting.pop_front();
					}
					work();
				}
			}

		  private:

			std::mutex mutex;
			std::deque<std::function<void()>> waiting;
		};

	} // namespace

	// --- Cooking ----------------------------------------------------------------------

	CookedFiles CookAsset(const std::filesystem::path& assets, const std::filesystem::path& cooked, const std::string& assetPath, CookUse use)
	{
		CookedFiles result;
#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
		// Two threads never cook the same file: both would write the same results.
		static std::mutex guard;
		static std::map<std::string, std::shared_ptr<std::mutex>> busy;
		std::shared_ptr<std::mutex> own;
		{
			const std::scoped_lock lock(guard);
			auto& entry = busy[Swim::Platform::PathToUtf8(assets) + "|" + GetCookedName(assetPath, use)];
			entry = entry ? entry : std::make_shared<std::mutex>();
			own = entry;
		}
		const std::scoped_lock lock(*own);
		using namespace Swim::Assets;
		const auto file = assets / Swim::Platform::PathFromUtf8(assetPath);
		const auto source = use == CookUse::Model
			? Swim::AssetCompiler::CookModelSource(file, assets, cooked, "Project/")
			: Swim::AssetCompiler::CookTextureSource(file, cooked / Swim::Platform::PathFromUtf8(GetCookedName(assetPath, use) + ".sasset"),
				  "Project/" + GetCookedName(assetPath, use),
				  { .ColorSpace = use == CookUse::Data || use == CookUse::Normal ? TextureColorSpace::Linear : TextureColorSpace::SRgb,
					  .Semantic = use == CookUse::Data ? TextureSemantic::Data
						  : use == CookUse::Normal	   ? TextureSemantic::Normal
													   : TextureSemantic::Color,
					  .AlphaCoverageCutoff = use == CookUse::CutOut ? 0.5f : 0.0f,
					  .Plain = use == CookUse::Sky });
		result.Files = source.Files;
		result.Error = source.Error.empty() ? std::string() : assetPath + ": " + source.Error;
#else
		(void)assets;
		(void)cooked;
		(void)use;
		result.Error = assetPath + ": this build cannot read source files";
#endif
		return result;
	}

	namespace
	{

		// Any thread. Empty, or why it is no sky.
		std::string SplitSky(const CookedFiles& cooked, std::array<std::vector<std::byte>, 6>& faces, std::uint32_t& size)
		{
			using namespace Swim::Assets;
			AssetSystem assets;
			assets.Initialize();
			const auto loaded = LoadSasset(assets, cooked.Files.back(), false);
			const TextureAsset* picture = loaded ? assets.Resolve(assets.Declare<TextureAsset>(loaded.Id)) : nullptr;

			if (!picture || picture->Payloads.empty() || picture->Payloads.front().Format != TexturePayloadFormat::RGBA8SRgb)
			{
				return "it cannot be read as a sky";
			}

			size = picture->Height;

			if (size == 0 || picture->Width != size * 6)
			{
				return "a sky is six square faces side by side: six times as wide as it is high";
			}

			const std::size_t row = std::size_t(size) * 4;
			const auto& pixels = picture->Payloads.front().Bytes;

			for (std::size_t face = 0; face < faces.size(); ++face)
			{
				faces[face].resize(row * size);

				for (std::size_t y = 0; y < size; ++y)
				{
					std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>((y * 6 + face) * row), row, faces[face].begin() + static_cast<std::ptrdiff_t>(y * row));
				}
			}

			return {};
		}

	} // namespace

	std::string GetCookedName(std::string_view assetPath, CookUse use)
	{
		constexpr std::array<std::string_view, 6> endings{ ".model", ".color", ".data", ".normal", ".cutout", ".sky" };
		return "Assets/" + std::string(assetPath) + std::string(endings[static_cast<std::size_t>(use)]);
	}

	std::vector<std::byte> JoinCooked(const CookedFiles& files)
	{
		std::vector<std::byte> bytes;
		const auto number = [&bytes](std::uint64_t value)
		{
			for (int i = 0; i < 8; ++i)
			{
				bytes.push_back(static_cast<std::byte>(value >> (i * 8)));
			}
		};
		number(files.Files.size());

		for (const auto& file : files.Files)
		{
			number(file.size());
			bytes.insert(bytes.end(), file.begin(), file.end());
		}

		return bytes;
	}

	CookedFiles SplitCooked(std::span<const std::byte> bytes)
	{
		CookedFiles result;
		std::vector<std::span<const std::byte>> parts;
		result.Error = SplitCooked(bytes, parts);

		if (result.Error.empty())
		{
			for (const auto part : parts)
			{
				result.Files.emplace_back(part.begin(), part.end());
			}
		}

		return result;
	}

	std::string SplitCooked(std::span<const std::byte> bytes, std::vector<std::span<const std::byte>>& files)
	{
		std::string failure;
		std::size_t at = 0;
		const auto number = [&]() -> std::uint64_t
		{
			std::uint64_t value = 0;

			if (bytes.size() - at < 8)
			{
				failure = "a cooked file is cut off";
				return 0;
			}

			for (int i = 0; i < 8; ++i)
			{
				value |= static_cast<std::uint64_t>(bytes[at++]) << (i * 8);
			}

			return value;
		};
		const std::uint64_t count = number();

		for (std::uint64_t i = 0; i < count && failure.empty(); ++i)
		{
			const std::uint64_t size = number();

			if (size > bytes.size() - at)
			{
				failure = "a cooked file is cut off";
				break;
			}

			files.push_back(bytes.subspan(at, static_cast<std::size_t>(size)));
			at += static_cast<std::size_t>(size);
		}

		return failure.empty() && files.empty() ? "a cooked file is empty" : failure;
	}

	// --- Content ----------------------------------------------------------------------

	SceneContent::SceneContent(const TypeRegistry& types) : types(types), data(std::make_unique<DataAssets>(types)) {}

	SceneContent::~SceneContent() = default;

	void SceneContent::SetRoot(std::filesystem::path folder, std::filesystem::path cooked)
	{
		if (folder != root)
		{
			Clear();
			editedFields.clear();
			root = std::move(folder);
			files = root.empty() ? nullptr : ProjectFiles::FromFolder(root.parent_path());
			data->SetFiles(files);
		}

		cookedFolder = cooked.empty() ? root / "Cooked" : std::move(cooked);
	}

	void SceneContent::SetPack(std::shared_ptr<const Swim::IO::PackReader> value)
	{
		Clear();
		pack = std::move(value);
		files = pack ? ProjectFiles::FromPack(pack) : nullptr;
		data->SetFiles(files);
	}

	void SceneContent::SetServices(RenderServices* renderValue, Swim::Assets::AssetSystem* assetsValue, Swim::Jobs::JobSystem* jobsValue)
	{
		render = renderValue;
		assets = assetsValue;
		jobs = jobsValue;
		data->SetJobs(jobs);
	}

	bool SceneContent::Ready()
	{
		if (!render || !render->HasRenderer())
		{
			return false;
		}

		if (render->Ui && render->Ui->GetSerial() != serial)
		{
			// Another renderer: the numbers of the last one mean nothing to it.
			materials.clear();
			models.clear();
			kits = {};
			textures.clear();
			skyShown = false;
			serial = render->Ui->GetSerial();
		}

		return true;
	}

	std::filesystem::path SceneContent::Resolve(std::string_view assetPath) const
	{
		if (root.empty() || assetPath.empty())
		{
			return {};
		}

		const std::filesystem::path relative = Swim::Platform::PathFromUtf8(assetPath).lexically_normal();

		if (relative.is_absolute() || relative.has_root_name() || relative.empty() || *relative.begin() == "..")
		{
			return {};
		}

		return root / relative;
	}

	std::optional<ValueObject> SceneContent::LoadFields(std::string_view assetPath, std::string* reason) const
	{
		std::optional<std::string> text;

		if (pack)
		{
			if (const auto stored = pack->Open("Assets/" + std::string(assetPath)))
			{
				return ReadFields(stored->Bytes, reason); // Data assets are cooked.
			}
		}
		else
		{
			text = Swim::Platform::ReadWholeTextFile(Resolve(assetPath));
		}

		if (!text)
		{
			if (reason)
			{
				*reason = "Cannot read " + std::string(assetPath);
			}

			return std::nullopt;
		}

		return ParseFields(*text, reason);
	}

	std::optional<ValueObject> SceneContent::GetFields(std::string_view assetPath, std::string* reason) const
	{
		const auto found = editedFields.find(assetPath);
		return found != editedFields.end() ? found->second : LoadFields(assetPath, reason);
	}

	void SceneContent::SetFields(std::string_view assetPath, const ValueObject& fields)
	{
		editedFields[std::string(assetPath)] = fields;

		if (assetPath.ends_with(MaterialExtension))
		{
			SetMaterial(assetPath, fields);
		}
		else if (assetPath.ends_with(DataExtension))
		{
			data->SetFields(assetPath, fields);
		}
	}

	std::shared_ptr<SceneContent::Reading> SceneContent::Read(const std::string& assetPath, CookUse use, const ModelPreparation& preparation)
	{
		auto reading = std::make_shared<Reading>();

		if (!pack && Resolve(assetPath).empty())
		{
			reading->Result.Error = assetPath + " is not in the Assets folder";
			reading->Done = true;
			return reading;
		}

		const auto work = [reading, assetPath, use, pack = pack, root = root, cooked = cookedFolder, preparation]
		{
			try
			{
				// The files are used where they lie: in the pack, or as they were cooked.
				std::optional<Swim::IO::PackData> stored;
				std::vector<std::span<const std::byte>> parts;

				if (!pack)
				{
					reading->Result = CookAsset(root, cooked, assetPath, use);
					parts.assign(reading->Result.Files.begin(), reading->Result.Files.end());
				}
				else if ((stored = pack->Open(GetCookedName(assetPath, use))))
				{
					reading->Result.Error = SplitCooked(stored->Bytes, parts);
				}
				else
				{
					reading->Result.Error = assetPath + " is not in the game's pack";
				}

				if (!reading->Result.Error.empty())
				{
				}
				else if (use == CookUse::Model)
				{
					std::string failure;
					reading->Prepared = PrepareModel(parts, preparation, failure);
					reading->Result = { {}, reading->Prepared ? std::string() : assetPath + ": " + failure };
				}
				else if (use != CookUse::Sky)
				{
					auto decoded = Swim::Assets::DecodeSasset(parts.back(), false);
					const bool picture = decoded && std::holds_alternative<Swim::Assets::TextureAsset>(decoded.Decoded.Asset);
					reading->Picture = picture ? std::make_shared<Swim::Assets::SassetDecodedAsset>(std::move(decoded.Decoded)) : nullptr;
					reading->Result = { {}, picture ? std::string() : assetPath + ": " + (decoded ? "not a picture" : decoded.Error.Message) };
				}
				else
				{
					if (stored)
					{
						reading->Result.Files.assign(1, { parts.back().begin(), parts.back().end() });
					}

					const std::string failure = SplitSky(reading->Result, reading->Faces, reading->FaceSize);
					reading->Result = { {}, failure.empty() ? std::string() : assetPath + ": " + failure };
				}
			}
			catch (const std::exception& failure)
			{
				reading->Result = { {}, assetPath + ": " + failure.what() };
			}

			reading->Done.store(true, std::memory_order_release);
		};

		if (jobs)
		{
			// Whichever thread is free takes the next file, so that one large model holds up nothing else.
			ReadingQueue::Get().Add(work);
			reading->Job = jobs->ScheduleBlocking([] { ReadingQueue::Get().Run(); });
		}
		else
		{
			work();
		}

		return reading;
	}

	namespace
	{

		// What a picture's texture was made of, so that one that is read again keeps its texture.
		struct MadePicture
		{
			std::uint64_t Renderer = 0; // UiRuntime::GetSerial.
			Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> Handle;
			Swim::Assets::ContentHash Hash;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
		};

		// By registered name, for all contents together: the names are the renderer's. Main thread.
		std::map<std::string, MadePicture, std::less<>>& MadePictures()
		{
			static std::map<std::string, MadePicture, std::less<>> pictures;
			return pictures;
		}

	} // namespace

	bool SceneContent::TakeTexture(const std::string& key, Texture& texture)
	{
		if (!texture.Read || !texture.Read->Done.load(std::memory_order_acquire))
		{
			return false;
		}

		const auto reading = std::exchange(texture.Read, nullptr);

		if (!reading->Result.Error.empty() || !assets)
		{
			error = reading->Result.Error;
			std::cerr << "[Scene] " << error << '\n';
			return true;
		}

		using Swim::Assets::TextureAsset;
		const std::string name = prefix + key;
		const auto hash = reading->Picture->Metadata.ContentHashValue;
		const auto before = render->Meshes->FindTexture(name);
		MadePicture& made = MadePictures()[name];

		// The same picture as before: another texture would have another number on the graphics card,
		// and interfaces that draw the old number would show nothing, or something else.
		if (before && !hash.IsZero() && made.Renderer == serial && made.Handle == before && made.Hash == hash)
		{
			texture.Handle = before;
			texture.Width = made.Width;
			texture.Height = made.Height;
			return true;
		}

		auto& asset = std::get<TextureAsset>(reading->Picture->Asset);
		texture.Width = asset.Width;
		texture.Height = asset.Height;
		// The library's own copy: registering again under the name replaces what is shown.
		texture.Handle = render->Meshes->RegisterTexture(name, std::move(asset));
		made = { serial, texture.Handle, hash, texture.Width, texture.Height };

		if (UiLibrary* library = before && render->Ui ? render->Ui->GetLibrary() : nullptr)
		{
			library->Reload(key); // Interfaces ask for their pictures again.
		}

		return true;
	}

	Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> SceneContent::GetTexture(const std::string& assetPath, CookUse use, Material& user)
	{
		if (assetPath.empty())
		{
			return {};
		}

		const std::string key = GetCookedName(assetPath, use);
		user.Textures.push_back(key);
		const auto [entry, added] = textures.try_emplace(key);

		if (added)
		{
			entry->second.Read = Read(assetPath, use);
			TakeTexture(key, entry->second);
		}

		return entry->second.Handle;
	}

	std::optional<SceneContent::Picture> SceneContent::GetPicture(std::string_view assetPath)
	{
		if (!Ready() || assetPath.empty())
		{
			return std::nullopt;
		}

		const std::string key = GetCookedName(assetPath, CookUse::Color);
		const auto [entry, added] = textures.try_emplace(key);
		Texture& texture = entry->second;

		if (added)
		{
			texture.Read = Read(std::string(assetPath), CookUse::Color);
			TakeTexture(key, texture);
		}

		// Not the one it replaces, which stands in for it until it is there: that one's number is
		// another picture's soon, and whoever asked does not ask twice.
		const auto current = render->Meshes->FindTexture(prefix + key);

		if (!texture.Handle || !current || render->Meshes->Resolve(current) != current || !render->Meshes->IsResident(current))
		{
			return std::nullopt;
		}

		return Picture{ render->Meshes->GetBindlessIndex(texture.Handle), render->Materials->GetSamplerIndex(false), texture.Width, texture.Height };
	}

	namespace
	{

		// Who shows a material set, by the renderer (UiRuntime::GetSerial) and the set. Main thread.
		std::map<std::pair<std::uint64_t, std::uint32_t>, std::set<const SceneContent*>>& MaterialUsers()
		{
			static std::map<std::pair<std::uint64_t, std::uint32_t>, std::set<const SceneContent*>> users;
			return users;
		}

	} // namespace

	void SceneContent::MakeMaterial(const std::string& name, Material& entry, const ValueObject& fields)
	{
		MaterialAsset material;

		if (const TypeDesc* type = types.Find("Material"))
		{
			type->Write(&material, fields);
		}

		MaterialDesc desc;
		desc.Name = prefix + name;
		desc.BaseColor = { material.BaseColor.r, material.BaseColor.g, material.BaseColor.b, material.BaseColor.a };
		desc.Metallic = material.Metallic;
		desc.Roughness = material.Roughness;
		desc.Emissive = { material.Emissive.r * material.EmissiveStrength, material.Emissive.g * material.EmissiveStrength,
			material.Emissive.b * material.EmissiveStrength };
		desc.Blend = material.Surface == MaterialSurface::Transparent ? MaterialBlend::Transparent
			: material.Surface == MaterialSurface::CutOut			  ? MaterialBlend::Masked
																	  : MaterialBlend::Opaque;
		desc.AlphaCutoff = material.AlphaCutoff;
		desc.Unlit = material.Unlit;
		desc.PixelArt = material.Sampling == MaterialSampling::Pixels;
		desc.Atlas = material.Sampling == MaterialSampling::Atlas;
		desc.Rain = static_cast<SurfaceRain>(material.Rain);
		desc.OcclusionStrength = material.OcclusionStrength;
		desc.Water = material.Kind == MaterialKind::Water;
		desc.WaterFlow = desc.Water ? material.WaterFlow : 0.0f;
		desc.LandTile = material.Kind == MaterialKind::Land ? material.LandTile : 0.0f;
		desc.CarPaint = material.Kind == MaterialKind::CarPaint;

		if (desc.CarPaint)
		{
			desc.PaintEffect = { material.PaintEdge.r, material.PaintEdge.g, material.PaintEdge.b, material.PaintFlake };
		}

		desc.DoubleSided = material.DoubleSided;
		desc.NormalScale = material.NormalStrength;
		entry.Fields = fields;
		entry.Textures.clear();
		entry.Loaded = true;
		desc.NormalTexture = GetTexture(material.NormalTexture.Path, CookUse::Normal, entry);
		desc.MetallicRoughnessTexture = GetTexture(material.SurfaceTexture.Path, CookUse::Data, entry);
		desc.OcclusionTexture = desc.MetallicRoughnessTexture;
		desc.EmissiveTexture = GetTexture(material.EmissiveTexture.Path, CookUse::Color, entry);
		auto& library = *render->Materials;

		if (!material.BaseColorTexture.Path.empty())
		{
			desc.BaseColorTexture =
				GetTexture(material.BaseColorTexture.Path, material.Surface == MaterialSurface::CutOut ? CookUse::CutOut : CookUse::Color, entry);
		}
		else if (material.Pattern != MaterialPattern::None)
		{
			constexpr int size = 512;
			desc.BaseColorTexture = render->Meshes->RegisterTexture(desc.Name, size, size, DrawPattern(material, size));
			desc.BaseColor = { 1.0f, 1.0f, 1.0f, 1.0f };
		}

		entry.Desc = desc;

		if (const std::uint32_t existing = library.FindByName(desc.Name); existing != 0)
		{
			library.Update(existing, desc);
			entry.Set = existing;
		}
		else
		{
			entry.Set = library.Create(desc);
		}

		MaterialUsers()[{ serial, entry.Set }].insert(this);
	}

	std::uint32_t SceneContent::GetMaterial(std::string_view assetPath)
	{
		if (!Ready())
		{
			return 0;
		}

		Material& entry = materials[std::string(assetPath)];

		if (!entry.Loaded)
		{
			ValueObject fields;

			if (!assetPath.empty())
			{
				if (auto loaded = LoadFields(assetPath, &error))
				{
					fields = std::move(*loaded);
				}
				else
				{
					// Plain to see, and gone once the file is back.
					SetField(fields, "BaseColor", Value::MakeColor(1.0f, 0.0f, 0.6f));
				}
			}

			MakeMaterial(std::string(assetPath), entry, fields);
		}

		return entry.Set;
	}

	void SceneContent::SetMaterial(std::string_view assetPath, const ValueObject& fields)
	{
		if (Ready())
		{
			MakeMaterial(std::string(assetPath), materials[std::string(assetPath)], ValueObject(fields));
		}
	}

	void SceneContent::Reload(std::string_view assetPath)
	{
		if (const auto found = materials.find(assetPath); found != materials.end())
		{
			found->second.Loaded = false;
			GetMaterial(assetPath);
		}

		for (const CookUse use : { CookUse::Color, CookUse::Data, CookUse::Normal, CookUse::CutOut })
		{
			if (const auto found = textures.find(GetCookedName(assetPath, use)); found != textures.end())
			{
				found->second.Read = Read(std::string(assetPath), use); // The old picture stays until then.
			}
		}

		if (!sky.empty() && assetPath == sky)
		{
			skyReading = Read(sky, CookUse::Sky);
		}

		if (const auto found = models.find(assetPath); found != models.end())
		{
			models.erase(found);
			++versions[std::string(assetPath)]; // Meshes are kept by name.
		}

		for (auto& kind : kits)
		{
			if (const auto found = kind.find(assetPath); found != kind.end())
			{
				kind.erase(found);
				++versions[std::string(assetPath)];
			}

			// And the folders it is in, which are gathered again.
			std::erase_if(kind, [assetPath](const auto& entry) { return assetPath.size() > entry.first.size() && assetPath.starts_with(entry.first) && assetPath[entry.first.size()] == '/'; });
		}
	}

	std::string SceneContent::GetRegisteredName(const std::string& assetPath) const
	{
		const auto version = versions.find(assetPath);
		return prefix + assetPath + (version != versions.end() ? "#" + std::to_string(version->second) : std::string());
	}

	bool SceneContent::ImportModel(const std::string& assetPath, Model& model)
	{
		const auto reading = std::exchange(model.Read, nullptr);
		model.Failed = true;

		if (!reading->Prepared)
		{
			error = reading->Result.Error;
			return false;
		}

		model.Imported = RegisterModel(*render, *reading->Prepared, GetRegisteredName(assetPath) + (model.Kit ? "|kit" : ""), {},
			[this](std::string_view file)
			{
				return GetMaterial(file);
			});

		if (!model.Imported.Valid())
		{
			error = assetPath + " has nothing to show.";
			return false;
		}

		model.Failed = false;

		if (!model.Kit)
		{
			return true;
		}

		for (const ImportedPart& part : model.Imported.Parts)
		{
			auto& pieces = model.Kit->Pieces;
			auto piece = std::find_if(pieces.begin(), pieces.end(), [&part](const ModelPiece& made) { return made.Name == part.NodeName; });

			if (piece == pieces.end())
			{
				piece = pieces.insert(pieces.end(), ModelPiece{ .Name = part.NodeName, .Rest = part.Rest, .BoundsMin = part.BoundsMin, .BoundsMax = part.BoundsMax });
			}

			piece->BoundsMin = glm::min(piece->BoundsMin, part.BoundsMin);
			piece->BoundsMax = glm::max(piece->BoundsMax, part.BoundsMax);

			if (!part.SkinnedMesh.empty())
			{
				piece->Skins.push_back({ part.SkinnedMesh, part.MaterialSet, part.JointCount });
				continue;
			}

			piece->Parts.push_back({ part.Mesh, part.MaterialSet });

			if (part.Geometry)
			{
				piece->Geometry.push_back(part.Geometry);
			}
		}

		return true;
	}

	const ModelPiece* ModelKit::Find(std::string_view name) const
	{
		const auto found = std::find_if(Pieces.begin(), Pieces.end(), [name](const ModelPiece& piece) { return piece.Name == name; });
		return found != Pieces.end() ? &*found : nullptr;
	}

	void SceneContent::Preload(std::string_view assetPath)
	{
		if (!Ready() || !assets || assetPath.empty())
		{
			return;
		}

		if (const auto [found, added] = models.try_emplace(std::string(assetPath)); added)
		{
			found->second.Read = Read(found->first, CookUse::Model, { .Skins = render->Bridge != nullptr });
		}
	}

	namespace
	{

		// "Models/Harbour/Boats": a folder with a file for each model, read as if it were one.
		bool IsKitFolder(std::string_view assetPath)
		{
			const auto name = assetPath.substr(assetPath.find_last_of('/') + 1);
			return !name.ends_with(".glb") && !name.ends_with(".gltf");
		}

		// Asks for every file of the folder at once. Fills the kit when the last of them is there;
		// one that cannot be read is left out (SceneContent::GetError). False while there is something to wait for.
		bool GatherKit(SceneContent& content, const ProjectFiles& files, std::string_view folder, bool geometry, ModelKit& kit)
		{
			// An exported game has the cooked ones.
			const std::string_view ending = files.GetPack() ? ".glb.model" : ".glb";
			const auto before = content.GetPendingCount();
			std::vector<const ModelKit*> members;

			for (const std::string& file : files.List("Assets/" + std::string(folder), ending))
			{
				members.push_back(content.GetKit(std::string_view(file).substr(7, file.size() - 7 - (ending.size() - 4)), geometry));
			}

			// More are being read than are there: the missing ones are on their way. Without any, they failed.
			const bool missing = std::find(members.begin(), members.end(), nullptr) != members.end();

			if (missing && (content.GetPendingCount() > 0 || before > 0))
			{
				return false;
			}

			for (const ModelKit* member : members)
			{
				if (member)
				{
					kit.Pieces.insert(kit.Pieces.end(), member->Pieces.begin(), member->Pieces.end());
				}
			}

			return true;
		}

	} // namespace

	const ModelKit* SceneContent::GetKit(std::string_view assetPath, bool geometry)
	{
		if (!Ready() || !assets || assetPath.empty())
		{
			return nullptr;
		}

		const auto [found, added] = kits[geometry ? 1 : 0].try_emplace(std::string(assetPath));
		Model& kit = found->second;

		if (IsKitFolder(assetPath))
		{
			if (added)
			{
				kit.Kit = std::make_unique<ModelKit>();
			}

			if (!kit.Failed && kit.Kit->Pieces.empty())
			{
				kit.Failed = files && GatherKit(*this, *files, assetPath, geometry, *kit.Kit) && kit.Kit->Pieces.empty();
			}

			return kit.Kit->Pieces.empty() ? nullptr : kit.Kit.get();
		}

		if (added)
		{
			kit.Kit = std::make_unique<ModelKit>();
			kit.Read = Read(found->first, CookUse::Model, { .Skins = render->Bridge != nullptr, .KeepNodes = true, .KeepGeometry = geometry });
		}

		return kit.Read || kit.Failed ? nullptr : kit.Kit.get();
	}

	bool SceneContent::GetMaterialDesc(std::string_view assetPath, MaterialDesc& desc)
	{
		if (!Ready() || assetPath.empty())
		{
			return false;
		}

		GetMaterial(assetPath);
		const Material& material = materials.find(assetPath)->second;
		desc = material.Desc;
		return std::none_of(material.Textures.begin(), material.Textures.end(),
			[this](const std::string& key)
			{
				const auto texture = textures.find(key);
				return texture != textures.end() && texture->second.Read;
			});
	}

	Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> SceneContent::GetTexture(std::string_view assetPath, CookUse use)
	{
		Material nobody;
		return Ready() ? GetTexture(std::string(assetPath), use, nobody) : Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>{};
	}

	bool SceneContent::SetSkyPicture(std::string_view assetPath)
	{
		if (!Ready())
		{
			return false;
		}

		if (assetPath != sky || (!skyShown && !skyReading))
		{
			sky = assetPath;
			skyReading = sky.empty() ? nullptr : Read(sky, CookUse::Sky);

			if (sky.empty() && std::exchange(skyShown, false))
			{
				render->Renderer->ClearSkyCubemap();
			}
		}

		ShowSky();
		return skyShown && !skyReading;
	}

	void SceneContent::ShowSky()
	{
		if (!sky.empty() && !skyShown && !skyReading)
		{
			skyReading = Read(sky, CookUse::Sky); // Another renderer.
		}

		if (!skyReading || !skyReading->Done.load(std::memory_order_acquire))
		{
			return;
		}

		const auto reading = std::exchange(skyReading, nullptr);
		skyShown = true;

		if (!reading->Result.Error.empty())
		{
			error = reading->Result.Error;
			std::cerr << "[Scene] " << error << '\n';
			return;
		}

		std::array<std::span<const std::byte>, 6> faces;
		std::copy(reading->Faces.begin(), reading->Faces.end(), faces.begin());
		render->Renderer->SetSkyCubemap(reading->FaceSize, faces);
	}

	void SceneContent::Release(std::string_view folder)
	{
		if (!Ready())
		{
			return;
		}

		const auto drop = [&](auto& map, const auto& release)
		{
			for (auto at = map.begin(); at != map.end();)
			{
				// Itself, or the folder of a kit with the last / or without.
				if ((std::string_view(at->first).starts_with(folder) || at->first + '/' == folder) && !kept.contains(at->first))
				{
					release(at->second);
					at = map.erase(at);
				}
				else
				{
					++at;
				}
			}
		};
		const auto dropModel = [&](const Model& model)
		{
			for (const ImportedPart& part : model.Imported.Parts)
			{
				if (part.Skin == ImportedPart::None)
				{
					render->Meshes->Unregister(part.Name);
				}
			}
		};
		drop(models, dropModel);
		drop(kits[0], dropModel);
		drop(kits[1], dropModel);
		drop(materials,
			[&](const Material& material)
			{
				const auto users = MaterialUsers().find({ serial, material.Set });

				if (users != MaterialUsers().end() && users->second.erase(this) != 0 && users->second.empty())
				{
					MaterialUsers().erase(users);
					render->Materials->Release(material.Set);
				}
			});

		// Pictures lie in a folder of their own, and may be used from elsewhere.
		const std::string cookedFolderName = "Assets/" + std::string(folder);

		for (auto at = textures.begin(); at != textures.end();)
		{
			const bool used = std::any_of(materials.begin(), materials.end(),
				[&](const auto& entry)
				{
					const auto& names = entry.second.Textures;
					return std::find(names.begin(), names.end(), at->first) != names.end();
				});

			if (!used && at->first.starts_with(cookedFolderName) && !kept.contains(at->first))
			{
				render->Meshes->UnregisterTexture(prefix + at->first);
				at = textures.erase(at);
			}
			else
			{
				++at;
			}
		}
	}

	bool SceneContent::SpawnModel(Scene& scene, entt::entity owner, std::string_view assetPath, float scale)
	{
		if (!Ready() || !assets || assetPath.empty())
		{
			return false;
		}

		const std::string path(assetPath);
		Preload(path);
		Model& model = models.find(path)->second;

		if (model.Failed)
		{
			error = path + " cannot be shown.";
			return false;
		}

		// Update brings it, to all that wait for it. Also when it is read by now: taken here, those that
		// asked before would go without. What could not be read is said at once.
		if (model.Read && (!model.Read->Done.load(std::memory_order_acquire) || (jobs && model.Read->Prepared)))
		{
			return true;
		}

		if (model.Read && !ImportModel(path, model))
		{
			return false;
		}

		auto& registry = scene.GetRegistry();
		std::vector<entt::entity> parts = RespawnModel(scene, model.Imported, {});
		const ModelShape* shown = registry.try_get<ModelShape>(owner);
		const ModelShape shape = shown ? *shown : ModelShape{};
		using Flags = Swim::Render::RenderObjectFlags;
		const auto flags = (shape.Visible ? Flags::Visible : Flags::None) | (shape.CastShadows ? Flags::CastShadows : Flags::None) |
			(shape.Fixed ? Flags::Static : Flags::None);

		for (const entt::entity part : parts)
		{
			auto& transform = registry.get<Transform>(part);
			transform.SetPosition(transform.GetPosition() * scale);
			transform.SetScale(transform.GetScale() * scale);
			scene.SetParent(part, owner);

			if (registry.all_of<MeshRenderer>(part))
			{
				registry.patch<MeshRenderer>(part, [flags](MeshRenderer& renderer) { renderer.Flags = flags; });
			}
			else if (registry.all_of<SkinnedMeshRenderer>(part))
			{
				registry.patch<SkinnedMeshRenderer>(part, [flags](SkinnedMeshRenderer& renderer) { renderer.Flags = flags; });
			}
		}

		registry.emplace_or_replace<ModelShapeParts>(owner, ModelShapeParts{ std::move(parts) });
		return true;
	}

	void SceneContent::Update(Scene& scene)
	{
		if (!Ready())
		{
			return;
		}

		ShowSky();
		// A few milliseconds of what has arrived, at least one texture and one model; the others in the
		// next frames.
		constexpr auto budget = std::chrono::milliseconds(3);
		const auto start = std::chrono::steady_clock::now();
		const auto isLate = [&]
		{
			return std::chrono::steady_clock::now() - start > budget;
		};
		std::vector<std::string> arrived;

		for (auto& [key, texture] : textures)
		{
			if (TakeTexture(key, texture))
			{
				arrived.push_back(key);

				if (isLate())
				{
					break;
				}
			}
		}

		if (!arrived.empty())
		{
			for (auto& [name, material] : materials)
			{
				const bool uses = std::any_of(arrived.begin(), arrived.end(),
					[&material](const std::string& key)
					{
						return std::find(material.Textures.begin(), material.Textures.end(), key) != material.Textures.end();
					});

				if (uses)
				{
					MakeMaterial(name, material, ValueObject(material.Fields));
				}
			}
		}

		const auto hasArrived = [](const Model& model)
		{
			return model.Read && model.Read->Done.load(std::memory_order_acquire);
		};

		for (auto& kind : kits)
		{
			for (auto& [path, kit] : kind)
			{
				if (hasArrived(kit))
				{
					if (!ImportModel(path, kit))
					{
						std::cerr << "[Scene] " << error << '\n';
					}

					if (isLate())
					{
						return;
					}
				}
			}
		}

		for (auto& [path, model] : models)
		{
			if (!hasArrived(model))
			{
				continue;
			}

			auto& registry = scene.GetRegistry();
			std::vector<std::pair<entt::entity, float>> waiting;

			for (const auto& [entity, shape] : registry.view<ModelShape>(entt::exclude<ModelShapeParts>).each())
			{
				if (shape.File.Path == path)
				{
					waiting.emplace_back(entity, shape.Scale);
				}
			}

			if (!ImportModel(path, model))
			{
				std::cerr << "[Scene] " << error << '\n';
				continue;
			}

			for (const auto& [entity, scale] : waiting)
			{
				SpawnModel(scene, entity, path, scale);
			}

			if (isLate())
			{
				return;
			}
		}
	}

	void SceneContent::Finish(Scene& scene)
	{
		if (!Ready())
		{
			return;
		}

		ReadingQueue::Get().Run(); // This thread helps.
		const auto finish = [](const std::shared_ptr<Reading>& reading)
		{
			while (reading && !reading->Done.load(std::memory_order_acquire))
			{
				std::this_thread::sleep_for(std::chrono::microseconds(100)); // Another thread has it.
			}
		};
		const auto wait = [&finish](auto& map)
		{
			for (auto& [name, entry] : map)
			{
				finish(entry.Read);
			}
		};
		wait(textures);
		wait(models);
		wait(kits[0]);
		wait(kits[1]);

		finish(skyReading);

		// Every pass takes one at least.
		for (std::size_t left = std::max(textures.size(), models.size() + kits[0].size() + kits[1].size()) + 1; left > 0; --left)
		{
			Update(scene);
		}
	}

	std::size_t SceneContent::GetPendingCount() const
	{
		const auto count = [](const auto& map)
		{
			return std::count_if(map.begin(), map.end(), [](const auto& entry) { return entry.second.Read != nullptr; });
		};
		return static_cast<std::size_t>(count(textures) + count(models) + count(kits[0]) + count(kits[1])) + (skyReading ? 1 : 0);
	}

	std::string SceneContent::GetPendingName() const
	{
		for (const auto* map : { &models, &kits[0], &kits[1] })
		{
			for (const auto& [path, model] : *map)
			{
				if (model.Read)
				{
					return path;
				}
			}
		}

		for (const auto& [key, texture] : textures)
		{
			if (texture.Read)
			{
				return key.substr(key.find('/') + 1, key.rfind('.') - key.find('/') - 1);
			}
		}

		return skyReading ? sky : std::string();
	}

	std::optional<std::pair<glm::vec3, glm::vec3>> SceneContent::GetModelBounds(std::string_view assetPath) const
	{
		const auto found = models.find(assetPath);

		if (found == models.end() || !found->second.Imported.Valid())
		{
			return std::nullopt;
		}

		return std::pair{ found->second.Imported.BoundsMin, found->second.Imported.BoundsMax };
	}

	void SceneContent::Keep()
	{
		const auto keep = [this](const auto& map)
		{
			for (const auto& entry : map)
			{
				kept.insert(entry.first);
			}
		};
		keep(models);
		keep(kits[0]);
		keep(kits[1]);
		keep(materials);
		keep(textures);
	}

	void SceneContent::Clear()
	{
		if (render && render->HasRenderer() && render->Ui && render->Ui->GetSerial() == serial)
		{
			for (const auto& [name, material] : materials)
			{
				(void)name;

				// The editor's content and a SceneInsert's show a file with one set between them.
				const auto users = MaterialUsers().find({ serial, material.Set });

				if (users != MaterialUsers().end() && users->second.erase(this) != 0 && users->second.empty())
				{
					MaterialUsers().erase(users);
					render->Materials->Release(material.Set);
				}
			}

			if (skyShown)
			{
				render->Renderer->ClearSkyCubemap();
			}
		}

		sky.clear();
		skyReading.reset();
		skyShown = false;
		materials.clear();
		models.clear();
		kits = {};
		textures.clear();
		kept.clear();
	}

	std::optional<std::pair<glm::vec3, glm::vec3>> GetShapeBounds(const Scene& scene, entt::entity entity, const SceneContent* content)
	{
		const auto& registry = scene.GetRegistry();

		if (const auto* shape = registry.try_get<MeshShape>(entity))
		{
			glm::vec3 half{ 0.5f };

			switch (static_cast<BuiltinMesh>(shape->Shape))
			{
			case BuiltinMesh::Plane:
				half.y = 0.0f;
				break;
			case BuiltinMesh::Torus:
				half = { 0.55f, 0.15f, 0.55f };
				break;
			case BuiltinMesh::Capsule:
				half = { 0.25f, 0.5f, 0.25f };
				break;
			default:
				break;
			}

			return std::pair{ -half, half };
		}

		if (const auto* model = registry.try_get<ModelShape>(entity); model && content)
		{
			if (auto bounds = content->GetModelBounds(model->File.Path))
			{
				return std::pair{ bounds->first * model->Scale, bounds->second * model->Scale };
			}
		}

		return std::nullopt;
	}

} // namespace Engine
