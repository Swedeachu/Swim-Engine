#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::IO
{

	// Packs: many files in one read-only blob, each stored raw or LZ-compressed (Lz.h). The
	// engine's runtime shaders ship as one (embedded in the binary or beside it), and a host
	// packs its own shaders and assets the same way (cmake/Packs.cmake: swim_add_pack). Names
	// are relative paths with '/' separators ("Shaders/Runtime/ForwardOpaque.spv").
	//
	// Layout (little endian):
	//   header  "SWPK", u32 version (1), u32 entry count, u32 reserved, u64 table offset, u64 table size
	//   data    the stored bytes of every entry
	//   table   per entry: u32 name length, name, u64 offset, u64 stored size, u64 raw size, u32 codec
	enum class PackCodec : std::uint32_t
	{
		None = 0,
		Lz = 1,
	};

	struct PackEntry
	{
		std::string Name;
		std::uint64_t Offset = 0;
		std::uint64_t StoredSize = 0;
		std::uint64_t RawSize = 0;
		PackCodec Codec = PackCodec::None;
	};

	class PackReader
	{

	  public:
		// A pack in memory that outlives the reader (embedded in the binary).
		static std::shared_ptr<PackReader> FromMemory(std::span<const std::byte> bytes, std::string label, std::string* error = nullptr);

		// A pack file: the table is read now, entries on demand.
		static std::shared_ptr<PackReader> FromFile(const std::filesystem::path& path, std::string* error = nullptr);

		const std::string& GetLabel() const { return label; }

		const std::vector<PackEntry>& GetEntries() const { return entries; }

		const PackEntry* Find(std::string_view name) const;

		// The entry's bytes, decompressed. Empty optional when it is missing or corrupt.
		std::optional<std::vector<std::byte>> Read(std::string_view name) const;

	  private:
		bool Parse(std::span<const std::byte> header, std::string* error);

		std::string label;
		std::span<const std::byte> memory; // Empty for file packs.
		std::filesystem::path file;
		mutable std::mutex fileMutex;
		std::vector<PackEntry> entries; // Sorted by name.
	};

	class PackWriter
	{

	  public:
		// Compress: LZ when it saves at least an eighth, else stored raw.
		void Add(std::string name, std::span<const std::byte> bytes, bool compress = true);

		std::vector<std::byte> Build() const;

		std::size_t GetCount() const { return files.size(); }

	  private:
		struct File
		{
			std::string Name;
			std::vector<std::byte> Stored;
			std::uint64_t RawSize = 0;
			PackCodec Codec = PackCodec::None;
		};

		std::vector<File> files;
	};

	// The packs the process reads from, newest mount first. Thread-safe. Fallback packs (the
	// embedded ones) go after every other, so a pack shipped beside the binary overrides them.
	void MountPack(std::shared_ptr<const PackReader> pack, bool fallback = false);

	void UnmountPack(const PackReader* pack);

	// The first mounted pack holding the name.
	std::optional<std::vector<std::byte>> ReadFromPacks(std::string_view name);

	bool PacksContain(std::string_view name);

	// Packs compiled into the binary (swim_add_pack EMBED) mount themselves at startup through
	// this; a static object in the generated source calls it.
	struct EmbeddedPackRegistration
	{
		EmbeddedPackRegistration(const char* label, const unsigned char* data, std::size_t size);
	};

} // namespace Swim::IO
