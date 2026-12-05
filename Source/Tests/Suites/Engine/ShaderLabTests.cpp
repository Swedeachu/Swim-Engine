#include "Engine/Systems/ShaderLab/ShaderLab.h"
#include "Tests/Framework/Test.h"
#include "Tools/ShaderCompiler/ShaderLabParams.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <string>
#include <thread>

namespace
{

	namespace fs = std::filesystem;

	// slangc from the build's DevPaths.cfg; empty when there is none.
	fs::path FindSlangc()
	{
		for (const auto& folder : { fs::current_path(), fs::current_path() / "build" / "windows-release" })
		{
			std::ifstream file(folder / "DevPaths.cfg");

			for (std::string line; std::getline(file, line);)
			{
				if (line.starts_with("SlangCompiler="))
				{
					std::error_code error;
					const fs::path path = line.substr(14);
					return fs::is_regular_file(path, error) ? path : fs::path();
				}
			}
		}

		return {};
	}

	Swim::Replay::ShaderStatus WriteAndWait(Engine::ShaderLab& lab, std::string_view id, std::string_view source)
	{
		std::promise<Swim::Replay::ShaderStatus> result;
		auto future = result.get_future();
		lab.Write(id, source);
		lab.WhenCompiled(id,
			[&](const Swim::Replay::ShaderStatus& status)
			{
				result.set_value(status);
			});

		while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready)
		{
			lab.Update();
		}

		return future.get();
	}

} // namespace

SWIM_TEST("Engine.ShaderLab", "ReflectsAnnotatedParametersAndHotSwapsKeepingTheLastGoodVersion")
{
	// Reflection: the parameter struct's annotated fields, with offsets and metadata.
	const auto layout =
		Swim::ShaderCompiler::FindShaderLabParams(R"({"parameters":[{"name":"LabParams","binding":{"kind":"descriptorTableSlot","index":1},
		"type":{"kind":"resource","baseShape":"structuredBuffer","resultType":{"kind":"struct","name":"Params","fields":[
		{"name":"amount","type":{"kind":"scalar","scalarType":"float32"},"binding":{"kind":"uniform","offset":0,"size":4},
			"userAttribs":[{"name":"Param","arguments":["amount","Amount",0,2,1]},{"name":"Alias","arguments":["strength"]}]},
		{"name":"tint","type":{"kind":"vector","elementCount":3,"elementType":{"kind":"scalar","scalarType":"float32"}},"binding":{"kind":"uniform","offset":16,"size":12},
			"userAttribs":[{"name":"Color","arguments":["tint","Tint",1,0.5,0.25]}]},
		{"name":"pattern","type":{"kind":"scalar","scalarType":"uint32"},"binding":{"kind":"uniform","offset":28,"size":4},
			"userAttribs":[{"name":"Choice","arguments":["pattern","Pattern","Dots|Lines",1]}]}
		]}}}]})");
	SWIM_REQUIRE_EQUAL(layout.Params.size(), std::size_t(3));
	SWIM_CHECK_EQUAL(layout.Params[0].Id, std::string("amount"));
	SWIM_CHECK_NEAR(layout.Params[0].Max, 2.0, 1e-9);
	SWIM_CHECK_EQUAL(layout.Params[0].Aliases.size(), std::size_t(1));
	SWIM_CHECK(layout.Params[1].Kind == Swim::ShaderCompiler::ShaderLabParamKind::Color);
	SWIM_CHECK_EQUAL(layout.Params[1].Offset, 16u);
	SWIM_CHECK_EQUAL(layout.Params[1].Components, 3u);
	SWIM_CHECK(layout.Params[2].Kind == Swim::ShaderCompiler::ShaderLabParamKind::Enum);
	SWIM_CHECK_EQUAL(layout.Params[2].Options.size(), std::size_t(2));

	// Hot swap with the build's slangc: compile, break (errors with a line, the last good
	// version stays), fix (a new version).
	const auto slangc = FindSlangc();

	if (slangc.empty())
	{
		std::cout << "[ShaderLab] no slangc (DevPaths.cfg); hot swap skipped\n";
		return;
	}

	const auto root = fs::temp_directory_path() / "shader-lab-test";
	std::error_code error;
	fs::remove_all(root / "shaders", error);
	Engine::ShaderLabDesc desc;
	desc.Compiler.Compiler = slangc;
	desc.Compiler.CacheRoot = root / "cache";
	desc.Folder = root / "shaders";
	desc.PollSeconds = 0.05;
	Engine::ShaderLab lab(desc);
	SWIM_REQUIRE(lab.IsActive());
	lab.Create({ .Id = "look", .Name = "Look", .Kind = Swim::Replay::ShaderKind::Screen });
	const auto source = lab.Read("look");
	SWIM_REQUIRE(!source.empty());

	auto status = WriteAndWait(lab, "look", source);
	SWIM_REQUIRE_MESSAGE(status.Errors.empty(), status.Errors.empty() ? "" : status.Errors[0].Message);
	SWIM_CHECK_EQUAL(status.Version, std::uint64_t(1));
	SWIM_CHECK(!status.Params.empty());
	SWIM_CHECK(!lab.PackParams("look", { { "amount", 0.5f } }).empty());

	status = WriteAndWait(lab, "look", source + "\nfloat Broken() { return undefinedThing; }\n");
	SWIM_REQUIRE(!status.Errors.empty());
	SWIM_CHECK(status.Errors[0].Line > 0 && status.Errors[0].Column > 0);
	SWIM_CHECK_EQUAL(status.Version, std::uint64_t(1));

	// A save that compiles to the same program is no new version; a changed default is.
	status = WriteAndWait(lab, "look", source + "\n// fixed\n");
	SWIM_CHECK(status.Errors.empty());
	SWIM_CHECK_EQUAL(status.Version, std::uint64_t(1));
	auto changed = source;
	const std::string_view from = "[Param(\"amount\", \"Amount\", 0, 1, 1)]";
	const auto at = changed.find(from);
	SWIM_REQUIRE(at != std::string::npos);
	changed.replace(at, from.size(), "[Param(\"amount\", \"Amount\", 0, 1, 0.5)]");
	status = WriteAndWait(lab, "look", changed);
	SWIM_CHECK(status.Errors.empty());
	SWIM_CHECK_EQUAL(status.Version, std::uint64_t(2));
	SWIM_REQUIRE(!status.Params.empty());
	SWIM_CHECK_NEAR(status.Params[0].Default[0], 0.5f, 1e-6f);
}
