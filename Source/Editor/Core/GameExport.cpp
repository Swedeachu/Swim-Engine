#include "Editor/Core/GameExport.h"

#include "Editor/Core/AssetRefs.h"
#include "Editor/Core/EditOperations.h"
#include "Editor/Core/Prefab.h"
#include "Engine/Assets/ContentHash.h"
#include "Engine/IO/Pack.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Animation/ChannelClip.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <functional>
#include <set>
#include <span>
#include <stdexcept>
#include <system_error>

namespace SwimEditor
{

	using Engine::CookUse;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Json;

	namespace
	{

		constexpr const char* ManifestName = "Exported.json";

		struct Stopped
		{
		};

		// A problem the person can do something about, in their words.
		struct Problem : std::runtime_error
		{
			using std::runtime_error::runtime_error;
		};

		std::string Lower(std::string text)
		{
			std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return text;
		}

		std::string Why(const std::error_code& code)
		{
			return std::generic_category().message(code.default_error_condition().value());
		}

		std::string HashOf(std::span<const std::byte> bytes)
		{
			return Swim::Assets::ComputeContentHash(bytes).ToHex();
		}

		std::string HashOfFile(const std::filesystem::path& file)
		{
			const auto bytes = Swim::Platform::ReadWholeFile(file);
			return bytes ? HashOf(*bytes) : std::string();
		}

		// Which files earlier exports wrote here, each with the hashes it may have.
		std::map<std::string, std::set<std::string>> ReadManifest(const std::filesystem::path& folder)
		{
			std::map<std::string, std::set<std::string>> files;
			const auto text = Swim::Platform::ReadWholeTextFile(folder / ManifestName);
			const auto json = text ? Json::TryParse(*text) : std::nullopt;

			if (!json || (*json)["Format"].AsString() != "swim.export")
			{
				return files;
			}

			for (const Json& file : (*json)["Files"].GetArray())
			{
				// It is a file anybody can have changed, and files are deleted by it: nothing outside
				// of the folder, neither by its name nor through a link.
				if (!IsPathInExport(file["Path"].AsString()))
				{
					continue;
				}

				const auto path = PathFromUtf8(file["Path"].AsString()).lexically_normal();
				std::error_code code;
				const auto real = std::filesystem::weakly_canonical((folder / path).parent_path(), code);
				const auto inside = code ? std::filesystem::path("..") : real.lexically_relative(std::filesystem::weakly_canonical(folder, code));

				if (code || inside.empty() || *inside.begin() == "..")
				{
					continue;
				}

				for (const Json& hash : file["Hashes"].GetArray())
				{
					files[PathToUtf8(path)].insert(hash.AsString());
				}
			}

			return files;
		}

		void WriteManifest(const std::filesystem::path& folder, const std::map<std::string, std::set<std::string>>& files)
		{
			Json json = Json::MakeObject();
			json["Format"] = "swim.export";
			json["About"] = "Files the Swim Editor wrote here. The next export replaces these and no others.";
			json["Files"] = Json::MakeArray();

			for (const auto& [path, hashes] : files)
			{
				Json file = Json::MakeObject();
				file["Path"] = path;
				file["Hashes"] = Json::MakeArray();

				for (const std::string& hash : hashes)
				{
					file["Hashes"].Push(hash);
				}

				json["Files"].Push(std::move(file));
			}

			std::string error;

			if (!Swim::Platform::WriteFileAtomic(folder / ManifestName, json.Dump(1) + "\n", &error))
			{
				throw Problem("The export folder cannot be written: " + error);
			}
		}

		// Everything that goes into the export, by path in its folder.
		using Files = std::map<std::string, std::vector<std::byte>>;

