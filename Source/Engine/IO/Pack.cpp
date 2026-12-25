#include "Engine/IO/Pack.h"

#include "Engine/IO/Lz.h"

#include <algorithm>
#include <cstring>
#include <mutex>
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

		bool Decode(const PackEntry& entry, std::span<const std::byte> stored, std::span<std::byte> out)
		{
			if (entry.Codec == PackCodec::None)
			{
				if (stored.size() != out.size())
				{
					return false;
				}

				if (!stored.empty())
				{
					std::memcpy(out.data(), stored.data(), stored.size());
				}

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

	bool PackReader::Parse(std::string* error)
	{
		const std::span<const std::byte> bytes = memory;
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

		if (tableOffset > bytes.size() || tableSize > bytes.size() - tableOffset)
		{
			return fail("truncated");
		}

		const auto table = bytes.subspan(static_cast<std::size_t>(tableOffset), static_cast<std::size_t>(tableSize));

		if (count > table.size() / (sizeof(std::uint32_t) * 2 + sizeof(std::uint64_t) * 3))
		{
			return fail("bad table");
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

			if (entry.Offset < HeaderSize || entry.Offset > tableOffset || entry.StoredSize > tableOffset - entry.Offset)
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
		return reader->Parse(error) ? reader : nullptr;
	}

	std::shared_ptr<PackReader> PackReader::FromFile(const std::filesystem::path& path, std::string* error)
	{
		auto reader = std::make_shared<PackReader>();
		reader->label = path.string();

		if (!reader->file.OpenReadOnly(path))
		{
			if (error)
			{
				*error = "cannot read " + path.string();
			}

			return nullptr;
		}

		reader->memory = reader->file.Bytes();
		return reader->Parse(error) ? reader : nullptr;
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

	std::span<const std::byte> PackReader::GetStored(const PackEntry& entry) const
	{
		const auto stored = memory.subspan(static_cast<std::size_t>(entry.Offset), static_cast<std::size_t>(entry.StoredSize));

		// Small ones are a page or two: not worth the call.
		if (file.IsOpen() && stored.size() > 65536)
		{
			Swim::Platform::MappedFile::WillNeed(stored);
		}

		return stored;
	}

	std::optional<PackData> PackReader::Open(std::string_view name) const
	{
		const PackEntry* entry = Find(name);

		if (!entry)
		{
			return std::nullopt;
		}

		const auto stored = GetStored(*entry);

		if (entry->Codec == PackCodec::None)
		{
			return stored.size() == entry->RawSize ? std::optional(PackData{ stored, nullptr }) : std::nullopt;
		}

		// No format unpacks to more than this many times its size: a damaged table asks for no memory.
		if (entry->RawSize / 256 > entry->StoredSize)
		{
			return std::nullopt;
		}

		PackData data;
		const auto size = static_cast<std::size_t>(entry->RawSize);
		data.Unpacked = std::make_unique_for_overwrite<std::byte[]>(size);
		const std::span<std::byte> out{ data.Unpacked.get(), size };
		data.Bytes = out;
		return Decode(*entry, stored, out) ? std::optional(std::move(data)) : std::nullopt;
	}

	std::optional<std::vector<std::byte>> PackReader::Read(std::string_view name) const
	{
		const PackEntry* entry = Find(name);

		if (!entry || entry->RawSize / 256 > entry->StoredSize)
		{
			return std::nullopt;
		}

		std::vector<std::byte> bytes(static_cast<std::size_t>(entry->RawSize));
		return Decode(*entry, GetStored(*entry), bytes) ? std::optional(std::move(bytes)) : std::nullopt;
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
