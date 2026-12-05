#include "Engine/Runtime/ShaderCompile.h"

#include "Engine/Platform/FileSystem.h"
#include "Engine/Platform/Process.h"
#include "Tools/ShaderCompiler/ShaderNativeBindings.h"
#include "Tools/ShaderCompiler/ShaderReflection.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace Engine
{

	namespace
	{

		namespace fs = std::filesystem;

		struct Hasher
		{
			std::uint64_t Value = 1469598103934665603ull;

			void Add(const void* data, std::size_t size)
			{
				const auto* bytes = static_cast<const unsigned char*>(data);

				for (std::size_t i = 0; i < size; ++i)
				{
					Value = (Value ^ bytes[i]) * 1099511628211ull;
				}
			}

			void Add(std::string_view text)
			{
				Add(text.data(), text.size());
				Add("\0", 1);
			}

			void AddFile(const fs::path& path)
			{
				Add(path.generic_string());
				std::ifstream file(path, std::ios::binary);
				char buffer[16384];

				while (file)
				{
					file.read(buffer, sizeof(buffer));
					Add(buffer, static_cast<std::size_t>(file.gcount()));
				}
			}
		};

		bool ReadBytes(const fs::path& path, std::string& bytes)
		{
			std::ifstream file(path, std::ios::binary);
			bytes.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
			return static_cast<bool>(file) || file.eof();
		}

		bool WriteBytes(const fs::path& path, std::string_view bytes)
		{
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
			return static_cast<bool>(file);
		}

		// The program as DXIL, as cmake/SlangDxil.cmake builds it: register reflection (and the
		// size queries) from the HLSL target, then one DXIL container per entry point,
		// concatenated. Writes <base>.dxil and <base>.dxil.reflection.json; returns the
		// failure's log, or an empty string.
		std::string CompileDxil(const ShaderCompileSettings& desc, const ShaderCompileJob& program, const fs::path& base)
		{
			std::vector<std::string> common{ desc.Compiler.string(), program.Source.string(), "-lang", "slang", "-profile",
				desc.DxilProfile, "-matrix-layout-column-major", "-preserve-params", "-DSWIM_TARGET_DXIL=1" };

			for (const auto& include : program.Includes)
			{
				common.insert(common.end(), { "-I", include });
			}

			for (const auto& define : program.Defines)
			{
				common.push_back("-D" + define);
			}

			// Before shader model 6.8 the draw base comes from root constants.
			int major = 0;
			int minor = 0;

			if (std::sscanf(desc.DxilProfile.c_str(), "sm_%d_%d", &major, &minor) == 2 && major * 100 + minor < 608)
			{
				common.push_back("-DSWIM_DRAW_BASE_ROOT_CONSTANTS=1");
			}

			std::error_code error;
			const auto tmpRegisters = fs::path(base).concat(".tmp.dxil.json");
			const auto tmpPart = fs::path(base).concat(".tmp.part");
			auto arguments = common;
			arguments.insert(arguments.end(), { "-target", "hlsl", "-reflection-json", tmpRegisters.string() });

			if (!program.Entry.empty())
			{
				arguments.insert(arguments.end(), { "-entry", program.Entry });
			}

			const auto hlsl = Swim::Platform::RunProcess(arguments);
			const auto registers = Swim::ShaderCompiler::LoadSlangReflectionJson(tmpRegisters);

			if (!hlsl.Started || hlsl.ExitCode != 0 || !registers || registers.Reflection.EntryPoints.empty())
			{
				fs::remove(tmpRegisters, error);
				return hlsl.Started ? hlsl.Output + registers.Error : "slangc did not start: " + hlsl.Error;
			}

			std::string bundle;

			for (const auto& entry : registers.Reflection.EntryPoints)
			{
				arguments = common;
				arguments.insert(arguments.end(),
					{ "-target", "dxil", "-dxc-path", desc.DxcDirectory.string(), "-entry", entry.Name, "-o", tmpPart.string() });
				const auto run = Swim::Platform::RunProcess(arguments);
				std::string part;

				if (!run.Started || run.ExitCode != 0 || !ReadBytes(tmpPart, part) || part.empty())
				{
					fs::remove(tmpRegisters, error);
					fs::remove(tmpPart, error);
					return run.Started ? run.Output : "slangc did not start: " + run.Error;
				}

				bundle += part;
				fs::remove(tmpPart, error);
			}

			std::string reflection;
			ReadBytes(tmpRegisters, reflection);
			fs::remove(tmpRegisters, error);
			const auto queries = Swim::ShaderCompiler::FindNativeSizeQueries(hlsl.Output);
			const auto open = reflection.find('{');

			if (!queries.empty() && open != std::string::npos)
			{
				reflection.insert(open + 1, "\"nativeSizeQueries\":" + queries + ",");
			}

			const auto dxil = fs::path(base).concat(".dxil");
			const auto json = fs::path(base).concat(".dxil.reflection.json");
			const auto tmpDxil = fs::path(base).concat(".tmp.dxil");

			if (!WriteBytes(json, reflection) || !WriteBytes(tmpDxil, bundle))
			{
				return "cannot write " + dxil.string();
			}

			fs::rename(tmpDxil, dxil, error);
			return error ? "cannot write " + dxil.string() + ": " + error.message() : std::string();
		}

	} // namespace

	// A make-style depfile: "target: dep dep ...", with '\' escaping the next character
	// (':', ' ', '\') and a backslash-newline continuing the line.
	std::vector<std::filesystem::path> ReadShaderDepfile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		std::vector<std::filesystem::path> files;

		if (!file)
		{
			return files;
		}

		const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		std::string token;
		bool targets = true;

		const auto flush = [&]
		{
			if (!token.empty() && !targets)
			{
				files.emplace_back(std::filesystem::path(token));
			}

			token.clear();
		};

		for (std::size_t i = 0; i < text.size(); ++i)
		{
			const char c = text[i];

			if (c == '\\' && i + 1 < text.size())
			{
				const char next = text[++i];

				if (next == '\n' || next == '\r')
				{
					flush();
				}
				else
				{
					token.push_back(next);
				}
			}
			else if (c == ':' && targets && (i + 1 == text.size() || std::isspace(static_cast<unsigned char>(text[i + 1]))))
			{
				token.clear();
				targets = false;
			}
			else if (std::isspace(static_cast<unsigned char>(c)))
			{
				flush();
			}
			else
			{
				token.push_back(c);
			}
		}

		flush();
		return files;
	}

	ShaderCompileResult CompileShaderProgram(const ShaderCompileSettings& desc, ShaderCompileJob& program)
	{
		ShaderCompileResult result;
		std::vector<std::string> arguments{ desc.Compiler.string(), program.Source.string(), "-lang", "slang", "-target", "spirv",
			"-profile", "spirv_1_5", "-matrix-layout-column-major", "-preserve-params", "-fvk-use-entrypoint-name",
			"-default-image-format-unknown" };

		// Matches the SWIM_SHADER_DEBUG_INFO build option for reloaded programs.
		static const bool debugInfo = []
		{
			const char* value = std::getenv("SWIM_SHADER_DEBUG_INFO");
			return value != nullptr && std::string_view(value) != "0" && std::string_view(value) != "";
		}();

		if (debugInfo)
		{
			arguments.insert(arguments.end(), { "-g2", "-debug-info-include-source" });
		}

		if (!program.Entry.empty())
		{
			arguments.insert(arguments.end(), { "-entry", program.Entry });
		}

		for (const auto& include : program.Includes)
		{
			arguments.insert(arguments.end(), { "-I", include });
		}

		for (const auto& define : program.Defines)
		{
			arguments.push_back("-D" + define);
		}

		Hasher hash;

		for (const auto& argument : arguments)
		{
			hash.Add(argument);
		}

		if (!desc.DxcDirectory.empty())
		{
			hash.Add(desc.DxilProfile);
		}

		for (const auto& file : program.Files)
		{
			hash.AddFile(file);
		}

		char hex[17];
		std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash.Value));
		std::error_code error;
		fs::create_directories(desc.CacheRoot, error);
		const auto base = desc.CacheRoot / (program.Name + "-" + hex);
		const auto spv = fs::path(base).concat(".spv");
		const auto json = fs::path(base).concat(".reflection.json");
		const auto dep = fs::path(base).concat(".d");

		if (!fs::is_regular_file(spv, error) || !fs::is_regular_file(json, error))
		{
			const auto tmpSpv = fs::path(base).concat(".tmp.spv");
			const auto tmpJson = fs::path(base).concat(".tmp.json");
			const auto tmpDep = fs::path(base).concat(".tmp.d");
			arguments.insert(arguments.end(),
				{ "-reflection-json", tmpJson.string(), "-depfile", tmpDep.string(), "-o", tmpSpv.string() });
			const auto run = Swim::Platform::RunProcess(arguments);

			if (!run.Started || run.ExitCode != 0 || !fs::is_regular_file(tmpSpv, error) || !fs::is_regular_file(tmpJson, error))
			{
				result.Log = run.Started ? run.Output : "slangc did not start: " + run.Error;
				fs::remove(tmpSpv, error);
				fs::remove(tmpJson, error);
				fs::remove(tmpDep, error);
				return result;
			}

			fs::rename(tmpDep, dep, error);
			fs::rename(tmpJson, json, error);
			fs::rename(tmpSpv, spv, error);

			if (error)
			{
				result.Log = "cannot write " + spv.string() + ": " + error.message();
				return result;
			}
		}

		if (auto files = ReadShaderDepfile(dep); !files.empty())
		{
			if (std::find(files.begin(), files.end(), program.Source) == files.end())
			{
				files.insert(files.begin(), program.Source);
			}

			program.Files = std::move(files);
		}

		// The DXIL binds with the SPIR-V reflection's interface (its registers matched by name).
		if (!desc.DxcDirectory.empty())
		{
			const auto dxil = fs::path(base).concat(".dxil");

			if (!fs::is_regular_file(dxil, error) || !fs::is_regular_file(fs::path(base).concat(".dxil.reflection.json"), error))
			{
				if (auto log = CompileDxil(desc, program, base); !log.empty())
				{
					result.Log = std::move(log);
					return result;
				}
			}

			result.Compiled = true;
			result.Bytecode = dxil;
			result.Reflection = json;
			return result;
		}

		result.Compiled = true;
		result.Bytecode = spv;
		result.Reflection = json;
		return result;
	}

	ShaderCompileSettings FindShaderCompiler(const Swim::Platform::FileSystem& files, bool dxil)
	{
		ShaderCompileSettings settings;
		settings.CacheRoot = files.GetCacheRoot() / "Shaders";

		if (auto compiler = files.GetDevPath("SlangCompiler"); !compiler.empty())
		{
			settings.Compiler = std::move(compiler);

			if (dxil)
			{
				settings.DxcDirectory = files.GetDevPath("DxcDirectory");

				if (const auto profile = files.GetDevPath("DxilProfile"); !profile.empty())
				{
					settings.DxilProfile = profile.string();
				}
			}
			return settings;
		}

		const auto bundled = files.GetExecutableDirectory() / "ShaderCompiler";
#if defined(_WIN32)
		const auto compiler = bundled / "slangc.exe";
#else
		const auto compiler = bundled / "slangc";
#endif
		std::error_code error;

		if (fs::is_regular_file(compiler, error))
		{
			settings.Compiler = compiler;

			if (dxil && fs::is_regular_file(bundled / "dxcompiler.dll", error))
			{
				settings.DxcDirectory = bundled;
			}
		}
		return settings;
	}

} // namespace Engine