		// Files that would have to be replaced and are not (or no longer) an export's own.
		std::vector<std::string> FindForeign(const std::filesystem::path& folder, const Files& files,
			const std::map<std::string, std::set<std::string>>& written)
		{
			std::vector<std::string> foreign;
			std::error_code code;

			for (const auto& [path, bytes] : files)
			{
				const auto target = folder / PathFromUtf8(path);

				if (!std::filesystem::exists(std::filesystem::symlink_status(target, code)))
				{
					continue;
				}

				const auto known = written.find(path);

				if (known == written.end() || !std::filesystem::is_regular_file(target, code) || !known->second.contains(HashOfFile(target)))
				{
					foreign.push_back(path);
				}
			}

			return foreign;
		}

		void WriteExport(const std::filesystem::path& folder, const Files& files, const std::function<void(float)>& progress)
		{
			std::error_code code;
			std::filesystem::create_directories(folder, code);

			if (code || !std::filesystem::is_directory(folder, code))
			{
				throw Problem(PathToUtf8(folder) + " cannot be made" + (code ? " (" + Why(code) + ")" : std::string()) + ". Choose a folder you may write to.");
			}

			auto written = ReadManifest(folder);

			if (const auto foreign = FindForeign(folder, files, written); !foreign.empty())
			{
				std::string names;

				for (std::size_t i = 0; i < foreign.size() && i < 3; ++i)
				{
					names += (i > 0 ? ", " : "") + foreign[i];
				}

				throw Problem("In " + PathToUtf8(folder) + " are files this export would replace and that no export wrote, or that were changed since: " + names +
					(foreign.size() > 3 ? " and " + std::to_string(foreign.size() - 3) + " more" : "") + ". Nothing was touched. Choose another folder, or move them away.");
			}

			// All of it beside the old files first: a full disk or a stop leaves the last export whole.
			const auto staging = folder / PathFromUtf8(".exporting-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));

			if (!std::filesystem::create_directory(staging, code))
			{
				throw Problem(PathToUtf8(folder) + " cannot be written" + (code ? " (" + Why(code) + ")" : std::string()) + ". Choose a folder you may write to.");
			}

			struct Cleaner
			{
				std::filesystem::path Folder;

				~Cleaner()
				{
					std::error_code ignored;
					std::filesystem::remove_all(Folder, ignored); // Made above, by this export alone.
				}
			} cleaner{ staging };

			std::uint64_t total = 1;
			std::uint64_t at = 0;

			for (const auto& [path, bytes] : files)
			{
				total += bytes.size();
			}

			auto either = written;

			for (const auto& [path, bytes] : files)
			{
				const auto file = staging / PathFromUtf8(path);
				std::filesystem::create_directories(file.parent_path(), code);
				std::ofstream stream(file, std::ios::binary | std::ios::trunc);
				stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
				stream.close();

				if (!stream)
				{
					throw Problem(path + " could not be written. Is the disk full?");
				}

				either[path].insert(HashOf(bytes));
				at += bytes.size();
				progress(static_cast<float>(static_cast<double>(at) / static_cast<double>(total)));
			}

			// A program that runs cannot be replaced: better known before anything is.
			for (const auto& [path, bytes] : files)
			{
				const auto target = folder / PathFromUtf8(path);

				if (std::filesystem::exists(target, code) && !std::fstream(target, std::ios::binary | std::ios::in | std::ios::out))
				{
					throw Problem(path + " is in use or write protected. Close the game if it is running, then export again.");
				}
			}

			WriteManifest(folder, either); // Should it stop half way, the next export knows both.
			std::map<std::string, std::set<std::string>> now;

			for (const auto& [path, bytes] : files)
			{
				const auto target = folder / PathFromUtf8(path);
				std::filesystem::create_directories(target.parent_path(), code);
				std::filesystem::rename(staging / PathFromUtf8(path), target, code);

				if (code)
				{
					throw Problem(path + " could not be put in place (" + Why(code) + "). Export again once nothing uses that folder.");
				}

				now[path].insert(HashOf(bytes));
			}

			// What the last export wrote and this one does not have.
			for (const auto& [path, hashes] : written)
			{
				const auto target = folder / PathFromUtf8(path);

				if (!now.contains(path) && std::filesystem::is_regular_file(target, code) && hashes.contains(HashOfFile(target)))
				{
					std::filesystem::remove(target, code);
				}
			}

			WriteManifest(folder, now);
		}

		std::vector<std::byte> ReadOrFail(const std::filesystem::path& file, const std::string& what)
		{
			auto bytes = Swim::Platform::ReadWholeFile(file);

			if (!bytes)
			{
				throw Problem(what + " is missing (" + PathToUtf8(file) + ").");
			}

			return std::move(*bytes);
		}

		std::span<const std::byte> Bytes(const std::string& text)
		{
			return std::as_bytes(std::span(text));
		}

		void CollectPictures(const Engine::SceneDocument& document, std::set<std::string>& pictures)
		{
			for (const auto& record : document.GetEntities())
			{
				const auto* picture = record.Find("UI Picture");
				const auto* image = picture ? Engine::FindField(picture->Fields, "Image") : nullptr;

				if (image && !image->AsString().empty())
				{
					pictures.insert(image->AsString());
				}
			}
		}

		// Six times as wide as it is high (a PNG says so in its first bytes).
		bool IsSkyPicture(const std::vector<std::byte>& bytes)
		{
			if (bytes.size() < 24 || bytes[1] != std::byte{ 'P' } || bytes[2] != std::byte{ 'N' })
			{
				return false;
			}

			const auto number = [&bytes](std::size_t at)
			{
				std::uint64_t value = 0;

				for (std::size_t i = 0; i < 4; ++i)
				{
					value = value << 8 | std::to_integer<std::uint64_t>(bytes[at + i]);
				}

				return value;
			};
			return number(20) != 0 && number(16) == number(20) * 6;
		}

		std::optional<CookUse> GetTextureUse(std::string_view field)
		{
			return field == "BaseColorTexture" || field == "EmissiveTexture" ? std::optional(CookUse::Color)
				: field == "NormalTexture"									 ? std::optional(CookUse::Normal)
				: field == "SurfaceTexture"									 ? std::optional(CookUse::Data)
																			 : std::nullopt;
		}

	} // namespace

