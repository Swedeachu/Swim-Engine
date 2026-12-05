#include "Engine/Systems/Replay/Runtime/ReplayAssetCache.h"

#include "Engine/Systems/Renderer/GpuScene/GpuInstanceRecord.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Replay/Runtime/SceneReplaySource.h"
#include "Engine/Logging/Log.h"
#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>

namespace Engine
{

	using namespace Swim::Replay;
	using Swim::Tooling::Json;

	namespace
	{

		constexpr std::uint32_t NoMaterial = Swim::Render::GpuInstanceRecord::InvalidIndex;

		std::string CacheKey(const AssetRecord& record)
		{
			char hash[24];
			std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(record.Hash));
			return std::string(ToString(record.Kind)) + "|" + hash + "|" + record.Key;
		}

		std::string HashName(const char* prefix, std::uint64_t hash)
		{
			char text[24];
			std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
			return std::string(prefix) + text;
		}

		std::uint64_t Mix(std::uint64_t hash, std::uint64_t value)
		{
			return (hash ^ (value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2))) * 1099511628211ull;
		}

		std::uint64_t HashText(std::string_view text)
		{
			std::uint64_t hash = 14695981039346656037ull;

			for (const char c : text)
			{
				hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
			}

			return hash;
		}

		const char* const TextureFields[] = { "baseColorTexture", "metallicRoughnessTexture", "normalTexture", "emissiveTexture",
			"occlusionTexture" };

		// Stored bytes decoding on the worker (or inline when the main thread needs it first).
		struct DecodeJob
		{
			enum : int
			{
				Queued,
				Running,
				Done
			};

			std::atomic<int> Status = Queued;
			AssetKind Kind = AssetKind::Other;
			std::vector<std::uint8_t> Bytes;
			// A store file to read first (on the decode thread: opening and reading a file can
			// take milliseconds, which the frame never waits for).
			std::filesystem::path File;
			std::uint64_t Offset = 0; // With File: the byte range (Size 0: the whole file).
			std::uint64_t Size = 0;
			bool Ok = false;
			ProceduralMeshes::MeshData Mesh;
			ReplayAssets::TextureData Texture;
			Swim::Render::ParticleEmitterDesc Emitter;

			void Run()
			{
				if (!File.empty())
				{
					std::ifstream in(File, std::ios::binary);

					if (Size > 0)
					{
						Bytes.resize(static_cast<std::size_t>(Size));
						in.seekg(static_cast<std::streamoff>(Offset));
						in.read(reinterpret_cast<char*>(Bytes.data()), static_cast<std::streamsize>(Size));

						if (!in)
						{
							Bytes.clear();
						}
					}
					else
					{
						Bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
					}
				}

				Ok = Kind == AssetKind::Mesh	? ReplayAssets::DecodeMesh(Bytes, Mesh)
					: Kind == AssetKind::Effect ? ReplayAssets::DecodeEmitter(Bytes, Emitter)
												: ReplayAssets::DecodeTexture(Bytes, Texture);
				Bytes.clear();
				Bytes.shrink_to_fit();
			}
		};

	} // namespace

	struct ReplayAssetCache::State
	{
		struct Entry
		{
			AssetRecord Record; // Without its bytes.
			bool Ready = false;
			std::shared_ptr<DecodeJob> Job;
			MeshLibrary::MeshHandle Mesh;
			MeshLibrary::TextureHandle Texture;
			std::uint32_t Material = NoMaterial;
			std::optional<Swim::Render::ParticleEmitterDesc> Emitter;
			// A material waiting for its textures: the description and (field, texture entry).
			std::optional<MaterialDesc> PendingMaterial;
			std::vector<std::pair<int, std::string>> TextureDeps;
			// The entries a material samples, kept after it is created: whoever holds or uses
			// the material holds and uses them too, and Trim never releases them under it.
			std::vector<std::string> Uses;
			// A material made here: what it was made from, so a texture that resolves later
			// patches it (TextureDeps stay with it as (field, texture entry)).
			std::optional<MaterialDesc> Made;
			// Materials: what the recording's texture ids point at (see MaterialSignature).
			std::uint64_t Signature = 0;
			std::set<std::uintptr_t> Holders;
			std::uint64_t LastUsed = 0;
			// Names and the material this entry owns a share of (see Owned*).
			std::string RegisteredMesh;
			std::string RegisteredTexture;
			bool CreatedMaterial = false;
			std::uint64_t RequestedAt = 0; // Updates when it was added.
			bool ReportedStuck = false;
		};

		ReplayAssetCacheDesc Desc;
		std::unordered_map<std::string, Entry> Entries;
		// What this cache registered or created, by how many entries use it: two entries can
		// resolve to one name (the same bytes under another key), and releasing either must
		// not take it from the other.
		std::unordered_map<std::string, std::uint32_t> OwnedMeshes;
		std::unordered_map<std::string, std::uint32_t> OwnedTextures;
		std::unordered_map<std::uint32_t, std::uint32_t> OwnedMaterials;
		// Texture entries that resolved to nothing by their key (the content is not loaded yet):
		// retried every Update, and the materials sampling them are patched when they appear.
		std::vector<std::string> Unresolved;

		// A material record names its textures by the recording's asset ids, so the same bytes
		// in two recordings can sample different textures. Its signature (the textures behind
		// those ids) joins its key and name; remembered per player and asset, checked cheaply.
		struct SignatureMemo
		{
			std::uint64_t RecordHash = 0;
			std::vector<std::pair<AssetId, std::uint64_t>> Textures; // Asset id, its record's hash.
			std::uint64_t Signature = 0;
		};

		std::map<std::pair<const ReplayPlayer*, AssetId>, SignatureMemo> Signatures;

		// The material bytes MaterialSignature just read, for BeginMaterial in the same lookup.
		struct
		{
			const ReplayPlayer* Player = nullptr;
			AssetId Id{};
			std::vector<std::uint8_t> Bytes;
		} LastMaterial;
		std::vector<std::string> Pending; // Keys not ready yet, oldest first.
		std::uint64_t Updates = 0;
		std::uint64_t Generation = 0;
		ReplayAssetCacheStats Stats;

		std::mutex Mutex;
		std::condition_variable Wake;
		std::condition_variable Finished;
		std::deque<std::shared_ptr<DecodeJob>> Queue;
		std::vector<std::thread> Workers; // Started with the first job.
		bool Stopping = false;

		~State()
		{
			{
				std::lock_guard lock(Mutex);
				Stopping = true;
				Queue.clear();
			}

			Wake.notify_all();

			for (std::thread& worker : Workers)
			{
				if (worker.joinable())
				{
					worker.join();
				}
			}
		}

		// urgent: a presenter is waiting to draw it, so it goes ahead of warmed assets.
		void Enqueue(const std::shared_ptr<DecodeJob>& job, bool urgent)
		{
			{
				std::lock_guard lock(Mutex);
				urgent ? Queue.push_front(job) : Queue.push_back(job);

				if (Workers.empty())
				{
					// Decoding is independent per asset: a few workers, leaving cores for the frame.
					const unsigned cores = std::max(std::thread::hardware_concurrency(), 2u);
					const unsigned count = std::clamp(cores / 2, 1u, 4u);

					for (unsigned i = 0; i < count; ++i)
					{
						Workers.emplace_back(
							[this]
							{
								WorkerLoop();
							});
					}
				}
			}

			Wake.notify_one();
		}

		void WorkerLoop()
		{
			for (;;)
			{
				std::shared_ptr<DecodeJob> job;

				{
					std::unique_lock lock(Mutex);
					Wake.wait(lock,
						[&]
						{
							return Stopping || !Queue.empty();
						});

					if (Stopping)
					{
						return;
					}

					job = std::move(Queue.front());
					Queue.pop_front();
				}

				int expected = DecodeJob::Queued;

				if (job->Status.compare_exchange_strong(expected, DecodeJob::Running))
				{
					job->Run();

					{
						std::lock_guard lock(Mutex);
						job->Status = DecodeJob::Done;
					}

					Finished.notify_all();
				}
			}
		}

		// Decodes now (on this thread) unless the worker already has it, then waits for it.
		void Wait(DecodeJob& job)
		{
			int expected = DecodeJob::Queued;

			if (job.Status.compare_exchange_strong(expected, DecodeJob::Running))
			{
				job.Run();
				job.Status = DecodeJob::Done;
				return;
			}

			std::unique_lock lock(Mutex);
			Finished.wait(lock,
				[&]
				{
					return job.Status == DecodeJob::Done;
				});
		}

		Entry& Touch(const std::string& key, const AssetRecord& record, std::uintptr_t holder, bool& added)
		{
			auto [it, fresh] = Entries.try_emplace(key);
			added = fresh;
			Entry& e = it->second;

			if (fresh)
			{
				e.Record.Kind = record.Kind;
				e.Record.Key = record.Key;
				e.Record.Hash = record.Hash;
				e.Record.HasData = record.HasData;
			}

			Use(e, holder);
			return e;
		}

		void Use(Entry& e, std::uintptr_t holder)
		{
			e.LastUsed = Updates;

			if (holder != 0)
			{
				e.Holders.insert(holder);
			}

			for (const std::string& key : e.Uses)
			{
				if (const auto it = Entries.find(key); it != Entries.end())
				{
					Use(it->second, holder);
				}
			}
		}

		// A share of a name found in the library: owned when this cache registered it.
		static void Share(std::unordered_map<std::string, std::uint32_t>& owned, const std::string& name, std::string& field)
		{
			if (field.empty())
			{
				if (const auto it = owned.find(name); it != owned.end())
				{
					++it->second;
					field = name;
				}
			}
		}

		// Drops a share; true when it was the last (release the asset then).
		template <typename K> static bool Unshare(std::unordered_map<K, std::uint32_t>& owned, const K& name)
		{
			const auto it = owned.find(name);

			if (it == owned.end() || --it->second > 0)
			{
				return false;
			}

			owned.erase(it);
			return true;
		}

		void MarkReady(Entry& e)
		{
			e.Ready = true;
			e.Job.reset();
			++Generation;
		}

		bool BytesFirst(const Entry& e) const { return Desc.StoredBytesFirst && e.Record.HasData; }

		// Meshes ------------------------------------------------------------------------------

		// Asynchronous caches read the bytes on the decode threads, each with a stream of its own
		// (the store's file, or the asset's range in the recording file).
		void LoadJobBytes(DecodeJob& job, ReplayPlayer& player, AssetId id)
		{
			if (Desc.Async)
			{
				if (auto at = player.FindAssetData(id))
				{
					job.File = std::move(at->File);
					job.Offset = at->Offset;
					job.Size = at->Size;
					return;
				}
			}

			job.Bytes = player.LoadAssetData(id);
		}

		// A material's bytes, read once for both its signature and its creation.
		std::vector<std::uint8_t> MaterialBytes(ReplayPlayer& player, AssetId id)
		{
			if (LastMaterial.Player == &player && LastMaterial.Id == id)
			{
				return std::exchange(LastMaterial.Bytes, {});
			}

			return player.LoadAssetData(id);
		}

		void BeginMesh(Entry& e, ReplayPlayer& player, AssetId id)
		{
			if (Desc.ResolveMesh && !BytesFirst(e))
			{
				e.Mesh = Desc.ResolveMesh(e.Record);
			}

			if (!e.Mesh.IsValid() && e.Record.HasData)
			{
				const std::string name = HashName("Replay/mesh/", e.Record.Hash);
				e.Mesh = Desc.Render.Meshes->Find(name);
				Share(OwnedMeshes, name, e.RegisteredMesh);

				if (!e.Mesh.IsValid())
				{
					auto job = std::make_shared<DecodeJob>();
					job->Kind = AssetKind::Mesh;
					LoadJobBytes(*job, player, id);
					e.Job = job;
					return;
				}
			}

			FinishMesh(e);
		}

		// After the bytes (if any) were tried: the remaining fallbacks.
		void FinishMesh(Entry& e)
		{
			if (e.Job && e.Job->Ok && !e.Mesh.IsValid())
			{
				const std::string name = HashName("Replay/mesh/", e.Record.Hash);
				e.Mesh = Desc.Render.Meshes->Find(name);
				Share(OwnedMeshes, name, e.RegisteredMesh);

				if (!e.Mesh.IsValid())
				{
					e.Mesh = Desc.Render.Meshes->Register(name, e.Job->Mesh);
					e.RegisteredMesh = name;
					++OwnedMeshes[name];
					++Stats.Registered;
				}
			}

			if (!e.Mesh.IsValid() && Desc.ResolveMesh && BytesFirst(e))
			{
				e.Mesh = Desc.ResolveMesh(e.Record);
			}

			if (!e.Mesh.IsValid() && !e.Record.Key.empty())
			{
				e.Mesh = Desc.Render.Meshes->Find(e.Record.Key);

				if (!e.Mesh.IsValid() && !e.Record.Key.starts_with("Procedural/"))
				{
					e.Mesh = Desc.Render.Meshes->Load(e.Record.Key);
				}
			}

			MarkReady(e);
		}

		// Textures ----------------------------------------------------------------------------

		void BeginTexture(Entry& e, ReplayPlayer& player, AssetId id)
		{
			if (e.Record.HasData)
			{
				const std::string name = HashName("Replay/texture/", e.Record.Hash);
				e.Texture = Desc.Render.Meshes->FindTexture(name);
				Share(OwnedTextures, name, e.RegisteredTexture);

				if (!e.Texture.IsValid())
				{
					auto job = std::make_shared<DecodeJob>();
					job->Kind = AssetKind::Texture;
					LoadJobBytes(*job, player, id);
					e.Job = job;
					return;
				}
			}

			FinishTexture(e);
		}

		void FinishTexture(Entry& e)
		{
			if (e.Job && e.Job->Ok && !e.Texture.IsValid())
			{
				const std::string name = HashName("Replay/texture/", e.Record.Hash);
				e.Texture = Desc.Render.Meshes->FindTexture(name);
				Share(OwnedTextures, name, e.RegisteredTexture);

				if (!e.Texture.IsValid())
				{
					const ReplayAssets::TextureData& data = e.Job->Texture;
					e.Texture = Desc.Render.Meshes->RegisterTexture(name, data.Width, data.Height, data.Rgba8, data.Srgb, data.Mips);
					e.RegisteredTexture = name;
					++OwnedTextures[name];
					++Stats.Registered;
				}
			}

			if (!e.Texture.IsValid() && !e.Record.Key.empty())
			{
				e.Texture = Desc.Render.Meshes->FindTexture(e.Record.Key);

				if (!e.Texture.IsValid())
				{
					Unresolved.push_back(CacheKey(e.Record));
					++Stats.UnresolvedTextures;

					if (Logging::GetDebugLevel() >= 2)
					{
						Logging::Write(Logging::Level::Debug, "[ReplayAssetCache] texture not found yet: " + e.Record.Key);
					}
				}
			}

			MarkReady(e);
		}

		// Unresolved textures that appeared in the library since: patch the materials made here
		// that sample them. Returns how many resolved.
		std::size_t RetryUnresolved()
		{
			std::size_t resolved = 0;

			for (std::size_t i = 0; i < Unresolved.size();)
			{
				const auto it = Entries.find(Unresolved[i]);
				MeshLibrary::TextureHandle found;

				if (it != Entries.end())
				{
					found = Desc.Render.Meshes->FindTexture(it->second.Record.Key);

					if (!found.IsValid())
					{
						++i;
						continue;
					}

					it->second.Texture = found;
					PatchMaterials(it->first, found);
					++resolved;
				}

				Unresolved.erase(Unresolved.begin() + static_cast<std::ptrdiff_t>(i));
			}

			if (resolved > 0)
			{
				++Generation;
			}

			return resolved;
		}

		void PatchMaterials(const std::string& textureKey, MeshLibrary::TextureHandle texture)
		{
			for (auto& [key, e] : Entries)
			{
				if (!e.Made || !e.CreatedMaterial)
				{
					continue;
				}

				bool changed = false;

				for (const auto& [field, dep] : e.TextureDeps)
				{
					if (dep == textureKey)
					{
						*Field(*e.Made, field) = texture;
						changed = true;
					}
				}

				if (changed && Desc.Render.Materials->Update(e.Material, *e.Made))
				{
					++Stats.PatchedMaterials;
				}
			}
		}

		// Materials ---------------------------------------------------------------------------

		static MeshLibrary::TextureHandle* Field(MaterialDesc& desc, int field)
		{
			switch (field)
			{
			case 0:
				return &desc.BaseColorTexture;
			case 1:
				return &desc.MetallicRoughnessTexture;
			case 2:
				return &desc.NormalTexture;
			case 3:
				return &desc.EmissiveTexture;
			default:
				return &desc.OcclusionTexture;
			}
		}

		void BeginMaterial(Entry& e, ReplayPlayer& player, AssetId id, bool wait, std::uintptr_t holder)
		{
			if (Desc.ResolveMaterial && !BytesFirst(e))
			{
				e.Material = Desc.ResolveMaterial(e.Record);
			}

			if (e.Material == NoMaterial && e.Record.HasData)
			{
				const std::string name = HashName("Replay/material/", Mix(e.Record.Hash, e.Signature));
				const std::uint32_t existing = Desc.Render.Materials->FindByName(name);

				if (existing != 0)
				{
					e.Material = existing;
					ShareMaterial(e);
				}
				else
				{
					const auto bytes = MaterialBytes(player, id);
					const auto parsed = Json::TryParse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));

					if (parsed && parsed->IsObject())
					{
						const Json& j = *parsed;
						MaterialDesc desc;
						// Its own name: a live material of the recorded name may differ.
						desc.Name = name;

						for (std::size_t i = 0; i < 4 && i < j["baseColor"].Size(); ++i)
						{
							desc.BaseColor[i] = j["baseColor"][i].AsFloat(desc.BaseColor[i]);
						}

						for (std::size_t i = 0; i < 3 && i < j["emissive"].Size(); ++i)
						{
							desc.Emissive[i] = j["emissive"][i].AsFloat(desc.Emissive[i]);
						}

						desc.Metallic = j["metallic"].AsFloat(desc.Metallic);
						desc.Roughness = j["roughness"].AsFloat(desc.Roughness);
						desc.Blend = static_cast<MaterialBlend>(j["blend"].AsInt(static_cast<int>(desc.Blend)));
						desc.AlphaCutoff = j["alphaCutoff"].AsFloat(desc.AlphaCutoff);
						desc.DoubleSided = j["doubleSided"].AsBool(desc.DoubleSided);
						desc.PointSampled = j["pointSampled"].AsBool(desc.PointSampled);
						desc.OcclusionStrength = j["occlusionStrength"].AsFloat(desc.OcclusionStrength);
						desc.NormalScale = j["normalScale"].AsFloat(desc.NormalScale);
						for (int f = 0; f < 5; ++f)
						{
							const Json* texture = j.Find(TextureFields[f]);
							const AssetRecord* record =
								texture && texture->IsNumber() ? player.GetAsset(static_cast<AssetId>(texture->AsInt())) : nullptr;

							if (record)
							{
								TextureFor(player, static_cast<AssetId>(texture->AsInt()), wait, holder);
								e.TextureDeps.push_back({ f, CacheKey(*record) });
								e.Uses.push_back(CacheKey(*record));
							}
						}

						e.PendingMaterial = std::move(desc);
						return;
					}
				}
			}

			FinishMaterial(e);
		}

		void ShareMaterial(Entry& e)
		{
			if (!e.CreatedMaterial)
			{
				if (const auto it = OwnedMaterials.find(e.Material); it != OwnedMaterials.end())
				{
					++it->second;
					e.CreatedMaterial = true;
				}
			}
		}

		// The texture fields of a pending material whose entries have no texture (empty: none).
		std::string UnresolvedFields(const Entry& e) const
		{
			std::string missing;

			for (const auto& [field, key] : e.TextureDeps)
			{
				const auto it = Entries.find(key);

				if (it == Entries.end() || !it->second.Texture.IsValid())
				{
					missing += (missing.empty() ? "" : ", ") + std::string(TextureFields[field]) + " (" +
						(it == Entries.end() ? key : it->second.Record.Key) + ")";
				}
			}

			return missing;
		}

		// Mixes the hash (or, without bytes, the key) of every texture a material record names.
		std::uint64_t MaterialSignature(ReplayPlayer& player, AssetId id, const AssetRecord& record)
		{
			SignatureMemo& memo = Signatures[{ &player, id }];
			bool valid = memo.RecordHash == record.Hash && memo.RecordHash != 0;

			for (std::size_t i = 0; valid && i < memo.Textures.size(); ++i)
			{
				const AssetRecord* texture = player.GetAsset(memo.Textures[i].first);
				valid = texture && texture->Hash == memo.Textures[i].second;
			}

			if (valid)
			{
				return memo.Signature;
			}

			memo = {};
			memo.RecordHash = record.Hash;
			LastMaterial = { &player, id, player.LoadAssetData(id) };
			const auto& bytes = LastMaterial.Bytes;
			const auto parsed = Json::TryParse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));

			if (parsed && parsed->IsObject())
			{
				for (int f = 0; f < 5; ++f)
				{
					const Json* field = parsed->Find(TextureFields[f]);
					const AssetId textureId = field && field->IsNumber() ? static_cast<AssetId>(field->AsInt()) : AssetId{};
					const AssetRecord* texture = field && field->IsNumber() ? player.GetAsset(textureId) : nullptr;

					if (texture)
					{
						memo.Textures.push_back({ textureId, texture->Hash });
						memo.Signature =
							Mix(Mix(memo.Signature, static_cast<std::uint64_t>(f + 1)), texture->Hash ^ HashText(texture->Key));
					}
				}
			}

			return memo.Signature;
		}

		std::string KeyFor(ReplayPlayer& player, AssetId id, const AssetRecord& record, std::uint64_t* signature = nullptr)
		{
			std::string key = CacheKey(record);

			if (record.Kind == AssetKind::Material && record.HasData)
			{
				const std::uint64_t s = MaterialSignature(player, id, record);
				key += HashName("|", s);

				if (signature)
				{
					*signature = s;
				}
			}

			return key;
		}

		bool DepsReady(const Entry& e) const
		{
			for (const auto& [field, key] : e.TextureDeps)
			{
				const auto it = Entries.find(key);

				if (it != Entries.end() && !it->second.Ready)
				{
					return false;
				}
			}

			return true;
		}

		void FinishMaterial(Entry& e)
		{
			if (e.PendingMaterial && e.Material == NoMaterial)
			{
				for (const auto& [field, key] : e.TextureDeps)
				{
					if (const auto it = Entries.find(key); it != Entries.end())
					{
						*Field(*e.PendingMaterial, field) = it->second.Texture;
					}
				}

				const std::uint32_t existing = Desc.Render.Materials->FindByName(e.PendingMaterial->Name);
				e.Material = existing != 0 ? existing : Desc.Render.Materials->Create(*e.PendingMaterial);

				if (existing == 0)
				{
					++OwnedMaterials[e.Material];
					e.CreatedMaterial = true;
					++Stats.Registered;

					if (std::string missing = UnresolvedFields(e); !missing.empty())
					{
						++Stats.MaterialsWithUnresolvedTexture;

						if (Logging::GetDebugLevel() >= 2)
						{
							Logging::Write(Logging::Level::Debug,
								"[ReplayAssetCache] material " + e.PendingMaterial->Name + " made without " + missing +
									" (patched when it appears)");
						}
					}
				}
				else
				{
					ShareMaterial(e);
				}

				e.Made = std::move(e.PendingMaterial);
			}

			e.PendingMaterial.reset();

			if (e.Material == NoMaterial && Desc.ResolveMaterial && BytesFirst(e))
			{
				e.Material = Desc.ResolveMaterial(e.Record);
			}

			if (e.Material == NoMaterial && !e.Record.Key.empty())
			{
				std::string_view name = e.Record.Key;

				if (name.starts_with("material:"))
				{
					name.remove_prefix(9);
				}

				e.Material = Desc.Render.Materials->FindByName(name);
			}

			MarkReady(e);
		}

		void FinishEmitter(Entry& e)
		{
			if (e.Job && e.Job->Ok)
			{
				e.Emitter = e.Job->Emitter;
			}

			e.Job.reset();
			MarkReady(e);
		}

		// Shared lookup flow --------------------------------------------------------------------

		// Completes a pending entry if it can be (decoded, or its textures ready); wait forces it.
		bool TryFinish(Entry& e, bool wait)
		{
			if (e.Ready)
			{
				return true;
			}

			switch (e.Record.Kind)
			{
			case AssetKind::Mesh:
			case AssetKind::Texture:
				if (e.Job && e.Job->Status != DecodeJob::Done)
				{
					if (!wait)
					{
						return false;
					}

					Wait(*e.Job);
				}

				e.Record.Kind == AssetKind::Mesh ? FinishMesh(e) : FinishTexture(e);
				return true;
			case AssetKind::Effect:
				if (e.Job && e.Job->Status != DecodeJob::Done)
				{
					if (!wait)
					{
						return false;
					}

					Wait(*e.Job);
				}

				FinishEmitter(e);
				return true;
			case AssetKind::Material:
				if (!DepsReady(e))
				{
					if (!wait)
					{
						return false;
					}

					for (const auto& [field, key] : e.TextureDeps)
					{
						if (const auto it = Entries.find(key); it != Entries.end())
						{
							TryFinish(it->second, true);
						}
					}
				}

				FinishMaterial(e);
				return true;
			default:
				MarkReady(e);
				return true;
			}
		}

		Entry* Lookup(ReplayPlayer& player, AssetId id, AssetKind kind, bool wait, std::uintptr_t holder)
		{
			const AssetRecord* record = player.GetAsset(id);

			if (!record || !Desc.Render.Meshes || !Desc.Render.Materials)
			{
				return nullptr;
			}

			std::uint64_t signature = 0;
			const std::string key = KeyFor(player, id, *record, &signature);
			bool added = false;
			Entry& e = Touch(key, *record, holder, added);
			wait = wait || !Desc.Async;

			if (added)
			{
				e.Signature = signature;
				e.RequestedAt = Updates;

				switch (kind)
				{
				case AssetKind::Mesh:
					BeginMesh(e, player, id);
					break;
				case AssetKind::Texture:
					BeginTexture(e, player, id);
					break;
				default:
					BeginMaterial(e, player, id, wait, holder);

					// A material whose textures are already ready (a new set of parameters over
					// textures in use: a light or hurt variant) is made now, not a frame later.
					if (!e.Ready && e.Record.Kind == AssetKind::Material && DepsReady(e))
					{
						TryFinish(e, false);
						++Stats.MaterialsMadeAtOnce;
					}

					break;
				}

				if (!e.Ready)
				{
					if (e.Job && Desc.Async && !wait)
					{
						Enqueue(e.Job, holder != 0);
					}

					Pending.push_back(key);
					++Stats.Requested;
				}
			}
			else if (holder != 0 && !e.Ready && e.Job && e.Job->Status == DecodeJob::Queued)
			{
				// Warmed earlier and still queued, now needed for drawing: to the front.
				std::lock_guard lock(Mutex);

				if (const auto at = std::find(Queue.begin(), Queue.end(), e.Job); at != Queue.end() && at != Queue.begin())
				{
					Queue.erase(at);
					Queue.push_front(e.Job);
					++Stats.Promoted;
				}
			}

			LastMaterial = {};

			if (!e.Ready && wait)
			{
				++Stats.Waited;
				TryFinish(e, true);
			}

			return &e;
		}

		MeshLibrary::TextureHandle TextureFor(ReplayPlayer& player, AssetId id, bool wait, std::uintptr_t holder)
		{
			Entry* e = Lookup(player, id, AssetKind::Texture, wait, holder);
			return e && e->Ready ? e->Texture : MeshLibrary::TextureHandle{};
		}

		void ReleaseEntry(Entry& e)
		{
			if (Desc.Render.Meshes)
			{
				if (!e.RegisteredMesh.empty() && Unshare(OwnedMeshes, e.RegisteredMesh))
				{
					Desc.Render.Meshes->Unregister(e.RegisteredMesh);
				}

				if (!e.RegisteredTexture.empty() && Unshare(OwnedTextures, e.RegisteredTexture))
				{
					Desc.Render.Meshes->UnregisterTexture(e.RegisteredTexture);
				}
			}

			if (Desc.Render.Materials && e.CreatedMaterial && Unshare(OwnedMaterials, e.Material))
			{
				Desc.Render.Materials->Release(e.Material);
			}

			e.RegisteredMesh.clear();
			e.RegisteredTexture.clear();
			e.CreatedMaterial = false;
		}
	};

	ReplayAssetCache::ReplayAssetCache(ReplayAssetCacheDesc desc) : state(std::make_unique<State>())
	{
		state->Desc = std::move(desc);
	}

	ReplayAssetCache::~ReplayAssetCache()
	{
		Release();
	}

	const ReplayAssetCacheDesc& ReplayAssetCache::GetDesc() const
	{
		return state->Desc;
	}

	bool ReplayAssetCache::IsAsync() const
	{
		return state->Desc.Async;
	}

	MeshLibrary::MeshHandle ReplayAssetCache::Mesh(ReplayPlayer& player, AssetId id, bool wait, std::uintptr_t holder)
	{
		State::Entry* e = state->Lookup(player, id, AssetKind::Mesh, wait, holder);
		return e && e->Ready ? e->Mesh : MeshLibrary::MeshHandle{};
	}

	MeshLibrary::TextureHandle ReplayAssetCache::Texture(ReplayPlayer& player, AssetId id, bool wait, std::uintptr_t holder)
	{
		return state->TextureFor(player, id, wait, holder);
	}

	std::uint32_t ReplayAssetCache::Material(ReplayPlayer& player, AssetId id, bool wait, std::uintptr_t holder)
	{
		State::Entry* e = state->Lookup(player, id, AssetKind::Material, wait, holder);
		return e && e->Ready ? e->Material : NoMaterial;
	}

	const Swim::Render::ParticleEmitterDesc* ReplayAssetCache::Emitter(ReplayPlayer& player, AssetId id, std::uintptr_t holder)
	{
		const AssetRecord* record = player.GetAsset(id);

		if (!record)
		{
			return nullptr;
		}

		bool added = false;
		const std::string key = CacheKey(*record);
		State::Entry& e = state->Touch(key, *record, holder, added);

		if (added)
		{
			if (!record->HasData)
			{
				e.Ready = true;
			}
			else if (state->Desc.Async)
			{
				// Read and decoded on the decode thread; null until then (IsReady says when).
				auto job = std::make_shared<DecodeJob>();
				job->Kind = AssetKind::Effect;
				state->LoadJobBytes(*job, player, id);
				e.Job = job;
				state->Enqueue(job, holder != 0);
				state->Pending.push_back(key);
				++state->Stats.Requested;
			}
			else
			{
				Swim::Render::ParticleEmitterDesc desc;

				if (ReplayAssets::DecodeEmitter(player.LoadAssetData(id), desc))
				{
					e.Emitter = desc;
				}

				e.Ready = true;
			}
		}
		else if (!e.Ready)
		{
			state->TryFinish(e, false);
		}

		return e.Ready && e.Emitter ? &*e.Emitter : nullptr;
	}

	bool ReplayAssetCache::IsReady(ReplayPlayer& player, AssetId id) const
	{
		const AssetRecord* record = player.GetAsset(id);

		if (!record)
		{
			return true;
		}

		const auto it = state->Entries.find(state->KeyFor(player, id, *record));
		return it != state->Entries.end() && it->second.Ready;
	}

	std::size_t ReplayAssetCache::Warm(ReplayPlayer& player, std::span<const NodeState> nodes)
	{
		State& s = *state;
		const std::size_t before = s.Stats.Requested;

		for (const NodeState& node : nodes)
		{
			for (const AssetId id : node.Assets)
			{
				const AssetRecord* record = player.GetAsset(id);

				if (!record)
				{
					continue;
				}

				switch (record->Kind)
				{
				case AssetKind::Mesh:
				case AssetKind::Texture:
				case AssetKind::Material:
					s.Lookup(player, id, record->Kind, false, 0);
					break;
				case AssetKind::Effect:
					Emitter(player, id);
					break;
				default:
					break;
				}
			}
		}

		return static_cast<std::size_t>(s.Stats.Requested - before);
	}

	std::size_t ReplayAssetCache::Warm(ReplayPlayer& player)
	{
		const std::vector<NodeState> nodes = player.GetView().Nodes;
		return Warm(player, nodes);
	}

	std::size_t ReplayAssetCache::Warm(ReplayPlayer& player, const ReplayWarmDesc& desc)
	{
		std::vector<NodeState> nodes = player.GetView().Nodes;
		std::optional<Swim::Replay::Vec3> camera = desc.Camera;

		if (!camera && player.GetView().Camera.Valid)
		{
			camera = player.GetView().Camera.Position;
		}

		const auto byDistance = [&](std::vector<NodeState>& list)
		{
			if (!camera)
			{
				return;
			}

			const auto distance = [&](const NodeState& n)
			{
				const float dx = n.Pose.Position[0] - (*camera)[0];
				const float dy = n.Pose.Position[1] - (*camera)[1];
				const float dz = n.Pose.Position[2] - (*camera)[2];
				return dx * dx + dy * dy + dz * dz;
			};
			std::stable_sort(list.begin(), list.end(),
				[&](const NodeState& a, const NodeState& b)
				{
					return distance(a) < distance(b);
				});
		};

		byDistance(nodes);
		std::size_t queued = Warm(player, nodes);

		if (desc.Ahead > 0.0 && desc.Step > 0.0)
		{
			// Later samples add only nodes not seen yet (new entities, swapped assets).
			std::set<std::pair<NodeId, std::vector<AssetId>>> seen;

			for (const NodeState& n : nodes)
			{
				seen.emplace(n.Id, n.Assets);
			}

			const double from = player.GetTime();
			const int steps = static_cast<int>(std::ceil(std::min(desc.Ahead, 30.0) / desc.Step));

			for (int k = 1; k <= steps; ++k)
			{
				const double at = std::min(from + k * desc.Step, from + desc.Ahead);
				std::vector<NodeState> later;

				for (NodeState& n : player.Peek(at).Nodes)
				{
					if (seen.emplace(n.Id, n.Assets).second)
					{
						later.push_back(std::move(n));
					}
				}

				byDistance(later);
				queued += Warm(player, later);
			}
		}

		return queued;
	}

	ReplayReadiness ReplayAssetCache::GetReadiness(ReplayPlayer& player, std::span<const NodeState> nodes) const
	{
		ReplayReadiness out;
		std::set<AssetId> counted;

		for (const NodeState& node : nodes)
		{
			for (const AssetId id : node.Assets)
			{
				const AssetRecord* record = player.GetAsset(id);

				if (!record || !counted.insert(id).second)
				{
					continue;
				}

				switch (record->Kind)
				{
				case AssetKind::Mesh:
				case AssetKind::Texture:
				case AssetKind::Material:
				case AssetKind::Effect:
					++out.Assets;
					out.Ready += IsReady(player, id) ? 1 : 0;
					break;
				default:
					break;
				}
			}
		}

		return out;
	}

	ReplayReadiness ReplayAssetCache::GetReadiness(ReplayPlayer& player) const
	{
		return GetReadiness(player, player.GetView().Nodes);
	}

	void ReplayAssetCache::Update()
	{
		State& s = *state;
		using Clock = std::chrono::steady_clock;
		const auto start = Clock::now();
		const auto elapsed = [&]
		{
			return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		};
		++s.Updates;
		s.RetryUnresolved();

		// Oldest first; textures before the materials that use them come naturally from the
		// order they were asked for. Stops when the budget is spent.
		for (std::size_t i = 0; i < s.Pending.size() && elapsed() < s.Desc.BudgetMs;)
		{
			const auto it = s.Entries.find(s.Pending[i]);

			if (it == s.Entries.end() || it->second.Ready || s.TryFinish(it->second, false))
			{
				s.Pending.erase(s.Pending.begin() + static_cast<std::ptrdiff_t>(i));
				continue;
			}

			++i;
		}

		s.Stats.LastUpdateMs = elapsed();

		if (Logging::GetDebugLevel() >= 2 && !s.Pending.empty())
		{
			for (const ReplayAssetPending& pending : DescribePending())
			{
				auto it = s.Entries.find(pending.Key);

				if (pending.Updates >= StuckUpdates && it != s.Entries.end() && !it->second.ReportedStuck)
				{
					it->second.ReportedStuck = true;
					Logging::Write(Logging::Level::Debug,
						"[ReplayAssetCache] still pending after " + std::to_string(pending.Updates) + " updates: " + pending.Key + " (" +
							pending.Reason + ")");
				}
			}
		}
		s.Stats.MaxUpdateMs = std::max(s.Stats.MaxUpdateMs, s.Stats.LastUpdateMs);

		if (s.Stats.LastUpdateMs > s.Desc.BudgetMs)
		{
			++s.Stats.OverBudgetFrames;
		}
	}

	void ReplayAssetCache::SetWarmBudget(double milliseconds)
	{
		state->Desc.BudgetMs = std::max(milliseconds, 0.0);
	}

	std::vector<ReplayAssetPending> ReplayAssetCache::DescribePending() const
	{
		State& s = *state;
		std::vector<ReplayAssetPending> out;
		std::vector<std::shared_ptr<DecodeJob>> queue;

		{
			std::lock_guard lock(s.Mutex);
			queue.assign(s.Queue.begin(), s.Queue.end());
		}

		std::set<std::string> listed;
		const auto describe = [&](const std::string& key, const State::Entry& e, bool queued)
		{
			ReplayAssetPending pending;
			pending.Key = key;
			pending.Kind = e.Record.Kind;
			pending.Updates = s.Updates - std::min(e.RequestedAt, s.Updates);

			if (!queued)
			{
				pending.Reason = "not queued: nothing will finish it";
			}
			else if (e.Job && e.Job->Status == DecodeJob::Queued)
			{
				const auto at = std::find(queue.begin(), queue.end(), e.Job);
				pending.Reason = at == queue.end() ? "decode job not on the worker's queue"
												   : "waiting for the decode worker, " + std::to_string(at - queue.begin()) + " jobs ahead";
			}
			else if (e.Job && e.Job->Status == DecodeJob::Running)
			{
				pending.Reason = "decoding";
			}
			else if (e.Record.Kind == AssetKind::Material && !s.DepsReady(e))
			{
				pending.Reason = "waiting for textures:";

				for (const auto& [field, dep] : e.TextureDeps)
				{
					if (const auto it = s.Entries.find(dep); it != s.Entries.end() && !it->second.Ready)
					{
						pending.Reason += " " + dep;
					}
				}
			}
			else
			{
				pending.Reason = "ready to finish, waiting for main-thread budget";
			}

			out.push_back(std::move(pending));
		};

		for (const std::string& key : s.Pending)
		{
			const auto it = s.Entries.find(key);

			if (it != s.Entries.end() && !it->second.Ready && listed.insert(key).second)
			{
				describe(key, it->second, true);
			}
		}

		for (const auto& [key, e] : s.Entries)
		{
			if (!e.Ready && !listed.contains(key))
			{
				describe(key, e, false);
			}
		}

		return out;
	}

	std::size_t ReplayAssetCache::GetPending() const
	{
		std::size_t pending = 0;

		for (const std::string& key : state->Pending)
		{
			const auto it = state->Entries.find(key);
			pending += it != state->Entries.end() && !it->second.Ready ? 1 : 0;
		}

		return pending;
	}

	std::uint64_t ReplayAssetCache::GetGeneration() const
	{
		return state->Generation;
	}

	void ReplayAssetCache::Drop(std::uintptr_t holder)
	{
		for (auto& [key, entry] : state->Entries)
		{
			entry.Holders.erase(holder);
		}
	}

	std::size_t ReplayAssetCache::Trim(std::uint32_t idleUpdates)
	{
		State& s = *state;
		std::size_t released = 0;
		const auto idle = [&](const State::Entry& e)
		{
			return e.Ready && e.Holders.empty() && e.LastUsed + idleUpdates < s.Updates;
		};
		// A texture stays while any material that samples it stays (a live presenter may draw
		// that material without ever asking for the texture itself).
		std::set<std::string> used;

		for (const auto& [key, e] : s.Entries)
		{
			if (!idle(e))
			{
				used.insert(e.Uses.begin(), e.Uses.end());
			}
		}

		for (auto it = s.Entries.begin(); it != s.Entries.end();)
		{
			State::Entry& e = it->second;

			if (idle(e) && used.contains(it->first))
			{
				++s.Stats.KeptForMaterials;
			}

			if (idle(e) && !used.contains(it->first))
			{
				s.ReleaseEntry(e);
				it = s.Entries.erase(it);
				++released;
			}
			else
			{
				++it;
			}
		}

		return released;
	}

	void ReplayAssetCache::Release()
	{
		State& s = *state;

		{
			std::lock_guard lock(s.Mutex);
			s.Queue.clear();
		}

		for (auto& [key, entry] : s.Entries)
		{
			if (entry.Job)
			{
				// The worker may still be decoding it; it owns its copy of the job.
				entry.Job.reset();
			}

			s.ReleaseEntry(entry);
		}

		s.Entries.clear();
		s.OwnedMeshes.clear();
		s.OwnedTextures.clear();
		s.OwnedMaterials.clear();
		s.Unresolved.clear();
		s.Signatures.clear();
		s.Pending.clear();
		++s.Generation;
	}

	std::size_t ReplayAssetCache::GetCount() const
	{
		return state->Entries.size();
	}

	const ReplayAssetCacheStats& ReplayAssetCache::GetStats() const
	{
		return state->Stats;
	}

	void ReplayAssetCache::ResetStats()
	{
		state->Stats = {};
	}

} // namespace Engine
