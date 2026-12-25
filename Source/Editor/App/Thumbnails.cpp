#include "Editor/App/Thumbnails.h"

#include "Editor/App/Editor.h"
#include "Editor/Core/EditOperations.h"
#include "Editor/Core/Picture.h"
#include "Editor/Core/Prefab.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/SwimEngine.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Replay/Runtime/ReplayMusic.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Tools/AssetCompiler/SourceImageTextureCompiler.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <utility>

namespace SwimEditor
{

	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Image;
	using Swim::Tooling::Json;

	namespace
	{

		constexpr std::uint32_t TileSide = 192;
		constexpr std::uint32_t Samples = 3; // Drawn so many times larger, each way: no steps at edges.
		constexpr int MostWorkers = 4;
		constexpr std::size_t MostShots = 4;
		constexpr int MostUploads = 6;		 // A frame.
		constexpr int ShotsBeforeFlush = 48; // Then the pictures they used are let go.
		constexpr double CheckEvery = 4.0;	 // Seconds, for changes to a file that is seen.
		constexpr std::array<float, 4> Backdrop{ 0.042f, 0.046f, 0.056f, 1.0f };

		std::string Inner(const std::string& path)
		{
			return path.starts_with("Assets/") ? path.substr(7) : path;
		}

		std::string ExtensionOf(const std::string& path)
		{
			std::string extension = PathToUtf8(PathFromUtf8(path).extension());
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return extension;
		}

		std::array<std::uint8_t, 3> SoundColor(std::string_view extension)
		{
			return extension == ".wav"	  ? std::array<std::uint8_t, 3>{ 0x3d, 0xa9, 0xff }
				: extension == ".ogg" ? std::array<std::uint8_t, 3>{ 0x2f, 0xd9, 0xa4 }
				: extension == ".mp3" ? std::array<std::uint8_t, 3>{ 0xff, 0x9d, 0x3b }
									  : std::array<std::uint8_t, 3>{ 0xb0, 0x7b, 0xff };
		}

		Color ToColor(const std::array<std::uint8_t, 3>& rgb)
		{
			return Hex((std::uint32_t(rgb[0]) << 16) | (std::uint32_t(rgb[1]) << 8) | rgb[2]);
		}

		std::string UpperName(std::string_view extension)
		{
			std::string name(extension.substr(extension.empty() ? 0 : 1));
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
			return name;
		}

		std::vector<std::byte> ReadBytes(const std::filesystem::path& file)
		{
			std::ifstream stream(file, std::ios::binary | std::ios::ate);

			if (!stream)
			{
				return {};
			}

			std::vector<std::byte> bytes(static_cast<std::size_t>(stream.tellg()));
			stream.seekg(0);
			stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			return stream ? bytes : std::vector<std::byte>();
		}

		Swim::AssetCompiler::SourceImageTextureCompileResult Decode(std::span<const std::byte> bytes)
		{
			return Swim::AssetCompiler::CompileSourceImageTexture(bytes, Swim::AssetCompiler::DetectSourceImageMimeType(bytes),
				Swim::Assets::TextureColorSpace::SRgb, Swim::Assets::TextureSemantic::Color, Swim::AssetCompiler::CookedTextureEncoding::Rgba8);
		}

		// The smallest of its sizes that is not smaller than `side`.
		Image TakeSize(const Swim::Assets::TextureAsset& texture, std::uint32_t side)
		{
			Image image;

			if (texture.Payloads.empty())
			{
				return image;
			}

			const auto& payload = texture.Payloads.front();
			const Swim::Assets::TextureMipDesc* best = nullptr;

			for (const auto& mip : payload.Mips)
			{
				if (!best || std::max(mip.Width, mip.Height) >= side)
				{
					best = &mip;
				}
			}

			if (best && best->OffsetBytes + std::uint64_t(best->Width) * best->Height * 4 <= payload.Bytes.size())
			{
				const auto* from = reinterpret_cast<const std::uint8_t*>(payload.Bytes.data() + best->OffsetBytes);
				image = { best->Width, best->Height, { from, from + std::size_t(best->Width) * best->Height * 4 } };
			}

			return image;
		}

		std::array<float, 16> RowMajor(const glm::mat4& matrix)
		{
			std::array<float, 16> rows{};

			for (int row = 0; row < 4; ++row)
			{
				for (int column = 0; column < 4; ++column)
				{
					rows[static_cast<std::size_t>(row * 4 + column)] = matrix[column][row];
				}
			}

			return rows;
		}

		void AddCorners(std::vector<glm::vec3>& points, const glm::vec3& low, const glm::vec3& high, const glm::mat4& place)
		{
			for (int corner = 0; corner < 8; ++corner)
			{
				const glm::vec3 local((corner & 1) ? high.x : low.x, (corner & 2) ? high.y : low.y, (corner & 4) ? high.z : low.z);
				points.push_back(glm::vec3(place * glm::vec4(local, 1.0f)));
			}
		}

		// Squares behind what can be seen through.
		void Checker(Gui& gui, const Rect& place, float square)
		{
			gui.PushClip(place);
			gui.Fill(place, Hex(0x2a2d33));

			for (int y = 0; static_cast<float>(y) * square < place.H; ++y)
			{
				for (int x = y % 2; static_cast<float>(x) * square < place.W; x += 2)
				{
					gui.Fill({ place.X + static_cast<float>(x) * square, place.Y + static_cast<float>(y) * square, square, square }, Hex(0x3a3e46));
				}
			}

			gui.PopClip();
		}

		std::string Metres(float value)
		{
			char text[24];
			std::snprintf(text, sizeof(text), value < 10.0f ? "%.2f" : "%.1f", value);
			return text;
		}

		double Now()
		{
			return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

	} // namespace

	Thumbnails::Thumbnails(Editor& owner) : editor(owner) {}

	Thumbnails::~Thumbnails() = default;

	// --- On helper threads ------------------------------------------------------------

	std::filesystem::path Thumbnails::GetViewFile(const std::filesystem::path& privateFolder, const std::string& path)
	{
		return privateFolder / "Thumbnails" / "Views" / PathFromUtf8(GetPreviewFileName(path) + ".ppm");
	}

	bool Thumbnails::MakeFlat(const Place& place, const std::string& path, PreviewKind kind, std::uint32_t side, Work& work)
	{
		if (kind == PreviewKind::Picture)
		{
			const auto bytes = ReadBytes(place.Project / PathFromUtf8(path));
			const auto decoded = Decode(bytes);

			if (!decoded)
			{
				work.Problem = decoded.Error.Message.empty() ? "It is no picture." : decoded.Error.Message;
				return true;
			}

			work.Info = std::to_string(decoded.Asset.Width) + " x " + std::to_string(decoded.Asset.Height);
			work.Picture = FitPicture(TakeSize(decoded.Asset, side), side);

			if (HasAlpha(work.Picture))
			{
				PutOnChecker(work.Picture, std::max(6u, side / 16));
			}

			return true;
		}

		if (kind == PreviewKind::Sound)
		{
			std::string error;
			const auto sound = Engine::DecodeAudioFile(place.Project / PathFromUtf8(path), &error);

			if (!sound || sound->Mono.empty())
			{
				work.Problem = error.empty() ? "There is no sound in it." : error;
				return true;
			}

			work.Info = FormatSeconds(sound->Duration);
			work.Picture = DrawWave(sound->Mono, side, side * 2 / 3, SoundColor(ExtensionOf(path)));
			return true;
		}

		if (kind == PreviewKind::Scene || kind == PreviewKind::Prefab)
		{
			Image view;

			if (ReadPpm(GetViewFile(place.Private, path), view) && view.IsValid())
			{
				work.Picture = FitPicture(view, side);
			}

			return true;
		}

		return false;
	}