	bool IsPathInExport(std::string_view text)
	{
		const auto path = PathFromUtf8(text);

		// A colon also names a drive or a hidden part of a file.
		if (text.empty() || text.find(':') != std::string_view::npos || text.front() == '/' || text.front() == '\\' || path.is_absolute() || path.has_root_path())
		{
			return false;
		}

		return std::none_of(path.begin(), path.end(),
			[](const std::filesystem::path& part)
			{
				return part == "..";
			});
	}

	GameExport::~GameExport()
	{
		Cancel();

		if (thread.joinable())
		{
			thread.join();
		}
	}

	void GameExport::SetStep(std::string text, float value)
	{
		if (cancel.load(std::memory_order_acquire))
		{
			throw Stopped{};
		}

		progress.store(value, std::memory_order_relaxed);
		const std::scoped_lock lock(mutex);
		step = std::move(text);
	}

	std::string GameExport::GetStep() const
	{
		const std::scoped_lock lock(mutex);
		return step;
	}

	bool GameExport::Start(ExportSettings settings)
	{
		if (running)
		{
			return false;
		}

		running = true;
		cancel = false;
		done = false;
		progress = 0.0f;
		result = {};
		thread = std::thread(
			[this, settings = std::move(settings)]
			{
				const auto start = std::chrono::steady_clock::now();

				try
				{
					Run(settings);
					result.Ok = true;
				}
				catch (const Stopped&)
				{
					result.Cancelled = true;
				}
				catch (const std::exception& error)
				{
					result.Problem = error.what();
				}

				result.Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				done.store(true, std::memory_order_release);
			});
		return true;
	}

	std::optional<ExportResult> GameExport::TakeResult()
	{
		if (!running || !done.load(std::memory_order_acquire))
		{
			return std::nullopt;
		}

		thread.join();
		running = false;
		return std::move(result);
	}

