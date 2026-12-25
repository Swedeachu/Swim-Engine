#include "Engine/IO/Lz.h"
#include "Engine/IO/Pack.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace
{

	std::vector<std::byte> Bytes(const std::string& text)
	{
		const auto* data = reinterpret_cast<const std::byte*>(text.data());
		return { data, data + text.size() };
	}

} // namespace

SWIM_TEST("IO.Pack", "LzRoundTripsAndRejectsCorruptInput")
{
	std::string text;

	for (int i = 0; i < 2000; ++i)
	{
		text += "{ \"name\": \"binding" + std::to_string(i % 37) + "\", \"space\": " + std::to_string(i % 5) + " },\n";
	}

	text += "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa end";
	const auto input = Bytes(text);
	const auto packed = Swim::IO::LzCompress(input);
	SWIM_CHECK(packed.size() * 4 < input.size());
	std::vector<std::byte> output(input.size());
	SWIM_REQUIRE(Swim::IO::LzDecompress(packed, output));
	SWIM_CHECK(output == input);

	for (const std::string& small : { std::string(), std::string("x"), std::string("abcdefghijklmnop") })
	{
		const auto bytes = Bytes(small);
		std::vector<std::byte> back(bytes.size());
		SWIM_CHECK(Swim::IO::LzDecompress(Swim::IO::LzCompress(bytes), back));
		SWIM_CHECK(back == bytes);
	}

	auto broken = packed;
	broken.resize(broken.size() / 2);
	SWIM_CHECK(!Swim::IO::LzDecompress(broken, output));
}

// Copies go in whole steps where they may: matches nearer than a step, and those that end with the output.
SWIM_TEST("IO.Pack", "LzUnpacksRunsOfEveryDistanceAndLength")
{
	for (std::size_t distance = 1; distance <= 40; ++distance)
	{
		for (std::size_t length = 4; length <= 70; length += 3)
		{
			for (const std::size_t tail : { 0u, 1u, 7u, 16u, 33u })
			{
				std::vector<std::byte> input;
				std::uint32_t random = 12345u + static_cast<std::uint32_t>(distance);
				const auto next = [&]
				{
					random = random * 1664525u + 1013904223u;
					return static_cast<std::byte>(random >> 24);
				};

				for (std::size_t i = 0; i < distance; ++i)
				{
					input.push_back(next());
				}

				for (std::size_t i = 0; i < length; ++i)
				{
					input.push_back(input[input.size() - distance]);
				}

				for (std::size_t i = 0; i < tail; ++i)
				{
					input.push_back(next());
				}

				// Room behind it that must stay as it is.
				std::vector<std::byte> output(input.size() + 32, std::byte{ 0xCD });
				SWIM_REQUIRE(Swim::IO::LzDecompress(Swim::IO::LzCompress(input), std::span(output).first(input.size())));
				SWIM_REQUIRE(std::equal(input.begin(), input.end(), output.begin()));
				SWIM_REQUIRE(std::all_of(output.begin() + static_cast<std::ptrdiff_t>(input.size()), output.end(), [](std::byte b) { return b == std::byte{ 0xCD }; }));
			}
		}
	}
}

SWIM_TEST("IO.Pack", "ManyThreadsReadOneFileAtOnce")
{
	Swim::IO::PackWriter writer;
	std::vector<std::vector<std::byte>> contents;

	for (int i = 0; i < 60; ++i)
	{
		std::string text;

		for (int line = 0; line < 200 + i * 40; ++line)
		{
			text += "entry " + std::to_string(i) + " line " + std::to_string(line % 50) + "\n";
		}

		contents.push_back(Bytes(text));
		writer.Add("Files/" + std::to_string(i), contents.back(), i % 3 != 0);
	}

	const auto path = std::filesystem::temp_directory_path() / "swim-pack-threads-test.swpk";
	{
		const auto pack = writer.Build();
		std::ofstream file(path, std::ios::binary);
		file.write(reinterpret_cast<const char*>(pack.data()), static_cast<std::streamsize>(pack.size()));
	}
	auto pack = Swim::IO::PackReader::FromFile(path);
	SWIM_REQUIRE(pack != nullptr);
	std::atomic<int> wrong = 0;
	std::vector<std::thread> threads;

	for (int t = 0; t < 8; ++t)
	{
		threads.emplace_back(
			[&, t]
			{
				for (int i = 0; i < 240; ++i)
				{
					const auto which = static_cast<std::size_t>((i * 7 + t * 11) % 60);
					const auto data = pack->Open("Files/" + std::to_string(which));
					wrong += data && std::equal(data->Bytes.begin(), data->Bytes.end(), contents[which].begin(), contents[which].end()) ? 0 : 1;
				}
			});
	}

	for (auto& thread : threads)
	{
		thread.join();
	}

	SWIM_CHECK_EQUAL(wrong.load(), 0);
	// Stored as it is: where it lies in the file, without a copy.
	SWIM_CHECK(pack->Open("Files/0")->Unpacked == nullptr);
	pack.reset();
	std::error_code ignored;
	SWIM_CHECK(std::filesystem::remove(path, ignored));
}

SWIM_TEST("IO.Pack", "PacksReadFromMemoryFilesAndMounts")
{
	Swim::IO::PackWriter writer;
	const auto json = Bytes(std::string(4000, ' ') + "{}");
	const auto code = Bytes("\x03\x02\x23\x07 not compressible");
	writer.Add("Shaders/Runtime/Probe.reflection.json", json);
	writer.Add("Shaders/Runtime/Probe.spv", code, false);
	const auto pack = writer.Build();

	const auto memory = Swim::IO::PackReader::FromMemory(pack, "test");
	SWIM_REQUIRE(memory != nullptr);
	SWIM_CHECK_EQUAL(memory->GetEntries().size(), 2u);
	SWIM_CHECK(memory->Find("Shaders/Runtime/Probe.reflection.json")->Codec == Swim::IO::PackCodec::Lz);
	SWIM_CHECK(*memory->Read("Shaders/Runtime/Probe.reflection.json") == json);
	SWIM_CHECK(!memory->Read("Shaders/Runtime/Missing.spv"));

	const auto path = std::filesystem::temp_directory_path() / "swim-pack-test.swpk";
	{
		std::ofstream file(path, std::ios::binary);
		file.write(reinterpret_cast<const char*>(pack.data()), static_cast<std::streamsize>(pack.size()));
	}
	auto fromFile = Swim::IO::PackReader::FromFile(path);
	SWIM_REQUIRE(fromFile != nullptr);
	SWIM_CHECK(*fromFile->Read("Shaders/Runtime/Probe.spv") == code);

	Swim::IO::MountPack(fromFile);
	SWIM_CHECK(Swim::IO::PacksContain("Shaders/Runtime/Probe.spv"));
	SWIM_CHECK(*Swim::IO::ReadFromPacks("Shaders/Runtime/Probe.reflection.json") == json);
	Swim::IO::UnmountPack(fromFile.get());
	SWIM_CHECK(!Swim::IO::PacksContain("Shaders/Runtime/Probe.spv"));
	fromFile.reset(); // The file is mapped until then.
	std::error_code ignored;
	std::filesystem::remove(path, ignored);

	auto bad = pack;
	bad[0] = std::byte{ 'X' };
	SWIM_CHECK(Swim::IO::PackReader::FromMemory(bad, "bad") == nullptr);
}