	std::vector<Thumbnails::Part> Thumbnails::ReadParts(const Place& place, const std::string& path)
	{
		std::vector<Part> parts;
		PrefabLibrary library(place.Assets);
		const Engine::SceneDocument* document = library.Get(Inner(path));

		if (!document)
		{
			return parts;
		}

		constexpr std::array<std::string_view, 7> shapes{ "Cube", "Sphere", "Plane", "Cylinder", "Cone", "Torus", "Capsule" };

		for (const auto& record : document->GetEntities())
		{
			if (!document->IsEnabled(record.Id))
			{
				continue;
			}

			const auto field = [](const Engine::ComponentRecord& component, std::string_view name) -> const Engine::Value*
			{
				return Engine::FindField(component.Fields, name);
			};
			const auto hidden = [&field](const Engine::ComponentRecord& component)
			{
				const Engine::Value* visible = field(component, "Visible");
				return visible && !visible->AsBool(true);
			};

			if (const auto* model = record.Find("Model"); model && !hidden(*model))
			{
				if (const Engine::Value* file = field(*model, "File"); file && !file->AsString().empty())
				{
					Part part;
					part.Model = file->AsString();
					const Engine::Value* scale = field(*model, "Scale");
					part.Place = glm::scale(GetWorldMatrix(*document, record.Id), glm::vec3(scale ? static_cast<float>(scale->AsNumber(1.0)) : 1.0f));
					parts.push_back(std::move(part));
				}
			}

			if (const auto* mesh = record.Find("Mesh"); mesh && !hidden(*mesh))
			{
				Part part;
				part.Place = GetWorldMatrix(*document, record.Id);

				if (const Engine::Value* shape = field(*mesh, "Shape"))
				{
					const auto found = std::find(shapes.begin(), shapes.end(), shape->AsString());
					part.Shape = static_cast<Engine::BuiltinMesh>(found == shapes.end() ? 0 : found - shapes.begin());
				}

				if (const Engine::Value* material = field(*mesh, "Material"))
				{
					part.Material = material->AsString();
				}

				if (const Engine::Value* repeat = field(*mesh, "Repeat"))
				{
					part.Repeat = static_cast<float>(repeat->AsNumber(1.0));
				}

				parts.push_back(std::move(part));
			}

			if (parts.size() >= 400)
			{
				break; // A whole town. What there is says enough.
			}
		}

		return parts;
	}

	void Thumbnails::Keep(const Place& place, const std::string& path, const Image& image, Work& work)
	{
		if (!image.IsValid())
		{
			return;
		}

		work.Asset = Engine::MakeTextureAsset(image.Width, image.Height, image.Rgba, true, true);

		if (work.Stamp == 0)
		{
			return; // Not what the file says.
		}

		const auto folder = place.Private / "Thumbnails";
		std::error_code code;
		std::filesystem::create_directories(folder, code);
		const auto bytes = PackPreview({ work.Stamp, work.Info, Swim::Tooling::EncodePng(image) });
		Swim::Platform::WriteFileAtomic(folder / PathFromUtf8(GetPreviewFileName(path)), std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
	}

	void Thumbnails::MakePreview(const Place& place, const std::string& path, PreviewKind kind, std::uint64_t known, Work& work)
	{
		const bool inAssets = path.starts_with("Assets/");
		work.Stamp = GetPreviewStamp(inAssets ? place.Assets : place.Project, inAssets ? Inner(path) : path);

		if (work.Stamp == 0)
		{
			work.Problem = "The file is not there any more.";
			return;
		}

		if (kind == PreviewKind::Scene || kind == PreviewKind::Prefab)
		{
			std::error_code code;
			const auto time = std::filesystem::last_write_time(GetViewFile(place.Private, path), code);
			work.Stamp ^= code ? 0 : static_cast<std::uint64_t>(time.time_since_epoch().count()) * 0x9E3779B97F4A7C15ull;
		}

		if (work.Stamp == known)
		{
			work.Unchanged = true;
			return;
		}

		const auto kept = ReadBytes(place.Private / "Thumbnails" / PathFromUtf8(GetPreviewFileName(path)));

		if (auto preview = UnpackPreview({ reinterpret_cast<const std::uint8_t*>(kept.data()), kept.size() }); preview && preview->Stamp == work.Stamp)
		{
			if (auto decoded = Decode(std::as_bytes(std::span(preview->Png))))
			{
				work.Asset = std::move(decoded.Asset);
				work.Info = std::move(preview->Info);
				return;
			}
		}

		if (kind == PreviewKind::Material)
		{
			std::string problem;

			const auto text = ReadBytes((inAssets ? place.Assets : place.Project) / PathFromUtf8(inAssets ? Inner(path) : path));

			if (!Engine::ParseFields({ reinterpret_cast<const char*>(text.data()), text.size() }, &problem))
			{
				work.Problem = problem.empty() ? "The material cannot be read." : problem;
				return;
			}
		}

		if (kind == PreviewKind::Prefab)
		{
			work.Parts = ReadParts(place, path);
			work.NeedsRender = !work.Parts.empty();
		}

		if (!work.NeedsRender && !MakeFlat(place, path, kind, TileSide, work))
		{
			work.NeedsRender = true;
		}

		Keep(place, path, work.Picture, work);
	}

	// --- Entries ----------------------------------------------------------------------

	std::string Thumbnails::GetTextureName(const std::string& path)
	{
		return "Editor/Thumbnail/" + path;
	}

	Thumbnails::Entry& Thumbnails::Request(const std::string& path)
	{
		const auto [found, added] = entries.try_emplace(path);
		Entry& entry = found->second;

		if (added)
		{
			entry.Path = path;
			entry.Kind = GetPreviewKind(ExtensionOf(path));
		}

		if (entry.Seen != frame && entry.Kind != PreviewKind::None)
		{
			entry.Seen = frame;
			wanted.push_back(path);
		}

		return entry;
	}

	void Thumbnails::DropTexture(const std::string& name, Entry& entry)
	{
		if (entry.Texture && serial == editor.rendererSerial && services.HasRenderer())
		{
			services.Meshes->UnregisterTexture(GetTextureName(name));
		}

		entry.Texture = {};
	}

	void Thumbnails::StartWork(Entry& entry)
	{
		auto work = std::make_shared<Work>();
		entry.Job = work;
		entry.Now = State::Working;
		entry.Checked = editor.seconds;
		++workers;
		const Place place{ editor.project->GetAssetsFolder(), editor.project->GetPrivateFolder(), editor.project->GetFolder() };
		editor.engine.GetJobSystem()->ScheduleBlocking(
			[work, place, path = entry.Path, kind = entry.Kind, known = entry.Stamp]
			{
				try
				{
					MakePreview(place, path, kind, known, *work);
				}
				catch (const std::exception& failure)
				{
					work->Problem = failure.what();
				}

				work->Done.store(true, std::memory_order_release);
			});
	}

	void Thumbnails::FinishWork(const std::string& name, Entry& entry)
	{
		const auto work = std::exchange(entry.Job, nullptr);
		--workers;
		const bool changed = entry.Stamp != 0 && work->Stamp != entry.Stamp;

		if (work->Unchanged)
		{
			entry.Now = entry.Problem.empty() ? State::Ready : State::Broken;
			return;
		}

		entry.Problem = work->Problem;
		entry.Stamp = work->Stamp;

		if (work->NeedsRender)
		{
			stale = stale || changed; // The file, or one of those it is made of, was read before.
			entry.Parts = std::move(work->Parts);
			entry.Now = State::Waiting;
			return;
		}

		entry.Info = work->Info;

		if (work->Asset)
		{
			entry.Aspect = static_cast<float>(work->Asset->Width) / static_cast<float>(std::max(1u, work->Asset->Height));
			entry.Texture = services.Meshes->RegisterTexture(GetTextureName(name), std::move(*work->Asset));
			services.Meshes->MakeUrgent(entry.Texture);
			recent.Touch(name);
		}
		else
		{
			DropTexture(name, entry);
		}

		entry.Now = entry.Problem.empty() ? State::Ready : State::Broken;
	}

	// --- Through the renderer ---------------------------------------------------------

	bool Thumbnails::AddMaterial(Engine::SceneContent& from, const std::string& path, Engine::MaterialDesc& desc)
	{
		if (path.empty())
		{
			desc = {};
			desc.BaseColor = { 0.6f, 0.6f, 0.6f, 1.0f };
			desc.Roughness = 0.6f;
			return true;
		}

		return from.GetMaterialDesc(path, desc);
	}

	bool Thumbnails::AddModel(Engine::SceneContent& from, const std::string& path, const glm::mat4& place, Stage& stage)
	{
		const Engine::ModelKit* kit = from.GetKit(path);

		if (!kit)
		{
			if (from.GetPendingCount() > 0)
			{
				return false;
			}

			stage.Problem = from.GetError().empty() ? "The model cannot be read." : from.GetError();
			return true;
		}

		bool ready = true;

		for (const auto& piece : kit->Pieces)
		{
			const glm::mat4 world = place * piece.Rest;

			for (const auto& part : piece.Parts)
			{
				const Engine::MaterialDesc* found = services.Materials->Find(part.MaterialSet);
				Engine::MaterialDesc desc = found ? *found : Engine::MaterialDesc{};

				if (const std::string_view name = desc.Name; name.ends_with(Engine::MaterialExtension) && name.find('/') != std::string_view::npos)
				{
					// One of the project's: its pictures may still be on their way.
					ready = AddMaterial(from, std::string(name.substr(name.find('/') + 1)), desc) && ready;
				}

				Engine::SceneViewportItem item;
				item.Mesh = part.Mesh;
				item.Transform = RowMajor(world);
				stage.Items.push_back(item);
				stage.Materials.push_back(std::move(desc));
			}

			if (!piece.Parts.empty())
			{
				AddCorners(stage.Points, piece.BoundsMin, piece.BoundsMax, world);
			}
		}

		return ready;
	}

	bool Thumbnails::Gather(Engine::SceneContent& from, const Subject& subject, Stage& stage)
	{
		stage = {};

		if (subject.Kind == PreviewKind::Material)
		{
			Engine::MaterialDesc desc;
			const bool ready = AddMaterial(from, Inner(subject.Path), desc);
			Engine::SceneViewportItem item;
			stage.Shape = subject.Shape;

			if (stage.Shape == Engine::BuiltinMesh::Count)
			{
				const bool cut = desc.Blend == Engine::MaterialBlend::Masked && desc.BaseColorTexture;
				stage.Shape = cut ? Engine::BuiltinMesh::Plane : Engine::BuiltinMesh::Sphere;
			}

			const bool ball = stage.Shape == Engine::BuiltinMesh::Sphere;
			item.Mesh = ball ? services.Meshes->Find("Editor/Ball") : services.Meshes->Get(stage.Shape);
			// The ball's seam goes to the back.
			const glm::mat4 place = ball ? glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f))
				: stage.Shape == Engine::BuiltinMesh::Plane ? glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f))
															: glm::mat4(1.0f);
			item.Transform = RowMajor(place);
			stage.Items.push_back(item);
			stage.Materials.push_back(std::move(desc));