	void GameExport::Run(const ExportSettings& settings)
	{
		const Engine::Project& project = settings.Project;
		result.Warnings = settings.Warnings;
		const auto assetsFolder = project.GetAssetsFolder();
		std::error_code code;

		if (settings.Folder.empty() || !settings.Folder.is_absolute())
		{
			throw Problem("Choose a folder for the game.");
		}

		const auto inside = settings.Folder.lexically_normal().lexically_relative(project.GetFolder());

		if (!inside.empty() && *inside.begin() != ".." && (*inside.begin() == "Assets" || *inside.begin() == "Scenes" || *inside.begin() == "Source" || *inside.begin() == "."))
		{
			throw Problem("The game cannot go into the project's own files. Choose a folder outside of them.");
		}

		if (project.StartupScene.empty() || !std::filesystem::is_regular_file(project.Resolve(project.StartupScene), code))
		{
			throw Problem("The project has no start scene. Project Settings sets it.");
		}

		// --- Scenes: everything in the Scenes folder, for game code goes to them by name.
		SetStep("Reading scenes", 0.0f);
		std::vector<std::filesystem::path> scenes;

		for (std::filesystem::recursive_directory_iterator it(project.GetScenesFolder(), code), end; !code && it != end; it.increment(code))
		{
			if (it->is_regular_file() && PathToUtf8(it->path().extension()) == Engine::SceneExtension)
			{
				scenes.push_back(it->path());
			}
		}

		const auto start = project.Resolve(project.StartupScene);

		if (std::none_of(scenes.begin(), scenes.end(), [&](const auto& scene) { return project.MakeRelative(scene) == project.StartupScene; }))
		{
			scenes.push_back(start);
		}

		std::sort(scenes.begin(), scenes.end());
		Swim::IO::PackWriter pack;
		std::set<std::string> assets;
		std::set<std::string> pictures; // Of them, those that interfaces show.
		std::set<std::string> unknown;
		PrefabLibrary prefabs(assetsFolder);
		Json game = Json::MakeObject();
		game["Name"] = project.Name;
		game["Company"] = project.Company;
		game["Module"] = project.Module;
		game["StartupScene"] = project.StartupScene;
		game["StartupFilm"] = project.StartupFilm;
		game["OlderSettings"] = Json::MakeObject();
		game["OlderSettings"]["Folder"] = project.OlderSettingsFolder;
		game["OlderSettings"]["Variables"] = Json::MakeArray();

		for (const std::string& prefix : project.OlderSettingsVariables)
		{
			game["OlderSettings"]["Variables"].Push(prefix);
		}

		game["Scenes"] = Json::MakeArray();

		for (const auto& file : scenes)
		{
			const std::string path = project.MakeRelative(file);
			SetStep("Reading " + path, 0.02f);
			std::string error;
			auto document = Engine::LoadSceneFile(file, &error);

			if (!document)
			{
				throw Problem(path + " cannot be read: " + error);
			}

			prefabs.Refresh(*document);
			// Only what runs. The editor's own links are left behind, and what is switched off
			// cannot be switched on again by a game, for it is never made.
			Engine::SceneDocument baked;
			baked.Name = document->Name;
			baked.CellSize = document->CellSize;
			baked.Settings = document->Settings;
			std::set<std::uint64_t> stays;
			glm::vec3 focus{ 0.0f };
			bool camera = false;

			for (const auto& record : document->GetEntities())
			{
				if (!document->IsEnabled(record.Id))
				{
					continue;
				}

				Engine::EntityRecord copy = record;
				std::erase_if(copy.Components, [](const Engine::ComponentRecord& component) { return component.Type == PrefabLinkType; });

				for (const auto& component : copy.Components)
				{
					const auto type = settings.Types.find(component.Type);
					const Engine::Value* body = component.Type == "Rigidbody" ? Engine::FindField(component.Fields, "Type") : nullptr;

					if (type == settings.Types.end())
					{
						unknown.insert(component.Type);
					}

					// What moves or runs code must not vanish with the ground it stood on.
					if (component.Type == "Camera" || (type != settings.Types.end() && type->second) || (body && body->AsString() != "Static"))
					{
						std::uint64_t root = record.Id;

						while (const auto* parent = document->Find(root))
						{
							if (parent->Parent == 0)
							{
								break;
							}

							root = parent->Parent;
						}

						stays.insert(root);
					}

					if (component.Type == "Camera" && !camera)
					{
						camera = true;
						focus = glm::vec3(GetWorldMatrix(*document, record.Id)[3]);
					}
				}

				baked.Insert(std::move(copy));
			}

			baked.SetNextId(document->GetNextId());

			if (baked.CellSize > 0.0f)
			{
				for (const std::uint64_t id : stays)
				{
					auto& tags = baked.Find(id)->Tags;

					if (std::find(tags.begin(), tags.end(), "Always Loaded") == tags.end())
					{
						tags.push_back("Always Loaded");
					}
				}
			}

			// A scene that is code brings its own camera.
			const Engine::ComponentRecord* code = document->Settings.Find("Game Scene");
			const Engine::Value* codeName = code ? Engine::FindField(code->Fields, "Scene") : nullptr;

			if (!camera && path == project.StartupScene && !(codeName && !codeName->AsString().empty()))
			{
				result.Warnings.push_back(path + " has no camera. Unless game code sets one, the game shows nothing useful.");
			}

			CollectAssetPaths(baked, assets);
			CollectPictures(baked, pictures);
			pack.Add(path, Engine::WriteSceneFile(baked));
			Json scene = Json::MakeObject();
			scene["Path"] = path;
			scene["Focus"] = Json::MakeArray();
			scene["Focus"].Push(focus.x);
			scene["Focus"].Push(focus.y);
			scene["Focus"].Push(focus.z);
			game["Scenes"].Push(std::move(scene));
			++result.Scenes;
		}

		for (const std::string& type : unknown)
		{
			result.Warnings.push_back("A scene uses " + type + ", which neither the engine nor the game code has. It will do nothing.");
		}

		pack.Add("Game.json", Bytes(game.Dump(1)));

		// --- Assets: what the scenes name, and what the project always wants.
		const auto resolve = [&](const std::string& path) -> std::filesystem::path
		{
			const auto relative = PathFromUtf8(path).lexically_normal();
			return relative.is_absolute() || relative.has_root_name() || relative.empty() || *relative.begin() == ".." ? std::filesystem::path() : assetsFolder / relative;
		};

		// Interfaces that the game's code opens by name: nothing in the scenes says which.
		for (std::filesystem::recursive_directory_iterator it(assetsFolder, code), end; !code && it != end; it.increment(code))
		{
			const auto prefab = it->path().extension() == PathFromUtf8(Engine::PrefabExtension) ? Engine::LoadSceneFile(it->path()) : std::nullopt;

			if (prefab && std::any_of(prefab->GetEntities().begin(), prefab->GetEntities().end(), [](const auto& record) { return record.Find("UI Element") != nullptr; }))
			{
				assets.insert(project.MakeRelative(it->path()).substr(7));
				CollectAssetPaths(*prefab, assets);
				CollectPictures(*prefab, pictures);
			}

			if (it->path().extension() == PathFromUtf8(Engine::DataExtension)) // Code asks for these by name or folder too.
			{
				assets.insert(project.MakeRelative(it->path()).substr(7));
			}
		}

		for (const std::string& path : project.AlwaysExport)
		{
			const auto file = resolve(path);

			if (std::filesystem::is_regular_file(file, code))
			{
				assets.insert(path);
				continue;
			}

			if (file.empty() || !std::filesystem::is_directory(file, code))
			{
				result.Warnings.push_back("Assets/" + path + " is on the list of what is always exported and does not exist.");
				continue;
			}

			for (std::filesystem::recursive_directory_iterator it(file, code), end; !code && it != end; it.increment(code))
			{
				if (it->is_regular_file())
				{
					assets.insert(project.MakeRelative(it->path()).substr(7));
				}
			}
		}

		std::vector<std::string> order(assets.begin(), assets.end());

		// What an asset names goes along with it.
		const auto follow = [&](const std::set<std::string>& paths)
		{
			for (const std::string& path : paths)
			{
				if (assets.insert(path).second)
				{
					order.push_back(path);
				}
			}
		};
		std::set<std::pair<std::string, CookUse>> cooked;
		std::set<std::string> used;
		const auto cooker = project.GetPrivateFolder() / "Cooked";
		std::size_t at = 0;
		std::vector<std::string> others;
		const auto cook = [&](const std::string& path, CookUse use)
		{
			if (!cooked.emplace(path, use).second)
			{
				return;
			}

			used.insert(path);
			const auto files = Engine::CookAsset(assetsFolder, cooker, path, use);

			if (!files.Error.empty())
			{
				throw Problem("An asset cannot be used: " + files.Error + ". Repair the file, or take it out of the scenes.");
			}

			pack.Add(Engine::GetCookedName(path, use), Engine::JoinCooked(files));

			if (use == CookUse::Model)
			{
				for (std::string& material : Engine::GetModelMaterialFiles(files.Files))
				{
					if (assets.insert(material).second)
					{
						order.push_back(std::move(material));
					}
				}
			}
		};

		for (std::size_t next = 0; next < order.size(); ++next)
		{
			const std::string path = order[next]; // The list grows by what models are made of.
			SetStep("Assets/" + path, 0.05f + 0.55f * static_cast<float>(at++) / static_cast<float>(assets.size()));
			const auto file = resolve(path);
			const std::string extension = Lower(PathToUtf8(PathFromUtf8(path).extension()));

			if (file.empty() || !std::filesystem::is_regular_file(file, code))
			{
				result.Warnings.push_back("Assets/" + path + " is used by a scene, model or data asset and does not exist.");
				continue;
			}

			used.insert(path);

			if (extension == ".glb" || extension == ".gltf")
			{
				cook(path, CookUse::Model);
				continue;
			}

			if (pictures.contains(path))
			{
				cook(path, CookUse::Color);
				continue;
			}

			if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".webp")
			{
				others.push_back(path);
				continue;
			}

			const auto bytes = ReadOrFail(file, "Assets/" + path);

			if (extension == Engine::MaterialExtension)
			{
				std::string error;
				const auto fields = Engine::ParseFields(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &error);

				if (!fields)
				{
					throw Problem("Assets/" + path + " cannot be read: " + error);
				}

				const Engine::Value* surface = Engine::FindField(*fields, "Surface");
				const bool cutOut = surface && surface->AsString() == "Cut Out";

				for (const auto& field : *fields)
				{
					if (const auto use = cutOut && field.Name == "BaseColorTexture" ? CookUse::CutOut : GetTextureUse(field.Name); use && !field.Item.AsString().empty())
					{
						if (std::filesystem::is_regular_file(resolve(field.Item.AsString()), code))
						{
							cook(field.Item.AsString(), *use);
						}
						else
						{
							result.Warnings.push_back("Assets/" + field.Item.AsString() + " is used by " + path + " and does not exist.");
						}
					}
				}
			}

			if (extension == Engine::PrefabExtension)
			{
				if (const auto prefab = Engine::LoadSceneFile(file))
				{
					std::set<std::string> named;
					CollectAssetPaths(*prefab, named);
					CollectPictures(*prefab, pictures);
					follow(named);
				}
			}

			if (extension == Engine::DataExtension)
			{
				std::string error;
				const auto fields = Engine::ReadFields(bytes, &error);

				if (!fields)
				{
					throw Problem("Assets/" + path + " cannot be read: " + error);
				}

				std::set<std::string> named;
				CollectAssetPaths(*fields, named);
				follow(named);
				pack.Add("Assets/" + path, Engine::WriteFields(*fields));
				continue;
			}

			if (extension == Swim::Animation::ChannelClipExtension)
			{
				std::string error;
				const auto clip = Swim::Animation::ReadChannelClip(bytes, &error);

				if (!clip)
				{
					throw Problem("Assets/" + path + " cannot be read: " + error);
				}

				pack.Add("Assets/" + path, Swim::Animation::CookChannelClip(*clip));
				continue;
			}

			pack.Add("Assets/" + path, bytes);
		}

