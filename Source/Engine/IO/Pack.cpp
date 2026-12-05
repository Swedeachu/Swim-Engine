#include "Engine/IO/Pack.h"

#include "Engine/IO/Lz.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <shared_mutex>

namespace Swim::IO
{

	namespace
	{

		constexpr char Magic[4] = { 'S', 'W', 'P', 'K' };
		constexpr std::uint32_t Version = 1;
		constexpr std::size_t HeaderSize = 32;

		template <typename T> void Put(std::vector<std::byte>& out, T value)
		{
			std::byte bytes[sizeof(T)];
			std::memcpy(bytes, &value, sizeof(T));
			out.insert(out.end(), bytes, bytes + sizeof(T));
		}

		template <typename T> bool Get(std::span<const std::byte> in, std::size_t& at, T& value)
		{
			if (in.size() < at || in.size() - at < sizeof(T))
			{
				return false;
			}

			std::memcpy(&value, in.data() + at, sizeof(T));
			at += sizeof(T);
			return true;
		}

		bool Decode(const PackEntry& entry, std::span<const std::byte> stored, std::vector<std::byte>& out)
		{
			out.resize(static_cast<std::size_t>(entry.RawSize));

			if (entry.Codec == PackCodec::None)
			{
				if (stored.size() != out.size())
				{
					return false;
				}

				std::memcpy(out.data(), stored.data(), stored.size());
				return true;
			}

			return entry.Codec == PackCodec::Lz && LzDecompress(stored, out);
		}

		struct Mounts
		{
			std::shared_mutex Mutex;
			std::vector<std::shared_ptr<const PackReader>> Packs;
		};

		Mounts& GetMounts()
		{
			static Mounts mounts;
			return mounts;
		}

	} // namespace

	bool PackReader::Parse(std::span<const std::byte> bytes, std::string* error)
	{
		const auto fail = [&](const std::string& reason)
		{
			if (error)
			{
				*error = label + ": " + reason;
			}

			return false;
		};

		if (bytes.size() < HeaderSize || std::memcmp(bytes.data(), Magic, 4) != 0)
		{
			return fail("not a pack");
		}

		std::size_t at = 4;
		std::uint32_t version = 0, count = 0, reserved = 0;
		std::uint64_t tableOffset = 0, tableSize = 0;
		Get(bytes, at, version);
		Get(bytes, at, count);
		Get(bytes, at, reserved);
		Get(bytes, at, tableOffset);
		Get(bytes, at, tableSize);

		if (version != Version)
		{
			return fail("pack version " + std::to_string(version) + " (this build reads " + std::to_string(Version) + ")");
		}

		std::vector<std::byte> fileTable;
		std::span<const std::byte> table;

		if (!memory.empty())
		{
			if (tableOffset > memory.size() || tableSize > memory.size() - tableOffset)
			{
				return fail("truncated");
			}

			table = memory.subspan(static_cast<std::size_t>(tableOffset), static_cast<std::size_t>(tableSize));
		}
		else
		{
			std::ifstream stream(file, std::ios::binary);
			fileTable.resize(static_cast<std::size_t>(tableSize));
			stream.seekg(static_cast<std::streamoff>(tableOffset));
			stream.read(reinterpret_cast<char*>(fileTable.data()), static_cast<std::streamsize>(fileTable.size()));

			if (!stream)
			{
				return fail("truncated");
			}

			table = fileTable;
		}

		entries.clear();
		entries.reserve(count);
		at = 0;

		for (std::uint32_t i = 0; i < count; ++i)
		{
			std::uint32_t length = 0;
			PackEntry entry;
			std::uint32_t codec = 0;

			if (!Get(table, at, length) || table.size() - at < length)
			{
				return fail("bad table");
			}

			entry.Name.assign(reinterpret_cast<const char*>(table.data() + at), length);
			at += length;

			if (!Get(table, at, entry.Offset) || !Get(table, at, entry.StoredSize) || !Get(table, at, entry.RawSize) ||
				!Get(table, at, codec))
			{
				return fail("bad table");
			}

			entry.Codec = static_cast<PackCodec>(codec);

			if (entry.Offset + entry.StoredSize > tableOffset || entry.Offset < HeaderSize)
			{
				return fail("entry " + entry.Name + " out of range");
			}

			entries.push_back(std::move(entry));
		}

		std::sort(entries.begin(), entries.end(),
			[](const PackEntry& a, const PackEntry& b)
			{
				return a.Name < b.Name;
			});
		return true;
	}

	std::shared_ptr<PackReader> PackReader::FromMemory(std::span<const std::byte> bytes, std::string label, std::string* error)
	{
		auto reader = std::make_shared<PackReader>();
		reader->label = std::move(label);
		reader->memory = bytes;
		return reader->Parse(bytes, error) ? reader : nullptr;
	}

