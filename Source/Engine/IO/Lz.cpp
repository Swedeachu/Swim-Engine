#include "Engine/IO/Lz.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace Swim::IO
{

	namespace
	{

		constexpr std::size_t MinMatch = 4;
		constexpr std::size_t LastLiterals = 5; // The block ends with at least this many literals.
		constexpr std::size_t MatchSafety = 12; // No match starts this close to the end.
		constexpr std::size_t MaxOffset = 65535;
		constexpr int HashBits = 16;

		std::uint32_t Read32(const std::uint8_t* p)
		{
			std::uint32_t value;
			std::memcpy(&value, p, sizeof(value));
			return value;
		}

		std::uint32_t Hash(std::uint32_t value)
		{
			return (value * 2654435761u) >> (32 - HashBits);
		}

		void WriteLength(std::vector<std::byte>& out, std::size_t length)
		{
			while (length >= 255)
			{
				out.push_back(std::byte{ 255 });
				length -= 255;
			}

			out.push_back(static_cast<std::byte>(length));
		}

		void WriteSequence(std::vector<std::byte>& out, const std::uint8_t* literals, std::size_t literalLength, std::size_t offset,
			std::size_t matchLength)
		{
			const std::size_t matchCode = matchLength >= MinMatch ? matchLength - MinMatch : 0;
			const auto token = static_cast<std::uint8_t>(
				(std::min<std::size_t>(literalLength, 15) << 4) | (matchLength >= MinMatch ? std::min<std::size_t>(matchCode, 15) : 0));
			out.push_back(static_cast<std::byte>(token));

			if (literalLength >= 15)
			{
				WriteLength(out, literalLength - 15);
			}

			const auto* begin = reinterpret_cast<const std::byte*>(literals);
			out.insert(out.end(), begin, begin + literalLength);

			if (matchLength < MinMatch)
			{
				return; // The last sequence: literals only.
			}

			out.push_back(static_cast<std::byte>(offset & 0xFF));
			out.push_back(static_cast<std::byte>(offset >> 8));

			if (matchCode >= 15)
			{
				WriteLength(out, matchCode - 15);
			}
		}

	} // namespace

	std::vector<std::byte> LzCompress(std::span<const std::byte> input)
	{
		std::vector<std::byte> out;
		out.reserve(input.size() / 2 + 16);
		const auto* data = reinterpret_cast<const std::uint8_t*>(input.data());
		const std::size_t size = input.size();
		std::size_t anchor = 0;

		if (size > MatchSafety)
		{
			std::vector<std::uint32_t> table(std::size_t(1) << HashBits, 0xFFFFFFFFu);
			const std::size_t limit = size - MatchSafety;
			std::size_t i = 0;

			while (i < limit)
			{
				const std::uint32_t sequence = Read32(data + i);
				const std::uint32_t h = Hash(sequence);
				const std::uint32_t candidate = table[h];
				table[h] = static_cast<std::uint32_t>(i);

				if (candidate == 0xFFFFFFFFu || i - candidate > MaxOffset || Read32(data + candidate) != sequence)
				{
					++i;
					continue;
				}

				// Extend the match (it must leave LastLiterals bytes).
				std::size_t length = MinMatch;
				const std::size_t maxLength = size - LastLiterals - i;

				while (length < maxLength && data[candidate + length] == data[i + length])
				{
					++length;
				}

				WriteSequence(out, data + anchor, i - anchor, i - candidate, length);

				// Index a couple of positions inside the match so the next search sees them.
				for (std::size_t k = i + 1; k < i + length && k < limit; k += (length > 32 ? length / 8 : 1))
				{
					table[Hash(Read32(data + k))] = static_cast<std::uint32_t>(k);
				}

				i += length;
				anchor = i;
			}
		}

		WriteSequence(out, data + anchor, size - anchor, 0, 0);
		return out;
	}

	bool LzDecompress(std::span<const std::byte> input, std::span<std::byte> output)
	{
		const auto* in = reinterpret_cast<const std::uint8_t*>(input.data());
		const auto* inEnd = in + input.size();
		auto* out = reinterpret_cast<std::uint8_t*>(output.data());
		auto* const outBegin = out;
		auto* const outEnd = out + output.size();

		const auto readLength = [&](std::size_t& length) -> bool
		{
			std::uint8_t next = 255;

			while (next == 255)
			{
				if (in >= inEnd)
				{
					return false;
				}

				next = *in++;
				length += next;
			}

			return true;
		};

		while (in < inEnd)
		{
			const std::uint8_t token = *in++;
			std::size_t literals = token >> 4;

			if (literals == 15 && !readLength(literals))
			{
				return false;
			}

			if (literals > std::size_t(inEnd - in) || literals > std::size_t(outEnd - out))
			{
				return false;
			}

			// A fixed size is a single move; most runs are this short.
			if (literals <= 16 && inEnd - in >= 16 && outEnd - out >= 16)
			{
				std::memcpy(out, in, 16);
			}
			else
			{
				std::memcpy(out, in, literals);
			}

			in += literals;
			out += literals;

			if (in == inEnd)
			{
				break; // The last sequence has no match.
			}

			if (inEnd - in < 2)
			{
				return false;
			}

			const std::size_t offset = std::size_t(in[0]) | (std::size_t(in[1]) << 8);
			in += 2;
			std::size_t match = token & 15;

			if (match == 15 && !readLength(match))
			{
				return false;
			}

			match += MinMatch;

			if (offset == 0 || offset > std::size_t(out - outBegin) || match > std::size_t(outEnd - out))
			{
				return false;
			}

			const std::uint8_t* from = out - offset;

			// Whole steps that end past the match, where the output goes on: what they write too much is
			// written again. A step must not be longer than the offset, or it would read its own output.
			if (offset >= 16 && std::size_t(outEnd - out) >= match + 16)
			{
				for (std::size_t k = 0; k < match; k += 16)
				{
					std::memcpy(out + k, from + k, 16);
				}
			}
			else if (offset >= 8 && std::size_t(outEnd - out) >= match + 8)
			{
				for (std::size_t k = 0; k < match; k += 8)
				{
					std::memcpy(out + k, from + k, 8);
				}
			}
			else
			{
				// Byte by byte: matches may overlap their own output (runs).
				for (std::size_t k = 0; k < match; ++k)
				{
					out[k] = from[k];
				}
			}

			out += match;
		}

		return out == outEnd;
	}

} // namespace Swim::IO
