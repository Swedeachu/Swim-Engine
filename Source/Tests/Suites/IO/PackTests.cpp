#include "Engine/IO/Lz.h"
#include "Engine/IO/Pack.h"
#include "Tests/Framework/Test.h"

#include <filesystem>
#include <fstream>
#include <string>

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
	const auto fromFile = Swim::IO::PackReader::FromFile(path);
	SWIM_REQUIRE(fromFile != nullptr);
	SWIM_CHECK(*fromFile->Read("Shaders/Runtime/Probe.spv") == code);

	Swim::IO::MountPack(fromFile);
	SWIM_CHECK(Swim::IO::PacksContain("Shaders/Runtime/Probe.spv"));
	SWIM_CHECK(*Swim::IO::ReadFromPacks("Shaders/Runtime/Probe.reflection.json") == json);
	Swim::IO::UnmountPack(fromFile.get());
	SWIM_CHECK(!Swim::IO::PacksContain("Shaders/Runtime/Probe.spv"));
	std::error_code ignored;
	std::filesystem::remove(path, ignored);

	auto bad = pack;
	bad[0] = std::byte{ 'X' };
	SWIM_CHECK(Swim::IO::PackReader::FromMemory(bad, "bad") == nullptr);
}