		// Pictures no material or interface shows: a sky, or one that code asks for by name.
		for (const std::string& path : others)
		{
			if (std::none_of(cooked.begin(), cooked.end(), [&path](const auto& made) { return made.first == path; }))
			{
				cook(path, IsSkyPicture(ReadOrFail(resolve(path), "Assets/" + path)) ? CookUse::Sky : CookUse::Color);
			}
		}

		for (const auto& [path, bytes] : settings.AddedAssets)
		{
			if (!IsPathInExport(path) || used.contains(path))
			{
				throw Problem("A plugin adds Assets/" + path + (used.contains(path) ? ", which the game has already." : ", which is no path in it."));
			}

			used.insert(path);
			pack.Add("Assets/" + path, bytes);
		}

		result.Assets = used.size();

		for (std::filesystem::recursive_directory_iterator it(assetsFolder, code), end; !code && it != end; it.increment(code))
		{
			const std::string path = it->is_regular_file() ? project.MakeRelative(it->path()).substr(7) : std::string();

			if (!path.empty() && !used.contains(path) && !path.ends_with(Engine::PrefabExtension))
			{
				result.Unused.push_back(path);
			}
		}

		Files files;
		const std::string program = project.Name + PathToUtf8(settings.Player.extension());
		SetStep("Packing the game", 0.62f);

