#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Platform
{

	// Writes a file so that at any moment, a crash or power cut included, the path holds either
	// the whole old file or the whole new one: the bytes go to a neighbouring temporary file, are
	// flushed to the disk, and take the name in one step. Missing folders are made. On failure
	// the old file is untouched, no temporary file stays, and `error` says why.
	bool WriteFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes, std::string* error = nullptr);

	bool WriteFileAtomic(const std::filesystem::path& path, std::string_view text, std::string* error = nullptr);

	// A whole file, or nothing when it cannot be read.
	std::optional<std::vector<std::byte>> ReadWholeFile(const std::filesystem::path& path);

	std::optional<std::string> ReadWholeTextFile(const std::filesystem::path& path);

	// Paths as UTF-8 text with forward slashes, and back (std::filesystem's own string() uses
	// the local code page on Windows).
	std::string PathToUtf8(const std::filesystem::path& path);

	std::filesystem::path PathFromUtf8(std::string_view text);

} // namespace Swim::Platform
