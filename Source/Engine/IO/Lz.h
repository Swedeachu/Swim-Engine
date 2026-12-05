#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace Swim::IO
{

	// A small, fast LZ77 block codec (the LZ4 block layout: tokens of literal and match lengths,
	// 16-bit offsets). For packed engine data: decoding runs at memory speed; the compressor is
	// greedy with one hash probe, good enough for reflection text and bytecode (4 to 8 times
	// smaller for JSON).
	std::vector<std::byte> LzCompress(std::span<const std::byte> input);

	// Decodes exactly output.size() bytes. False on corrupt or truncated input (never reads or
	// writes out of bounds).
	bool LzDecompress(std::span<const std::byte> input, std::span<std::byte> output);

} // namespace Swim::IO
