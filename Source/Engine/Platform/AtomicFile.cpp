#include "AtomicFile.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace Swim::Platform
{

	namespace
	{

		void Report(std::string* error, const std::string& text)
		{
			if (error)
			{
				*error = text;
			}
		}

		std::FILE* OpenForWriting(const std::filesystem::path& path)
		{
#ifdef _WIN32
			std::FILE* file = nullptr;
			return _wfopen_s(&file, path.c_str(), L"wb") == 0 ? file : nullptr;
#else
			return std::fopen(path.c_str(), "wb");
#endif
		}

		bool FlushToDisk(std::FILE* file)
		{
			if (std::fflush(file) != 0)
			{
				return false;
			}
#ifdef _WIN32
			return _commit(_fileno(file)) == 0;
#else
			return fsync(fileno(file)) == 0;
#endif
		}

		int ProcessId()
		{
#ifdef _WIN32
			return _getpid();
#else
			return static_cast<int>(getpid());
#endif
		}

	} // namespace

	bool WriteFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes, std::string* error)
	{
		static std::atomic<unsigned> counter{ 0 };
		std::error_code code;

		if (path.has_parent_path())
		{
			std::filesystem::create_directories(path.parent_path(), code);
		}

		// In the same folder: only within one volume does a rename replace in a single step.
		std::filesystem::path temporary = path;
		temporary += "." + std::to_string(ProcessId()) + "-" + std::to_string(counter.fetch_add(1)) + ".tmp";
		std::FILE* file = OpenForWriting(temporary);

		if (!file)
		{
			Report(error, "Cannot write " + PathToUtf8(path) + ": " + std::generic_category().message(errno));
			return false;
		}

		bool written = bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
		written = FlushToDisk(file) && written;
		written = std::fclose(file) == 0 && written;

		if (!written)
		{
			Report(error, "Writing " + PathToUtf8(path) + " failed (is the disk full?)");
			std::filesystem::remove(temporary, code);
			return false;
		}

		std::filesystem::rename(temporary, path, code);

		if (code)
		{
			Report(error, "Cannot replace " + PathToUtf8(path) + ": " + code.message());
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			return false;
		}

		return true;
	}

	bool WriteFileAtomic(const std::filesystem::path& path, std::string_view text, std::string* error)
	{
		return WriteFileAtomic(path, std::as_bytes(std::span(text.data(), text.size())), error);
	}

	std::optional<std::vector<std::byte>> ReadWholeFile(const std::filesystem::path& path)
	{
		std::ifstream stream(path, std::ios::binary | std::ios::ate);

		if (!stream)
		{
			return std::nullopt;
		}

		const std::streamoff size = stream.tellg();

		if (size < 0)
		{
			return std::nullopt;
		}

		std::vector<std::byte> bytes(static_cast<std::size_t>(size));
		stream.seekg(0);
		stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));

		if (!stream && !bytes.empty())
		{
			return std::nullopt;
		}

		return bytes;
	}

	std::optional<std::string> ReadWholeTextFile(const std::filesystem::path& path)
	{
		const auto bytes = ReadWholeFile(path);

		if (!bytes)
		{
			return std::nullopt;
		}

		return std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size());
	}

	std::string PathToUtf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.generic_u8string();
		return std::string(reinterpret_cast<const char*>(text.data()), text.size());
	}

	std::filesystem::path PathFromUtf8(std::string_view text)
	{
		return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
	}

} // namespace Swim::Platform