		// The game's own shaders, by the names that its build lists.
		if (const auto list = settings.GameShaders.empty() ? std::nullopt : Swim::Platform::ReadWholeTextFile(settings.GameShaders / "Shaders.txt"))
		{
			for (std::size_t at = 0; at < list->size();)
			{
				const std::size_t end = std::min(list->find('\n', at), list->size());
				const std::string name = list->substr(at, std::min(list->find('\t', at), end) - at);
				at = end + 1;

				for (const char* extension : { ".spv", ".reflection.json", ".dxil", ".dxil.reflection.json" })
				{
					const auto file = settings.GameShaders / "Shaders" / PathFromUtf8(name + extension);

					if (!name.empty() && std::filesystem::is_regular_file(file, code)) // DXIL only where the build has it.
					{
						pack.Add("Shaders/Runtime/" + name + extension, ReadOrFail(file, "A shader"));
					}
				}
			}
		}

		files["Game.swpk"] = pack.Build();
		files[program] = ReadOrFail(settings.Player, "The player program");

		// --- The engine's own files. Its shaders are packed once and kept for the next export.
		std::string state = "shaders 1";
		std::vector<std::filesystem::path> shaders;

		for (std::filesystem::directory_iterator it(settings.Shaders, code), end; !code && it != end; it.increment(code))
		{
			if (it->is_regular_file())
			{
				shaders.push_back(it->path());
			}
		}

