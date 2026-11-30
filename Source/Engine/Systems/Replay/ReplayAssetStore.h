#pragma once

#include "Engine/Systems/Replay/ReplayTypes.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace Swim::Replay
{

	// A content-addressed asset store in a folder: each distinct payload is one file named by
	// its content hash (plus the extension of the key it came with, so file-based players such
	// as audio can open it), listed in index.json with its kind and every key it was stored
	// under. Shared by all recordings of an edit project, so an asset used by many recordings
	// is stored once. Player and presenter resolve from it first (ReplayPlayer::SetAssetStore),
	// so a project opens without any of the host's live asset sources.
	class ReplayAssetStore
	{

	  public:
		struct Entry
		{
			std::uint64_t Hash = 0;
			AssetKind Kind = AssetKind::Other;
			std::uint64_t Size = 0;
			std::string File; // Relative to the store folder.
			std::vector<std::string> Keys;
		};

		// What ImportRecording did.
		struct ImportResult
		{
			std::size_t Assets = 0;		  // Asset records in the recording.
			std::size_t Added = 0;		  // Payloads new to the store.
			std::size_t Deduplicated = 0; // Payloads the store had already.
			std::uint64_t AddedBytes = 0;
			std::vector<AssetRecord> KeyOnly; // Key-only assets the store cannot draw yet (repair).
		};

		// Opens (creating it if needed) the store folder and reads its index.
		bool Open(const std::filesystem::path& folder, std::string* error = nullptr);

		bool IsOpen() const { return !folder.empty(); }

		const std::filesystem::path& GetFolder() const { return folder; }

		// Stores bytes once per content (hash 0: computed) and records key as one of its names
		// (the newest payload stored under a key wins FindKey). Returns the hash (0 on failure).
		std::uint64_t Put(AssetKind kind, std::span<const std::uint8_t> bytes, std::string_view key = {}, std::uint64_t hash = 0);

		bool Contains(std::uint64_t hash) const { return entries.contains(hash); }

		const Entry* Find(std::uint64_t hash) const;

		// The payload stored under a kind and key (repaired key-only assets).
		const Entry* FindKey(AssetKind kind, std::string_view key) const;

		// The entry that draws an asset record: its hash, else its kind and key.
		const Entry* Resolve(const AssetRecord& record) const;

		std::optional<std::vector<std::uint8_t>> Load(std::uint64_t hash) const;

		std::filesystem::path PathOf(const Entry& entry) const { return folder / entry.File; }

		std::size_t GetCount() const { return entries.size(); }

		std::uint64_t GetBytes() const;

		const std::map<std::uint64_t, Entry>& GetEntries() const { return entries; }

		// Copies every cached payload of a recording in and lists its key-only assets that
		// the store cannot resolve.
		ImportResult ImportRecording(const std::filesystem::path& recording, std::string* error = nullptr);

		// The key-only assets of a recording the store cannot resolve.
		std::vector<AssetRecord> MissingAssets(const std::filesystem::path& recording, std::string* error = nullptr) const;

		// One-time repair: asks load for each key-only asset's bytes (in the payload format the
		// presenter decodes, or the file bytes for sounds) and stores them under their keys.
		// Returns how many were stored.
		std::size_t Repair(
			std::span<const AssetRecord> keyOnly, const std::function<std::optional<std::vector<std::uint8_t>>(const AssetRecord&)>& load);

		// Writes index.json when anything changed (Put saves the payload files at once).
		bool Save(std::string* error = nullptr);

		bool IsDirty() const { return dirty; }

		static constexpr const char* IndexFile = "index.json";

	  private:
		std::filesystem::path folder;
		std::map<std::uint64_t, Entry> entries;
		std::map<std::tuple<AssetKind, std::string>, std::uint64_t> keys;
		bool dirty = false;
	};

	// The extension a stored payload keeps from its key (".ogg" for "sounds/hit.ogg"; empty
	// unless it is 1..8 letters or digits).
	std::string AssetFileExtension(std::string_view key);

} // namespace Swim::Replay
