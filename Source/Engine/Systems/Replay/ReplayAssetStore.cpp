#include "Engine/Systems/Replay/ReplayAssetStore.h"

#include "Engine/Systems/Replay/ReplayFile.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		std::string HexHash(std::uint64_t hash)
		{
			char text[17];
			std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
			return text;
		}

		std::optional<std::uint64_t> ParseHex(std::string_view text)
		{
			if (text.empty() || text.size() > 16)
			{
				return std::nullopt;
			}

			std::uint64_t value = 0;

			for (const char c : text)
			{
				const int digit = c >= '0' && c <= '9' ? c - '0'
					: c >= 'a' && c <= 'f'			   ? c - 'a' + 10
					: c >= 'A' && c <= 'F'			   ? c - 'A' + 10
													   : -1;

				if (digit < 0)
				{
					return std::nullopt;
				}

				value = (value << 4) | static_cast<std::uint64_t>(digit);
			}

			return value;
		}

		bool WriteFileAtomically(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
		{
			const std::filesystem::path temp = path.string() + ".tmp";

			{
				std::ofstream out(temp, std::ios::binary | std::ios::trunc);
				out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));

				if (!out)
				{
					return false;
				}
			}

			std::error_code ec;
			std::filesystem::rename(temp, path, ec);

			if (ec)
			{
				std::filesystem::remove(temp, ec);
				return false;
			}

			return true;
		}

	} // namespace

	std::string AssetFileExtension(std::string_view key)
	{
		const std::size_t slash = key.find_last_of("/\\");
		const std::size_t dot = key.find_last_of('.');

		if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash))
		{
			return {};
		}

		const std::string_view ext = key.substr(dot + 1);

		if (ext.empty() || ext.size() > 8)
		{
			return {};
		}

		std::string out = ".";

		for (const char c : ext)
		{
			if (!std::isalnum(static_cast<unsigned char>(c)))
			{
				return {};
			}

			out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}

		return out;
	}

	bool ReplayAssetStore::Open(const std::filesystem::path& path, std::string* error)
	{
		folder.clear();
		entries.clear();
		keys.clear();
		dirty = false;
		std::error_code ec;
		std::filesystem::create_directories(path, ec);

		if (!std::filesystem::is_directory(path))
		{
			if (error)
			{
				*error = "cannot create asset store " + path.string();
			}

			return false;
		}

		folder = path;
		std::ifstream in(folder / IndexFile, std::ios::binary);

		if (!in)
		{
			return true; // A new store.
		}

		std::stringstream text;
		text << in.rdbuf();
		std::string parseError;
		const auto json = Json::TryParse(text.str(), &parseError);

		if (!json || !json->IsObject())
		{
			if (error)
			{
				*error = "bad asset store index: " + parseError;
			}

			folder.clear();
			return false;
		}

		for (const Json& j : (*json)["assets"].GetArray())
		{
			const auto hash = ParseHex(j["hash"].AsString());
			Entry entry;

			if (!hash || !ParseAssetKind(j["kind"].AsString(), entry.Kind))
			{
				continue;
			}

			entry.Hash = *hash;
			entry.Size = static_cast<std::uint64_t>(std::max<std::int64_t>(j["size"].AsInt(0), 0));
			entry.File = j["file"].AsString(HexHash(*hash));

			if (entry.File.find_first_of("/\\") != std::string::npos || entry.File.starts_with(".."))
			{
				continue; // Never outside the folder.
			}

			for (const Json& key : j["keys"].GetArray())
			{
				entry.Keys.push_back(key.AsString());
				keys[{ entry.Kind, entry.Keys.back() }] = entry.Hash;
			}

			entries[entry.Hash] = std::move(entry);
		}

		return true;
	}

	std::uint64_t ReplayAssetStore::Put(AssetKind kind, std::span<const std::uint8_t> bytes, std::string_view key, std::uint64_t hash)
	{
		if (!IsOpen())
		{
			return 0;
		}

		if (hash == 0)
		{
			hash = HashBytes(bytes);
		}

		auto found = entries.find(hash);

		if (found == entries.end())
		{
			Entry entry;
			entry.Hash = hash;
			entry.Kind = kind;
			entry.Size = bytes.size();
			entry.File = HexHash(hash) + AssetFileExtension(key);

			if (!WriteFileAtomically(folder / entry.File, bytes))
			{
				return 0;
			}

			found = entries.emplace(hash, std::move(entry)).first;
			dirty = true;
		}

		if (!key.empty())
		{
			Entry& entry = found->second;
			const std::string name(key);

			if (std::find(entry.Keys.begin(), entry.Keys.end(), name) == entry.Keys.end())
			{
				entry.Keys.push_back(name);
				dirty = true;
			}

			auto& alias = keys[{ kind, name }];
			dirty = dirty || alias != hash;
			alias = hash;
		}

		return hash;
	}

	const ReplayAssetStore::Entry* ReplayAssetStore::Find(std::uint64_t hash) const
	{
		const auto found = entries.find(hash);
		return found == entries.end() ? nullptr : &found->second;
	}

	const ReplayAssetStore::Entry* ReplayAssetStore::FindKey(AssetKind kind, std::string_view key) const
	{
		const auto found = keys.find({ kind, std::string(key) });
		return found == keys.end() ? nullptr : Find(found->second);
	}

	const ReplayAssetStore::Entry* ReplayAssetStore::Resolve(const AssetRecord& record) const
	{
		if (record.Hash != 0)
		{
			if (const Entry* entry = Find(record.Hash))
			{
				return entry;
			}
		}

		return record.Key.empty() ? nullptr : FindKey(record.Kind, record.Key);
	}

	std::optional<std::vector<std::uint8_t>> ReplayAssetStore::Load(std::uint64_t hash) const
	{
		const Entry* entry = Find(hash);

		if (!entry)
		{
			return std::nullopt;
		}

		std::ifstream in(PathOf(*entry), std::ios::binary);

		if (!in)
		{
			return std::nullopt;
		}

		std::vector<std::uint8_t> bytes(static_cast<std::size_t>(entry->Size));
		in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));

		if (static_cast<std::uint64_t>(in.gcount()) != entry->Size)
		{
			return std::nullopt;
		}

		return bytes;
	}

	std::uint64_t ReplayAssetStore::GetBytes() const
	{
		std::uint64_t total = 0;

		for (const auto& [hash, entry] : entries)
		{
			total += entry.Size;
		}

		return total;
	}

	ReplayAssetStore::ImportResult ReplayAssetStore::ImportRecording(const std::filesystem::path& recording, std::string* error)
	{
		ImportResult result;
		ReplayReader reader;

		if (!IsOpen() || !reader.Open(recording, error))
		{
			if (error && error->empty())
			{
				*error = "asset store is not open";
			}

			return result;
		}

		result.Assets = reader.GetAssetCount();

		for (AssetId id = 0; id < reader.GetAssetCount(); ++id)
		{
			const AssetRecord* record = reader.GetAsset(id);

			if (!record)
			{
				continue;
			}

			if (!record->HasData)
			{
				if (!Resolve(*record))
				{
					result.KeyOnly.push_back(*record);
				}

				continue;
			}

			if (Contains(record->Hash))
			{
				++result.Deduplicated;
				Put(record->Kind, {}, record->Key, record->Hash); // Adds the key as a name.
				continue;
			}

			const std::vector<std::uint8_t> bytes = reader.LoadAssetData(id);

			if (Put(record->Kind, bytes, record->Key, record->Hash) != 0)
			{
				++result.Added;
				result.AddedBytes += bytes.size();
			}
		}

		return result;
	}

	std::vector<AssetRecord> ReplayAssetStore::MissingAssets(const std::filesystem::path& recording, std::string* error) const
	{
		std::vector<AssetRecord> missing;
		ReplayReader reader;

		if (!reader.Open(recording, error))
		{
			return missing;
		}

		for (AssetId id = 0; id < reader.GetAssetCount(); ++id)
		{
			if (const AssetRecord* record = reader.GetAsset(id); record && !record->HasData && !Resolve(*record))
			{
				missing.push_back(*record);
			}
		}

		return missing;
	}

	std::size_t ReplayAssetStore::Repair(
		std::span<const AssetRecord> keyOnly, const std::function<std::optional<std::vector<std::uint8_t>>(const AssetRecord&)>& load)
	{
		std::size_t stored = 0;

		for (const AssetRecord& record : keyOnly)
		{
			if (record.Key.empty() || FindKey(record.Kind, record.Key))
			{
				continue;
			}

			if (const auto bytes = load ? load(record) : std::nullopt; bytes && !bytes->empty())
			{
				stored += Put(record.Kind, *bytes, record.Key) != 0 ? 1 : 0;
			}
		}

		return stored;
	}

	bool ReplayAssetStore::Save(std::string* error)
	{
		if (!IsOpen())
		{
			return false;
		}

		if (!dirty)
		{
			return true;
		}

		Json assets = Json::MakeArray();

		for (const auto& [hash, entry] : entries)
		{
			Json j = Json::MakeObject();
			j["hash"] = HexHash(hash);
			j["kind"] = ToString(entry.Kind);
			j["size"] = entry.Size;
			j["file"] = entry.File;
			Json names = Json::MakeArray();

			for (const std::string& key : entry.Keys)
			{
				names.Push(key);
			}

			j["keys"] = std::move(names);
			assets.Push(std::move(j));
		}

		Json root = Json::MakeObject();
		root["version"] = 1;
		root["assets"] = std::move(assets);
		const std::string text = root.Dump(1);

		if (!WriteFileAtomically(folder / IndexFile, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())))
		{
			if (error)
			{
				*error = "cannot write " + (folder / IndexFile).string();
			}

			return false;
		}

		dirty = false;
		return true;
	}

} // namespace Swim::Replay
