#pragma once
// The shipped shader path: programs read from a mounted pack (Engine/IO/Pack.h), with no
// shader folder. Packs a few programs of the staged runtime set in memory, mounts the pack,
// and loads them through a ShaderLibrary that has no root.
#include "Engine/IO/Pack.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"
#include "Tests/Framework/Test.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace Swim::Testing
{

	inline void CheckProgramsLoadFromPack(
		Rhi::Device& device, const std::filesystem::path& root, const std::vector<std::string>& computeNames)
	{
		IO::PackWriter writer;

		for (const auto& name : computeNames)
		{
			for (const char* suffix : { ".spv", ".dxil", ".reflection.json", ".dxil.reflection.json" })
			{
				std::ifstream stream(root / (name + suffix), std::ios::binary);

				if (stream)
				{
					const std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
					writer.Add("Shaders/Runtime/" + name + suffix, { reinterpret_cast<const std::byte*>(bytes.data()), bytes.size() });
				}
			}
		}

		const auto blob = writer.Build();
		const auto pack = IO::PackReader::FromMemory(blob, "test shaders");
		SWIM_REQUIRE(pack != nullptr);
		IO::MountPack(pack);
		Engine::ShaderLibrary packed(device, {});

		for (const auto& name : computeNames)
		{
			SWIM_CHECK_MESSAGE(packed.Contains(name), name);

			try
			{
				SWIM_CHECK_MESSAGE(packed.LoadCompute(name).Pipeline != nullptr, name);
			}
			catch (const std::exception& error)
			{
				SWIM_CHECK_MESSAGE(false, name + " from a pack: " + error.what());
			}
		}

		IO::UnmountPack(pack.get());
	}

} // namespace Swim::Testing