	std::shared_ptr<PackReader> PackReader::FromFile(const std::filesystem::path& path, std::string* error)
	{
		auto reader = std::make_shared<PackReader>();
		reader->label = path.string();
		reader->file = path;
		std::ifstream stream(path, std::ios::binary);
		std::vector<std::byte> header(HeaderSize);
		stream.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));

		if (!stream)
		{
			if (error)
			{
				*error = "cannot read " + path.string();
			}

			return nullptr;
		}

		return reader->Parse(header, error) ? reader : nullptr;
	}

	const PackEntry* PackReader::Find(std::string_view name) const
	{
		const auto it = std::lower_bound(entries.begin(), entries.end(), name,
			[](const PackEntry& e, std::string_view n)
			{
				return e.Name < n;
			});
		return it != entries.end() && it->Name == name ? &*it : nullptr;
	}

	std::optional<std::vector<std::byte>> PackReader::Read(std::string_view name) const
	{
		const PackEntry* entry = Find(name);

		if (!entry)
		{
			return std::nullopt;
		}

		std::vector<std::byte> out;

		if (!memory.empty())
		{
			if (!Decode(*entry, memory.subspan(static_cast<std::size_t>(entry->Offset), static_cast<std::size_t>(entry->StoredSize)), out))
			{
				return std::nullopt;
			}

			return out;
		}

		std::vector<std::byte> stored(static_cast<std::size_t>(entry->StoredSize));

		{
			std::lock_guard lock(fileMutex);
			std::ifstream stream(file, std::ios::binary);
			stream.seekg(static_cast<std::streamoff>(entry->Offset));
			stream.read(reinterpret_cast<char*>(stored.data()), static_cast<std::streamsize>(stored.size()));

			if (!stream)
			{
				return std::nullopt;
			}
		}

		if (!Decode(*entry, stored, out))
		{
			return std::nullopt;
		}

		return out;
	}

	void PackWriter::Add(std::string name, std::span<const std::byte> bytes, bool compress)
	{
		File file;
		file.Name = std::move(name);
		file.RawSize = bytes.size();

		if (compress && bytes.size() > 64)
		{
			auto packed = LzCompress(bytes);

			if (packed.size() + packed.size() / 7 < bytes.size())
			{
				file.Stored = std::move(packed);
				file.Codec = PackCodec::Lz;
			}
		}

		if (file.Codec == PackCodec::None)
		{
			file.Stored.assign(bytes.begin(), bytes.end());
		}

		std::erase_if(files,
			[&](const File& f)
			{
				return f.Name == file.Name;
			});
		files.push_back(std::move(file));
	}

	std::vector<std::byte> PackWriter::Build() const
	{
		std::vector<const File*> sorted;

		for (const File& file : files)
		{
			sorted.push_back(&file);
		}

		std::sort(sorted.begin(), sorted.end(),
			[](const File* a, const File* b)
			{
				return a->Name < b->Name;
			});
		std::vector<std::byte> out(HeaderSize);
		std::vector<std::byte> table;

		for (const File* file : sorted)
		{
			// 16-byte aligned entries (raw bytecode can be handed out in place later).
			out.resize((out.size() + 15) & ~std::size_t(15));
			Put(table, static_cast<std::uint32_t>(file->Name.size()));
			table.insert(table.end(), reinterpret_cast<const std::byte*>(file->Name.data()),
				reinterpret_cast<const std::byte*>(file->Name.data()) + file->Name.size());
			Put(table, static_cast<std::uint64_t>(out.size()));
			Put(table, static_cast<std::uint64_t>(file->Stored.size()));
			Put(table, file->RawSize);
			Put(table, static_cast<std::uint32_t>(file->Codec));
			out.insert(out.end(), file->Stored.begin(), file->Stored.end());
		}

		const std::uint64_t tableOffset = out.size();
		out.insert(out.end(), table.begin(), table.end());
		std::vector<std::byte> header;
		header.insert(header.end(), reinterpret_cast<const std::byte*>(Magic), reinterpret_cast<const std::byte*>(Magic) + 4);
		Put(header, Version);
		Put(header, static_cast<std::uint32_t>(sorted.size()));
		Put(header, std::uint32_t{ 0 });
		Put(header, tableOffset);
		Put(header, static_cast<std::uint64_t>(table.size()));
		std::memcpy(out.data(), header.data(), HeaderSize);
		return out;
	}

	void MountPack(std::shared_ptr<const PackReader> pack, bool fallback)
	{
		if (!pack)
		{
			return;
		}

		auto& mounts = GetMounts();
		std::unique_lock lock(mounts.Mutex);
		mounts.Packs.insert(fallback ? mounts.Packs.end() : mounts.Packs.begin(), std::move(pack));
	}

	void UnmountPack(const PackReader* pack)
	{
		auto& mounts = GetMounts();
		std::unique_lock lock(mounts.Mutex);
		std::erase_if(mounts.Packs,
			[&](const auto& p)
			{
				return p.get() == pack;
			});
	}

	std::optional<std::vector<std::byte>> ReadFromPacks(std::string_view name)
	{
		auto& mounts = GetMounts();
		std::shared_lock lock(mounts.Mutex);

		for (const auto& pack : mounts.Packs)
		{
			if (pack->Find(name))
			{
				return pack->Read(name);
			}
		}

		return std::nullopt;
	}

	bool PacksContain(std::string_view name)
	{
		auto& mounts = GetMounts();
		std::shared_lock lock(mounts.Mutex);
		return std::any_of(mounts.Packs.begin(), mounts.Packs.end(),
			[&](const auto& pack)
			{
				return pack->Find(name) != nullptr;
			});
	}

	EmbeddedPackRegistration::EmbeddedPackRegistration(const char* label, const unsigned char* data, std::size_t size)
	{
		std::string error;

		if (auto pack = PackReader::FromMemory({ reinterpret_cast<const std::byte*>(data), size }, label, &error))
		{
			MountPack(std::move(pack), true);
		}
	}

} // namespace Swim::IO