		if (shaders.empty())
		{
			throw Problem("The engine's shaders are missing (" + PathToUtf8(settings.Shaders) + "). Build the engine again.");
		}

		std::sort(shaders.begin(), shaders.end());

		for (const auto& shader : shaders)
		{
			state += "\n" + PathToUtf8(shader.filename()) + " " + std::to_string(std::filesystem::file_size(shader, code)) + " " +
				std::to_string(std::filesystem::last_write_time(shader, code).time_since_epoch().count());
		}

		const auto kept = project.GetPrivateFolder() / "Cooked" / "Engine.swpk";
		const auto keptState = Swim::Platform::ReadWholeTextFile(project.GetPrivateFolder() / "Cooked" / "Engine.txt");
		std::optional<std::vector<std::byte>> engine;

		if (keptState && *keptState == state)
		{
			engine = Swim::Platform::ReadWholeFile(kept);
		}

		if (!engine)
		{
			Swim::IO::PackWriter writer;
			std::size_t count = 0;

			for (const auto& shader : shaders)
			{
				SetStep("Packing the engine's shaders", 0.64f + 0.24f * static_cast<float>(count++) / static_cast<float>(shaders.size()));
				writer.Add("Shaders/Runtime/" + PathToUtf8(shader.filename()), ReadOrFail(shader, "A shader"));
			}

			engine = writer.Build();
			std::filesystem::create_directories(kept.parent_path(), code);

			if (Swim::Platform::WriteFileAtomic(kept, *engine))
			{
				Swim::Platform::WriteFileAtomic(project.GetPrivateFolder() / "Cooked" / "Engine.txt", state);
			}
		}