			if (ball)
			{
				for (int i = 0; i < 24 * 12; ++i)
				{
					const float round = static_cast<float>(i % 24) / 24.0f * 6.2831853f;
					const float up = (static_cast<float>(i / 24) + 0.5f) / 12.0f * 3.1415927f;
					stage.Points.emplace_back(0.5f * std::sin(up) * std::cos(round), 0.5f * std::cos(up), 0.5f * std::sin(up) * std::sin(round));
				}
			}
			else
			{
				const float height = stage.Shape == Engine::BuiltinMesh::Plane ? 0.0f : 0.5f;
				AddCorners(stage.Points, { -0.5f, -height, -0.5f }, { 0.5f, height, 0.5f }, place);
			}

			return ready;
		}

		bool ready = true;

		if (subject.Kind == PreviewKind::Model)
		{
			ready = AddModel(from, Inner(subject.Path), glm::mat4(1.0f), stage);
		}

		for (const Part& part : subject.Parts)
		{
			if (!part.Model.empty())
			{
				Stage alone;
				ready = AddModel(from, part.Model, part.Place, alone) && ready;
				stage.Items.insert(stage.Items.end(), alone.Items.begin(), alone.Items.end());
				stage.Materials.insert(stage.Materials.end(), alone.Materials.begin(), alone.Materials.end());
				stage.Points.insert(stage.Points.end(), alone.Points.begin(), alone.Points.end());
				continue; // One that is missing is left out.
			}

			Engine::MaterialDesc desc;
			ready = AddMaterial(from, part.Material, desc) && ready;
			Engine::SceneViewportItem item;
			item.Mesh = services.Meshes->Get(part.Shape, part.Repeat);
			item.Transform = RowMajor(part.Place);
			stage.Items.push_back(item);
			stage.Materials.push_back(std::move(desc));
			const float height = part.Shape == Engine::BuiltinMesh::Plane ? 0.0f : 0.5f;
			const float wide = part.Shape == Engine::BuiltinMesh::Capsule ? 0.25f : 0.5f;
			AddCorners(stage.Points, { -wide, -height, -wide }, { wide, height, wide }, part.Place);
		}

		if (ready && stage.Items.empty() && stage.Problem.empty())
		{
			stage.Problem = "There is nothing to show in it.";
		}

		if (!stage.Points.empty())
		{
			glm::vec3 low = stage.Points.front();
			glm::vec3 high = low;

			for (const glm::vec3& point : stage.Points)
			{
				low = glm::min(low, point);
				high = glm::max(high, point);
			}

			const glm::vec3 size = high - low;
			stage.Info = Metres(size.x) + " x " + Metres(size.y) + " x " + Metres(size.z) + " m";
		}

		return ready;
	}

	Engine::SceneViewportScene Thumbnails::MakeScene(const Stage& stage, const PreviewLook& look, float aspect, const std::optional<glm::vec2>& middle)
	{
		PreviewCamera camera = FrameMesh(stage.Points, look, aspect);

		if (middle)
		{
			ZoomTo(camera, *middle, 4.0f);
		}

		Engine::SceneViewportScene made;
		made.View = camera.View;
		made.Projection = camera.Projection;
		made.ClearColor = Backdrop;
		made.Items = stage.Items;
		return made;
	}

	void Thumbnails::ReleaseModel(Engine::SceneContent& from, const std::string& path)
	{
		// Materials and pictures that lie in the model file itself belong to nobody else.
		std::set<std::uint32_t> own;
		std::string name;

		if (const Engine::ModelKit* kit = from.GetKit(path))
		{
			for (const auto& piece : kit->Pieces)
			{
				for (const auto& part : piece.Parts)
				{
					const auto* desc = services.Materials->Find(part.MaterialSet);
					const std::size_t at = desc ? desc->Name.rfind("|kit/material") : std::string::npos;

					if (at != std::string::npos)
					{
						name = desc->Name.substr(0, at + 5);
						own.insert(part.MaterialSet);
					}
				}
			}
		}

		for (const std::uint32_t set : own)
		{
			services.Materials->Release(set);
		}

		for (int i = 0; !name.empty() && services.Meshes->FindTexture(name + "picture" + std::to_string(i)); ++i)
		{
			services.Meshes->UnregisterTexture(name + "picture" + std::to_string(i));
		}

		from.Release(path);
	}

	void Thumbnails::Release(Engine::SceneContent& from, const Subject& subject)
	{
		std::set<std::string> models;

		if (subject.Kind == PreviewKind::Model)
		{
			models.insert(Inner(subject.Path));
		}

		for (const Part& part : subject.Parts)
		{
			if (!part.Model.empty())
			{
				models.insert(part.Model);
			}
		}

		for (const std::string& model : models)
		{
			const bool used = &from == tiles.get() && std::any_of(shots.begin(), shots.end(),
				[&](const Shot& shot)
				{
					return &shot.What != &subject && ((shot.What.Kind == PreviewKind::Model && Inner(shot.What.Path) == model) ||
						std::any_of(shot.What.Parts.begin(), shot.What.Parts.end(), [&](const Part& part) { return part.Model == model; }));
				});

			if (!used)
			{
				ReleaseModel(from, model);
			}
		}
	}

	void Thumbnails::StartShots()
	{
		const bool flush = stale || made >= ShotsBeforeFlush;

		if (flush && shots.empty())
		{
			tiles->Release("");
			stale = false;
			made = 0;
		}
		else if (flush)
		{
			return;
		}

		if (!editor.scene || editor.content.GetPendingCount() > 0)
		{
			return; // What the scene needs goes first.
		}

		const std::size_t most = editor.playing ? 1 : MostShots;

		for (const std::string& name : wanted)
		{
			if (shots.size() >= most)
			{
				return;
			}

			const auto found = entries.find(name);

			if (found == entries.end() || found->second.Now != State::Waiting)
			{
				continue;
			}

			Entry& entry = found->second;
			Shot shot;
			shot.Entry = name;
			shot.What = { entry.Kind, entry.Path, std::move(entry.Parts) };
			shot.Side = TileSide;
			shot.Stamp = entry.Stamp;
			shot.Since = Now();

			if (const auto* fields = entry.Edited != 0 ? editor.session.FindAsset(Inner(name)) : nullptr)
			{
				shot.Fields = *fields;
				shot.Stamp = 0; // Nothing to keep on disk.
			}

			if (entry.Kind == PreviewKind::Material)
			{
				shot.Look = { 0.0f, 14.0f, 1.0f };
			}

			entry.Now = State::Drawing;
			++made;
			shots.push_back(std::move(shot));
		}
	}

	void Thumbnails::EndShot(Shot& shot, const std::string& problem)
	{
		if (shot.View)
		{
			if (shot.Side == TileSide)
			{
				idleViews.push_back(shot.View);
			}
			else
			{
				services.Renderer->GetViewports().Destroy(shot.View);
			}

			shot.View = {};
		}

		if (shot.Fields)
		{
			stale = true;
		}

		Release(*tiles, shot.What);

		if (problem.empty())
		{
			return;
		}

		if (shot.Answer)
		{
			shot.Answer->Problem = problem;
			shot.Answer->Done.store(true, std::memory_order_release);
		}
		else if (const auto found = entries.find(shot.Entry); found != entries.end())
		{
			DropTexture(found->first, found->second);
			found->second.Problem = problem;
			found->second.Now = State::Broken;
		}
	}

	bool Thumbnails::AdvanceShot(Shot& shot)
	{
		auto& views = services.Renderer->GetViewports();

		if (Now() - shot.Since > 90.0)
		{
			EndShot(shot, "It took too long to draw.");
			return true;
		}

		if (!shot.Drawn)
		{
			if (shot.Frames++ == 0 && shot.Fields)
			{
				tiles->SetMaterial(Inner(shot.What.Path), *shot.Fields);
			}

			Stage stage;

			if (!Gather(*tiles, shot.What, stage))
			{
				return false;
			}

			if (!stage.Problem.empty())
			{
				EndShot(shot, stage.Problem);
				return true;
			}

			if (shot.View)
			{
				// The second time.
			}
			else if (shot.Side == TileSide && !idleViews.empty())
			{
				shot.View = idleViews.back();
				idleViews.pop_back();
			}
			else
			{
				Engine::SceneViewportDesc desc;
				desc.Width = desc.Height = shot.Side * (shot.Side > 512 ? 2 : Samples);
				desc.PointFilter = false;
				desc.DebugName = "Thumbnail";
				shot.View = views.Create(desc);
			}

			shot.Info = stage.Info;
			views.DrawStudio(shot.View, MakeScene(stage, shot.Look, 1.0f, shot.Middle), std::move(stage.Materials));
			views.RequestReadback(shot.View);
			shot.Drawn = true;
			return false;
		}

		Image image;

		if (!views.TakeReadback(shot.View, image.Rgba))
		{
			return false;
		}

		const auto size = views.GetImage(shot.View);
		image.Width = size.Width;
		image.Height = size.Height;

		if (!shot.Middle && shot.Look.Zoom == 1.0f && shot.What.Kind != PreviewKind::Material)
		{
			shot.Middle = FindDetail(image);

			if (shot.Middle)
			{
				shot.Drawn = false;
				return false;
			}
		}

		auto work = shot.Answer ? shot.Answer : std::make_shared<Work>();
		work->Stamp = shot.Stamp;
		work->Info = shot.What.Kind == PreviewKind::Material ? std::string() : shot.Info;
		const Place place{ editor.project->GetAssetsFolder(), editor.project->GetPrivateFolder(), editor.project->GetFolder() };

		if (!shot.Answer)
		{
			if (const auto found = entries.find(shot.Entry); found != entries.end())
			{
				found->second.Job = work;
				found->second.Now = State::Working;
				found->second.Checked = editor.seconds;
				++workers;
			}
		}

		editor.engine.GetJobSystem()->ScheduleBlocking(
			[work, place, path = shot.What.Path, image = std::move(image), side = shot.Side, answer = shot.Answer != nullptr]
			{
				const Image finished = Shrink(image, image.Width / side);

				if (answer)
				{
					work->Picture = { finished.Width, finished.Height, {} };
					work->Png = Swim::Tooling::EncodePng(finished);
				}
				else
				{
					Keep(place, path, finished, *work);
				}

				work->Done.store(true, std::memory_order_release);
			});
		EndShot(shot, {});
		return true;
	}

	// --- Once a frame -----------------------------------------------------------------

	bool Thumbnails::Prepare()
	{
		const auto& now = editor.engine.GetRenderServices();

		if (!editor.project || !now.HasRenderer() || editor.rendererSerial == 0)
		{
			return false;
		}

		if (serial != editor.rendererSerial)
		{
			// Another renderer: nothing the last one had is there any more.
			serial = editor.rendererSerial;
			shots.clear();
			idleViews.clear();
			table.View = {};
			table.Gathered = false;
			table.Fields = 0;
			table.Dirty = true;
			table.Drawn = table.Shown = false;
			recent.Clear();
			made = 0;

			for (auto& [name, entry] : entries)
			{
				entry.Texture = {};
				entry.Stamp = 0;
				entry.Edited = 0;

				if (entry.Now != State::Working)
				{
					entry.Now = State::Wanted;
				}
			}
		}

		services = now;
		services.Bridge = nullptr;

		if (!tiles)
		{
			tiles = std::make_unique<Engine::SceneContent>(editor.types);
			tiles->SetNamePrefix("Thumbnail/");
			shown = std::make_unique<Engine::SceneContent>(editor.types);
			shown->SetNamePrefix("Shown/");

			for (Engine::SceneContent* each : { tiles.get(), shown.get() })
			{
				each->SetServices(&services, editor.engine.GetAssetSystem(), editor.engine.GetJobSystem());
				each->SetRoot(editor.project->GetAssetsFolder(), editor.project->GetPrivateFolder() / "Cooked");
			}
		}

		if (!services.Meshes->Find("Editor/Ball"))
		{
			services.Meshes->Register("Editor/Ball", Engine::ProceduralMeshes::MakeSphere(0.5f, 128, 64)); // Round at any size.
		}

		return true;
	}

	void Thumbnails::Update()
	{
		if (player.Seen != frame && player.Voice)
		{
			StopVoice(); // Nobody sees it any more.
		}

		if (!Prepare())
		{
			wanted.clear();
			++frame;
			return;
		}

		if (editor.scene)
		{
			tiles->Update(*editor.scene);
			shown->Update(*editor.scene);
		}

		// What helper threads have done.
		int uploads = 0;

		for (auto& [name, entry] : entries)
		{
			if (entry.Job && entry.Job->Done.load(std::memory_order_acquire) && (!entry.Job->Asset || uploads < MostUploads))
			{
				uploads += entry.Job->Asset ? 1 : 0;
				FinishWork(name, entry);
			}
		}

		// The next ones: only of what was seen in this frame, in the order it is shown.
		for (const std::string& name : wanted)
		{
			Entry& entry = entries.find(name)->second;

			if (entry.Texture)
			{
				recent.Touch(name);
			}

			const bool rests = entry.Now == State::Ready || entry.Now == State::Broken;

			if (rests && entry.Kind == PreviewKind::Material && !editor.gui.IsMouseDown())
			{
				const auto* fields = editor.session.FindAsset(Inner(name));
				const std::size_t edited = fields ? std::hash<std::string>{}(Engine::DumpFields(*fields)) | 1 : 0;

				if (edited != entry.Edited)
				{
					entry.Edited = edited;
					entry.Stamp = edited != 0 ? entry.Stamp : 0;
					entry.Now = edited != 0 ? State::Waiting : State::Wanted;
					stale = true;
					continue;
				}
			}

			const bool check = rests && entry.Edited == 0 && editor.seconds - entry.Checked > CheckEvery;

			if ((entry.Now == State::Wanted || check) && workers < MostWorkers)
			{
				StartWork(entry);
			}
		}

		StartShots();

		for (std::size_t i = 0; i < shots.size();)
		{
			bool over = true;

			try
			{
				over = AdvanceShot(shots[i]);
			}
			catch (const std::exception& failure)
			{
				EndShot(shots[i], failure.what());
			}

			if (over)
			{
				shots.erase(shots.begin() + static_cast<std::ptrdiff_t>(i));
			}
			else
			{
				++i;
			}
		}

		while (const auto name = recent.TakeExcess())
		{
			if (const auto found = entries.find(*name); found != entries.end())
			{
				DropTexture(found->first, found->second);
				found->second.Stamp = 0;

				if (found->second.Now == State::Ready)
				{
					found->second.Now = State::Wanted;
				}
			}
		}

		if (table.Seen != frame && !table.Path.empty())
		{
			CloseTable();
		}

		wanted.clear();
		++frame;
	}

	std::size_t Thumbnails::GetWaitingCount() const
	{
		return static_cast<std::size_t>(std::count_if(entries.begin(), entries.end(),
			[this](const auto& entry)
			{
				return entry.second.Seen + 2 >= frame && entry.second.Now != State::Ready && entry.second.Now != State::Broken;
			}));
	}

	void Thumbnails::CloseTable()
	{
		if (serial == editor.rendererSerial && services.HasRenderer())
		{
			if (table.View)
			{
				services.Renderer->GetViewports().Destroy(table.View);
			}

			if (shown)
			{
				Release(*shown, table.What);
				shown->Release("");
			}
		}

		table = {};
	}

	void Thumbnails::Clear()
	{
		StopVoice();
		player = {};
		CloseTable();

		if (serial == editor.rendererSerial && services.HasRenderer())
		{
			for (auto& [name, entry] : entries)
			{
				DropTexture(name, entry);
			}

			for (Shot& shot : shots)
			{
				if (shot.View)
				{
					idleViews.push_back(shot.View);
				}

				Release(*tiles, shot.What);
			}

			for (const auto view : idleViews)
			{
				services.Renderer->GetViewports().Destroy(view);
			}

			if (tiles)
			{
				tiles->Release("");
			}
		}

		for (Shot& shot : shots)
		{
			if (shot.Answer)
			{
				shot.Answer->Problem = "The project was closed.";
				shot.Answer->Done.store(true, std::memory_order_release);
			}
		}

		shots.clear();
		idleViews.clear();
		entries.clear();
		recent.Clear();
		wanted.clear();
		pictureShown.clear();
		workers = 0;
		made = 0;
		stale = false;
		tiles.reset();
		shown.reset();
	}

	// --- Tiles ------------------------------------------------------------------------

	bool Thumbnails::DrawEntry(const Rect& area, const Entry& entry)
	{
		if (!entry.Texture || !services.HasRenderer() || !services.Meshes->IsResident(services.Meshes->Resolve(entry.Texture)))
		{
			return false;
		}

		const float width = std::min(area.W, area.H * entry.Aspect);
		editor.gui.Image(area.Center(width, width / entry.Aspect), services.Meshes->GetBindlessIndex(entry.Texture), entry.Aspect);
		return true;
	}

	bool Thumbnails::Tile(const Rect& area, const std::string& path)
	{
		Gui& gui = editor.gui;
		const std::string extension = ExtensionOf(path);
		const PreviewKind kind = GetPreviewKind(extension);

		if (kind == PreviewKind::None || !Prepare())
		{
			return false;
		}

		const Entry& entry = Request(path);

		if (entry.Now == State::Broken)
		{
			gui.Box(area, Style::Window, WithAlpha(Style::Danger, 0.5f), 3.0f);
			gui.DrawIcon(Icon::Warning, { area.X, area.Y, area.W, area.H - 14 }, Style::Danger, 24.0f);
			gui.Text("Cannot be read", { area.X, area.Bottom() - 20, area.W, 14 }, Style::Danger, Align::Center, 10.0f);
			gui.Tooltip(area, path + "\n" + entry.Problem);
			return true;
		}

		if (kind == PreviewKind::Sound)
		{
			const Color color = ToColor(SoundColor(extension));
			gui.Box(area, Style::Field, WithAlpha(color, 0.35f), 3.0f);

			if (!DrawEntry(area.Inset(3, 12), entry))
			{
				gui.DrawIcon(Icon::Wave, area, WithAlpha(color, 0.5f), 24.0f);
			}

			const std::string name = UpperName(extension);
			const Rect badge{ area.X + 3, area.Y + 3, gui.MeasureText(name, 9.0f, Font::Bold) + 8.0f, 13 };
			gui.Fill(badge, WithAlpha(color, 0.9f), 2.0f);
			gui.Text(name, badge, Style::Window, Align::Center, 9.0f, Font::Bold);
			gui.Text(entry.Info, { area.X, area.Bottom() - 15, area.W - 4, 13 }, Style::Text, Align::Right, 10.0f);
			return true;
		}

		return DrawEntry(area, entry);
	}

	bool Thumbnails::FolderTile(const Rect& area, const std::vector<std::string>& paths)
	{
		if (!Prepare())
		{
			return false;
		}

		bool any = false;

		for (const std::string& path : paths)
		{
			any = static_cast<bool>(Request(path).Texture) || any;
		}

		if (!any)
		{
			return false; // Nothing yet, or nothing that can be seen.
		}

		editor.gui.Box(area, Style::Field, WithAlpha(Style::AccentDeep, 0.8f), 3.0f);
		const Rect inside = area.Inset(3);
		const float width = (inside.W - 2) * 0.5f;
		const float height = (inside.H - 2) * 0.5f;

		for (std::size_t i = 0; i < std::min<std::size_t>(4, paths.size()); ++i)
		{
			const Rect place = paths.size() == 1
				? inside
				: Rect{ inside.X + static_cast<float>(i % 2) * (width + 2), inside.Y + static_cast<float>(i / 2) * (height + 2), width, height };
			DrawEntry(place, Request(paths[i]));
		}

		editor.gui.DrawIcon(Icon::Folder, { area.X + 2, area.Bottom() - 20, 18, 18 }, Style::AccentBright, 16.0f);
		return true;
	}

	// --- In the inspector -------------------------------------------------------------

	bool Thumbnails::Inspect(Rect& area, const std::string& path, const Engine::ValueObject* fields)
	{
		if (!Prepare())
		{
			return false;
		}

		switch (GetPreviewKind(ExtensionOf(path)))
		{
			case PreviewKind::Picture:
				PictureView(area, path);
				return true;
			case PreviewKind::Sound:
				Sound(area.CutTop(264), path);
				area.CutTop(8);
				return true;
			case PreviewKind::Material:
			case PreviewKind::Model:
				TurntableView(area, path, fields);
				return true;
			case PreviewKind::Prefab:
			{
				const Entry& entry = Request(path);

				if (entry.Now == State::Ready && !entry.Texture)
				{
					return false; // Nothing in it that can be seen.
				}

				if (entry.Now == State::Ready && entry.Aspect > 1.2f)
				{
					DrawEntry(area.CutTop(std::min(260.0f, area.W / entry.Aspect)), entry); // An interface, as it was seen last.
				}
				else
				{
					TurntableView(area, path, nullptr);
				}

				return true;
			}
			case PreviewKind::Scene:
			{
				const Entry& entry = Request(path);

				if (!entry.Texture)
				{
					return false;
				}

				DrawEntry(area.CutTop(std::min(260.0f, area.W / entry.Aspect)), entry);
				area.CutTop(6);
				return true;
			}
			default:
				return false;
		}
	}

	void Thumbnails::PictureView(Rect& area, const std::string& path)
	{
		Gui& gui = editor.gui;
		const Entry& entry = Request(path);
		const Rect room = area.CutTop(std::clamp(area.W / std::max(entry.Aspect, 0.2f), 120.0f, 300.0f));
		area.CutTop(4);
		gui.Box(room, Style::Window, Style::Border, Style::Radius);

		if (entry.Now == State::Broken)
		{
			gui.DrawIcon(Icon::Warning, { room.X, room.Y, room.W, room.H - 24 }, Style::Danger, 24.0f);
			gui.TextBlock("It cannot be read: " + entry.Problem, { room.X + 10, room.Y + room.H * 0.5f + 8, room.W - 20, 40 }, Style::Danger, Style::SmallSize);
			return;
		}

		// The picture itself; the small one until it is there.
		if (pictureShown != path)
		{
			pictureShown = path;
			shown->Release("");
		}

		if (const auto picture = shown->GetPicture(Inner(path)))
		{
			const float aspect = static_cast<float>(picture->Width) / static_cast<float>(std::max(1u, picture->Height));
			const Rect inside = room.Inset(4);
			const float width = std::min(inside.W, inside.H * aspect);
			const Rect place = inside.Center(width, width / aspect);
			Checker(gui, place, 10.0f);
			gui.Image(place, picture->Texture, aspect);
			gui.Text(std::to_string(picture->Width) + " x " + std::to_string(picture->Height), area.CutTop(18), Style::TextDim, Align::Left, Style::SmallSize);
		}
		else
		{
			DrawEntry(room.Inset(4), entry);
			gui.Text(entry.Info, area.CutTop(18), Style::TextDim, Align::Left, Style::SmallSize);
		}
	}

	void Thumbnails::TurntableView(Rect& area, const std::string& path, const Engine::ValueObject* fields)
	{
		Gui& gui = editor.gui;
		const PreviewKind kind = GetPreviewKind(ExtensionOf(path));
		const Entry& entry = Request(path);
		const PreviewLook start = kind == PreviewKind::Material ? PreviewLook{ 0.0f, 14.0f, 1.0f } : PreviewLook{};

		if (table.Path != path || (entry.Stamp != 0 && table.Stamp != 0 && entry.Stamp != table.Stamp && entry.Edited == 0))
		{
			const bool same = table.Path == path; // The file was changed.
			const PreviewLook look = table.Look;
			const auto shape = table.What.Shape;
			CloseTable();
			pictureShown.clear();
			table.Path = path;
			table.What = { kind, path, {}, same ? shape : Engine::BuiltinMesh::Count };
			table.Look = same ? look : start;

			if (kind == PreviewKind::Prefab)
			{
				table.What.Parts = ReadParts({ editor.project->GetAssetsFolder(), editor.project->GetPrivateFolder(), editor.project->GetFolder() }, path);
			}
		}

		table.Stamp = entry.Stamp;
		table.Seen = frame;
		const Rect room = area.CutTop(std::clamp(area.W * 0.75f, 160.0f, 300.0f));
		area.CutTop(4);
		gui.PushId("Preview");

		// Turned by dragging, nearer and farther with the wheel.
		const Interaction it = gui.Interact("Turn", room);

		if (it.Dragging)
		{
			table.Look.Yaw = std::fmod(table.Look.Yaw - it.Delta.X * 0.6f, 360.0f);
			table.Look.Pitch = std::clamp(table.Look.Pitch + it.Delta.Y * 0.5f, -88.0f, 88.0f);
			table.Dirty = true;
		}

		if (it.Hovered && gui.GetWheel() != 0.0f)
		{
			table.Look.Zoom = std::clamp(table.Look.Zoom * std::pow(1.15f, gui.GetWheel()), 0.4f, 12.0f);
			table.Dirty = true;
			gui.EatWheel();
		}

		if (it.DoubleClicked)
		{
			table.Look = start;
			table.Dirty = true;
		}

		// Twice as large as it is shown, up to a limit; its size follows in steps.
		const float pixels = gui.GetScale() * 2.0f;
		const auto step = [](float size) { return std::clamp(static_cast<std::uint32_t>(std::ceil(size / 64.0f)) * 64u, 64u, 1536u); };
		const std::uint32_t width = step(room.W * pixels);
		const std::uint32_t height = step(room.H * pixels);
		auto& views = services.Renderer->GetViewports();

		if (!table.View || width != table.Width || height != table.Height)
		{
			if (table.View)
			{
				views.Destroy(table.View);
			}

			Engine::SceneViewportDesc desc;
			desc.Width = table.Width = width;
			desc.Height = table.Height = height;
			desc.PointFilter = false;
			desc.DebugName = "Asset preview";
			table.View = views.Create(desc);
			table.Dirty = true;
			table.Drawn = table.Shown = false;
		}

		if (kind == PreviewKind::Material && fields)
		{
			const std::size_t hash = std::hash<std::string>{}(Engine::DumpFields(*fields));

			if (hash != table.Fields)
			{
				table.Fields = hash;
				table.Gathered = false;
				shown->SetMaterial(Inner(path), *fields);
			}
		}

		if (!table.Gathered)
		{
			Stage stage;

			if (Gather(*shown, table.What, stage))
			{
				table.Made = std::move(stage);
				table.Gathered = true;
				table.Dirty = true;
			}
		}

		const float aspect = static_cast<float>(width) / static_cast<float>(height);

		if (table.Gathered && table.Dirty && table.Made.Problem.empty() && views.IsIdle(table.View))
		{
			views.DrawStudio(table.View, MakeScene(table.Made, table.Look, aspect), table.Made.Materials);
			table.Dirty = false;
			table.Drawn = true;
		}

		gui.Box(room, Style::Window, it.Hovered || it.Held ? Style::AccentDeep : Style::Border, Style::Radius);

		if (!table.Made.Problem.empty())
		{
			gui.DrawIcon(Icon::Warning, { room.X, room.Y, room.W, room.H - 24 }, Style::Danger, 24.0f);
			gui.TextBlock(table.Made.Problem, { room.X + 10, room.Y + room.H * 0.5f + 8, room.W - 20, 60 }, Style::Danger, Style::SmallSize);
		}
		else if (table.Drawn && (table.Shown || views.IsIdle(table.View)))
		{
			table.Shown = true;
			gui.Image(room.Inset(1), views.GetImage(table.View).Texture, aspect);
		}
		else
		{
			gui.Text("Reading...", room, Style::TextFaint, Align::Center);
		}

		if (kind == PreviewKind::Material)
		{
			constexpr std::array shapes{ std::pair{ Engine::BuiltinMesh::Sphere, "Ball" }, std::pair{ Engine::BuiltinMesh::Cube, "Box" },
				std::pair{ Engine::BuiltinMesh::Plane, "Flat" } };
			Rect row = area.CutTop(22);

			for (const auto& [shape, name] : shapes)
			{
				if (gui.Button(name, Rect(row.CutLeft(52)).Inset(1, 1), true, table.Made.Shape == shape))
				{
					table.What.Shape = shape;
					table.Look = shape == Engine::BuiltinMesh::Cube ? PreviewLook{} : start;
					table.Gathered = false;
				}
			}

			gui.Text("Drag to turn", row, Style::TextFaint, Align::Right, Style::SmallSize);
			area.CutTop(6);
		}
		else
		{
			Rect row = area.CutTop(18);
			gui.Text("Drag to turn", row.CutRight(80), Style::TextFaint, Align::Right, Style::SmallSize);
			gui.Text(table.Made.Info, row, Style::TextDim, Align::Left, Style::SmallSize);
		}

		gui.PopId();
	}

	// --- Sounds -----------------------------------------------------------------------

	void Thumbnails::OpenSound(const std::string& path)
	{
		StopVoice();
		const float volume = player.Volume;
		const bool loop = player.Loop;
		player = {};
		player.Path = path;
		player.Volume = volume;
		player.Loop = loop;
		player.File = std::make_shared<SoundFile>();
		editor.engine.GetJobSystem()->ScheduleBlocking(
			[file = player.File, from = editor.project->Resolve(path)]
			{
				std::string error;

				if (const auto sound = Engine::DecodeAudioFile(from, &error); sound && !sound->Mono.empty())
				{
					file->Duration = sound->Duration;
					file->SampleRate = sound->SampleRate;
					file->Channels = sound->Channels;
					file->Peaks = MakePeaks(sound->Mono, 65536);
				}
				else
				{
					file->Problem = error.empty() ? "There is no sound in it." : error;
				}

				file->Done.store(true, std::memory_order_release);
			});
	}

	void Thumbnails::StopVoice()
	{
		if (auto* audio = editor.engine.GetAudio(); audio && player.Voice)
		{
			audio->Stop(player.Voice);
		}

		player.Voice = {};
		player.Playing = false;
	}

	void Thumbnails::StartVoice()
	{
		auto* audio = editor.engine.GetAudio();

		if (!audio)
		{
			return;
		}

		if (player.Voice)
		{
			audio->Stop(player.Voice);
		}

		audio->SetHeld(false);
		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::Ui;
		params.Volume = player.Volume;
		params.Loop = player.Loop;
		params.StartSeconds = static_cast<float>(player.At);
		player.Voice = audio->Play(Inner(player.Path), params);
		player.Playing = static_cast<bool>(player.Voice);
		player.Restarted = Now();
	}

	void Thumbnails::Sound(const Rect& area, const std::string& path)
	{
		Gui& gui = editor.gui;
		auto* audio = editor.engine.GetAudio();

		if (player.Path != path)
		{
			OpenSound(path);
		}

		const bool first = player.Seen != frame; // It may be on the stage and in the inspector.
		player.Seen = frame;
		const bool ready = player.File->Done.load(std::memory_order_acquire);
		const SoundFile& file = *player.File;
		const std::string extension = ExtensionOf(path);
		const Color color = ToColor(SoundColor(extension));
		gui.PushId("Player");
		Rect rest = area;
		Rect head = rest.CutTop(20);
		const std::string kind = UpperName(extension);
		const Rect badge = Rect(head.CutLeft(gui.MeasureText(kind, 10.0f, Font::Bold) + 12)).Inset(0, 3);
		gui.Fill(badge, color, 2.0f);
		gui.Text(kind, badge, Style::Window, Align::Center, 10.0f, Font::Bold);
		head.CutLeft(8);

		if (!ready || !file.Problem.empty())
		{
			gui.Box(rest, Style::Window, Style::Border, Style::Radius);
			gui.Text(ready ? "It cannot be read: " + file.Problem : std::string("Reading..."), rest.Inset(8, 0), ready ? Style::Danger : Style::TextDim, Align::Center);
			gui.PopId();
			return;
		}

		char facts[96];
		std::snprintf(facts, sizeof(facts), "%g kHz, %s, %s", file.SampleRate / 1000.0,
			file.Channels == 1		 ? "mono"
				: file.Channels == 2 ? "stereo"
									 : (std::to_string(file.Channels) + " channels").c_str(),
			FormatSeconds(file.Duration).c_str());
		gui.Text(facts, head, Style::TextDim, Align::Left, Style::SmallSize);

		// Where it is, from the audio thread's own clock.
		if (first && player.Playing && audio)
		{
			if (audio->IsPlaying(player.Voice))
			{
				if (const auto at = audio->GetPlaybackSeconds(player.Voice))
				{
					player.At = std::clamp(*at, 0.0, file.Duration);
				}
			}
			else if (Now() - player.Restarted > 0.1)
			{
				player.Voice = {};
				player.Playing = false;
				player.At = 0.0;
			}
		}

		// Buttons at the bottom, the wave in what is left, a ruler over it.
		Rect buttons = rest.CutBottom(26);
		rest.CutBottom(4);
		const Rect whole = rest.CutBottom(10);
		rest.CutBottom(2);
		const Rect ruler = rest.CutTop(18);
		const Rect wave = rest;
		gui.Fill(ruler, Style::Header);
		gui.Box(wave, Style::Window, Style::Border, 0.0f);
		const Rect both{ wave.X, ruler.Y, wave.W, wave.Bottom() - ruler.Y };
		const Interaction it = gui.Interact("Wave", both);
		const double span = player.To - player.From;
		const auto placeAt = [&](float x) { return player.From + span * std::clamp((x - wave.X) / std::max(1.0f, wave.W), 0.0f, 1.0f); };
		const auto xOf = [&](double seconds) { return wave.X + wave.W * static_cast<float>((seconds / std::max(file.Duration, 1.0e-6) - player.From) / span); };

		if (it.Hovered && gui.GetWheel() != 0.0f)
		{
			// Nearer, about the place under the pointer.
			const double at = placeAt(gui.GetMouse().X);
			const double least = std::min(1.0, 128.0 / static_cast<double>(std::max<std::size_t>(1, file.Peaks.size())));
			const double next = std::clamp(span * std::pow(1.25, -gui.GetWheel()), least, 1.0);
			player.From = std::clamp(at - (at - player.From) * next / span, 0.0, 1.0 - next);
			player.To = player.From + next;
			gui.EatWheel();
		}

		if (it.Held)
		{
			const double to = std::min(placeAt(gui.GetMouse().X) * file.Duration, std::max(0.0, file.Duration - 0.005));

			if (std::abs(to - player.At) > 1.0e-4 || it.Pressed)
			{
				player.At = to;

				// Heard while it is dragged, in short pieces.
				if (player.Playing && Now() - player.Restarted > 0.07)
				{
					StartVoice();
				}
				else if (!player.Playing && player.Voice)
				{
					StopVoice(); // It was paused elsewhere.
				}
			}
		}
		else if (it.Released && player.Playing)
		{
			StartVoice();
		}

		// The ruler: a mark at round times, not too close together.
		{
			const double seen = std::max(file.Duration * (player.To - player.From), 1.0e-4);
			const double least = seen * 58.0 / std::max(1.0f, wave.W);
			double step = std::pow(10.0, std::floor(std::log10(least)));

			for (const double factor : { 1.0, 2.0, 5.0, 10.0 })
			{
				if (step * factor >= least)
				{
					step *= factor;
					break;
				}
			}

			gui.PushClip(both);

			for (double at = std::ceil(player.From * file.Duration / step) * step; at <= player.To * file.Duration + step * 0.01; at += step)
			{
				const float x = xOf(at);
				gui.Fill({ x, ruler.Y + 11, 1, 7 }, Style::TextFaint);
				gui.Fill({ x, wave.Y, 1, wave.H }, WithAlpha(Style::Border, 0.8f));
				char text[24];

				if (step >= 1.0 && file.Duration >= 60.0)
				{
					std::snprintf(text, sizeof(text), "%d:%02d", static_cast<int>(at + 0.5) / 60, static_cast<int>(at + 0.5) % 60);
				}
				else
				{
					std::snprintf(text, sizeof(text), "%.*f", step >= 1.0 ? 0 : step >= 0.1 ? 1 : step >= 0.01 ? 2 : 3, at);
				}

				gui.Text(text, { x + 3, ruler.Y, 52, 14 }, Style::TextDim, Align::Left, 9.0f);
			}

			gui.PopClip();
		}

		// The wave: what was played bright, the rest quieter.
		const auto drawWave = [&](const Rect& place, double from, double to, float column, float line, bool strong)
		{
			const auto count = static_cast<std::size_t>(std::max(1.0f, place.W / column));
			const auto peaks = ResamplePeaks(file.Peaks, from, to, count);
			const float middle = place.Y + place.H * 0.5f;
			const float half = place.H * 0.48f;

			for (std::size_t i = 0; i < peaks.size(); ++i)
			{
				const float x = place.X + static_cast<float>(i) * column;
				const double at = (from + (to - from) * (static_cast<double>(i) + 0.5) / static_cast<double>(count)) * file.Duration;
				const float shine = !strong ? 0.4f : at <= player.At ? 1.0f : 0.5f;
				const float top = std::clamp(peaks[i].Max, 0.0f, 1.0f) * half;
				const float bottom = std::clamp(-peaks[i].Min, 0.0f, 1.0f) * half;
				const float loud = std::min(peaks[i].Rms, 1.0f) * half;
				gui.Fill({ x, middle - std::max(top, 0.5f), line, std::max(top, 0.5f) + std::max(bottom, 0.5f) }, WithAlpha(color, 0.45f * shine));

				if (strong)
				{
					gui.Fill({ x, middle - loud, line, loud * 2.0f }, WithAlpha(color, shine));
				}
			}
		};
		gui.PushClip(wave);
		drawWave(wave.Inset(0, 2), player.From, player.To, 2.0f, 1.5f, true);
		gui.PopClip();
		gui.PushClip(both);
		const float head2 = xOf(player.At);
		gui.Fill({ head2 - 0.75f, ruler.Y, 1.5f, both.H }, Style::TextStrong);
		gui.Fill({ head2 - 4, ruler.Y, 8, 6 }, Style::Accent, 2.0f);
		gui.PopClip();

		// All of it, small, with the part that is seen: dragged along when it is zoomed.
		gui.Fill(whole, Style::Field);
		drawWave(whole, 0.0, 1.0, 2.0f, 1.0f, false);
		const Interaction bar = gui.Interact("Part", whole);

		if (bar.Held)
		{
			const double width = player.To - player.From;
			const double middle = std::clamp((gui.GetMouse().X - whole.X) / std::max(1.0f, whole.W), 0.0f, 1.0f);
			player.From = std::clamp(middle - width * 0.5, 0.0, 1.0 - width);
			player.To = player.From + width;
		}

		if (player.To - player.From < 0.999)
		{
			gui.Box({ whole.X + whole.W * static_cast<float>(player.From), whole.Y, std::max(4.0f, whole.W * static_cast<float>(player.To - player.From)), whole.H },
				WithAlpha(Style::Accent, 0.25f), Style::Accent, 0.0f);
		}

		// Play, stop, again and again, how loud.
		if (gui.IconButton("Play", player.Playing ? Icon::Pause : Icon::Play, Rect(buttons.CutLeft(28)).Center(24, 24), player.Playing ? "Pause" : "Play", player.Playing,
				audio != nullptr))
		{
			if (player.Playing)
			{
				StopVoice();
			}
			else
			{
				StartVoice();
			}
		}

		if (gui.IconButton("Stop", Icon::Stop, Rect(buttons.CutLeft(28)).Center(24, 24), "Stop, and back to the start", false, audio != nullptr))
		{
			StopVoice();
			player.At = 0.0;
		}

		if (gui.IconButton("Loop", Icon::Refresh, Rect(buttons.CutLeft(28)).Center(24, 24), "Again and again", player.Loop))
		{
			player.Loop = !player.Loop;

			if (player.Playing)
			{
				StartVoice();
			}
		}

		buttons.CutLeft(6);
		char at[48];
		std::snprintf(at, sizeof(at), "%.2f / %.2f", player.At, file.Duration);
		gui.Text(at, buttons.CutLeft(96), Style::Text, Align::Left, Style::SmallSize, Font::Mono);
		double volume = static_cast<double>(player.Volume) * 100.0;
		const Rect slider = Rect(buttons.CutRight(std::min(96.0f, buttons.W))).Inset(0, 3);

		if (gui.Number("Volume", slider, volume, { .Min = 0.0, .Max = 100.0, .Step = 1.0, .Integer = true, .Slider = true }).Changed)
		{
			player.Volume = static_cast<float>(volume / 100.0);

			if (audio && player.Voice)
			{
				audio->SetVolume(player.Voice, player.Volume);
			}
		}

		gui.Tooltip(slider, "Volume");
		gui.PopId();
	}

	// --- For agents -------------------------------------------------------------------

	void Thumbnails::Ask(const Json& arguments, std::function<void(Json)> reply, std::function<void(std::string)> fail)
	{
		const std::string path = arguments["path"].AsString();
		const PreviewKind kind = GetPreviewKind(ExtensionOf(path));

		if (!editor.FindAsset(path) || kind == PreviewKind::None)
		{
			fail(kind == PreviewKind::None ? "There are pictures of textures, sounds, materials, models, prefabs and scenes." : "There is no file " + path + ".");
			return;
		}

		if (!Prepare())
		{
			fail("There is no renderer now.");
			return;
		}

		const auto side = static_cast<std::uint32_t>(std::clamp<std::int64_t>(arguments["size"].AsInt(512), 64, 1024));
		auto work = std::make_shared<Work>();
		const Place place{ editor.project->GetAssetsFolder(), editor.project->GetPrivateFolder(), editor.project->GetFolder() };
		auto parts = kind == PreviewKind::Prefab ? ReadParts(place, path) : std::vector<Part>();

		if (kind == PreviewKind::Material || kind == PreviewKind::Model || !parts.empty())
		{
			Shot shot;
			shot.Answer = work;
			shot.What = { kind, path, std::move(parts) };
			shot.Side = side;
			shot.Since = Now();
			shot.Look = kind == PreviewKind::Material ? PreviewLook{ 0.0f, 14.0f, 1.0f } : PreviewLook{};
			shot.Look.Yaw = static_cast<float>(arguments["yaw"].AsNumber(shot.Look.Yaw));
			shot.Look.Pitch = static_cast<float>(arguments["pitch"].AsNumber(shot.Look.Pitch));
			shot.Look.Zoom = static_cast<float>(arguments["zoom"].AsNumber(1.0));

			if (const auto* fields = kind == PreviewKind::Material ? editor.session.FindAsset(Inner(path)) : nullptr)
			{
				shot.Fields = *fields;
			}

			if (shots.empty())
			{
				tiles->Release(""); // Files may have been written just now.
				made = 0;
				stale = false;
			}

			shots.push_back(std::move(shot));
		}
		else
		{
			editor.engine.GetJobSystem()->ScheduleBlocking(
				[work, place, path, kind, side]
				{
					try
					{
						MakeFlat(place, path, kind, side, *work);

						for (std::size_t i = 0; i + 3 < work->Picture.Rgba.size(); i += 4)
						{
							// A wave lies on nothing: on black for whoever looks at it alone.
							std::uint8_t* pixel = work->Picture.Rgba.data() + i;
							std::transform(pixel, pixel + 3, pixel, [alpha = pixel[3]](int part) { return static_cast<std::uint8_t>(part * alpha / 255); });
							pixel[3] = 255;
						}

						work->Png = Swim::Tooling::EncodePng(work->Picture);
					}
					catch (const std::exception& failure)
					{
						work->Problem = failure.what();
					}

					work->Done.store(true, std::memory_order_release);
				});
		}

		editor.agentWaits.push_back(
			[work, path, reply = std::move(reply), fail = std::move(fail)]
			{
				if (!work->Done.load(std::memory_order_acquire))
				{
					return false;
				}

				if (!work->Problem.empty() || work->Png.empty())
				{
					fail(work->Problem.empty() ? "There is no picture of it yet: open it once." : path + ": " + work->Problem);
					return true;
				}

				Json json = Json::MakeObject();
				json["path"] = path;
				json["about"] = work->Info;
				json["width"] = static_cast<std::int64_t>(work->Picture.Width);
				json["height"] = static_cast<std::int64_t>(work->Picture.Height);
				json["$content"] = Json::MakeArray();
				json["$content"].Push(Swim::Tooling::ImageContent(work->Png));
				reply(std::move(json));
				return true;
			});
	}

} // namespace SwimEditor