		files["Engine.swpk"] = std::move(*engine);

		for (std::filesystem::directory_iterator it(settings.Fonts, code), end; !code && it != end; it.increment(code))
		{
			if (it->is_regular_file())
			{
				files["Assets/Fonts/" + PathToUtf8(it->path().filename())] = ReadOrFail(it->path(), "A font");
			}
		}

		for (const std::string& wanted : project.EngineAssets)
		{
			const auto folder = settings.EngineAssets / PathFromUtf8(wanted);

			if (settings.EngineAssets.empty() || !IsPathInExport(wanted) || !std::filesystem::exists(folder, code))
			{
				result.Warnings.push_back("The engine has no Assets/" + wanted + ", which the project asks for.");
				continue;
			}

			if (std::filesystem::is_regular_file(folder, code))
			{
				files["Assets/" + wanted] = ReadOrFail(folder, "An engine file");
				continue;
			}

			for (std::filesystem::recursive_directory_iterator it(folder, code), end; !code && it != end; it.increment(code))
			{
				if (it->is_regular_file())
				{
					files["Assets/" + PathToUtf8(it->path().lexically_relative(settings.EngineAssets))] = ReadOrFail(it->path(), "An engine file");
				}
			}
		}

		if (!project.StartupFilm.empty())
		{
			// It plays before the pack is asked for anything: a file beside the program.
			const auto own = assetsFolder / PathFromUtf8(project.StartupFilm);
			const auto film = std::filesystem::is_regular_file(own, code) ? own : settings.EngineAssets / PathFromUtf8(project.StartupFilm);

			if (IsPathInExport(project.StartupFilm) && std::filesystem::is_regular_file(film, code))
			{
				files["Assets/" + project.StartupFilm] = ReadOrFail(film, "The startup film");
			}
			else
			{
				result.Warnings.push_back("There is no startup film Assets/" + project.StartupFilm + ", neither in the project nor in the engine.");
			}
		}

		if (project.ExportUpscaling)
		{
			if (settings.Upscaling.empty() || !std::filesystem::is_directory(settings.Upscaling, code))
			{
				result.Warnings.push_back("This editor has no files of DLSS, which the project asks for.");
			}

			for (std::filesystem::recursive_directory_iterator it(settings.Upscaling, code), end; !code && it != end; it.increment(code))
			{
				if (it->is_regular_file())
				{
					files["Streamline/" + PathToUtf8(it->path().lexically_relative(settings.Upscaling))] = ReadOrFail(it->path(), "A file of DLSS");
				}
			}
		}

		for (const auto& [path, bytes] : settings.AddedFiles)
		{
			if (!IsPathInExport(path) || !files.emplace(path, bytes).second)
			{
				throw Problem("A plugin adds the file " + path + ", which the export has already or cannot have.");
			}
		}

		for (const auto& [path, bytes] : files)
		{
			result.Bytes += bytes.size();
		}

		WriteExport(settings.Folder, files,
			[this](float value)
			{
				SetStep("Writing", 0.88f + 0.11f * value);
			});
		result.Program = settings.Folder / PathFromUtf8(program);
	}

} // namespace SwimEditor
