#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Swim::Platform
{
	class FileSystem;
}

namespace Engine
{

	// Where slangc and its outputs live (DevPaths.cfg SlangCompiler, DxcDirectory, DxilProfile).
	struct ShaderCompileSettings
	{
		std::filesystem::path Compiler;	 // slangc.
		std::filesystem::path CacheRoot; // Compiled artifacts, by content hash.
		// Set for a backend that runs DXIL: also builds the program's DXIL and register
		// reflection, as the build does.
		std::filesystem::path DxcDirectory;
		std::string DxilProfile = "sm_6_8";
	};

	// One runtime program to compile with the build's slangc command line.
	struct ShaderCompileJob
	{
		std::string Name;
		std::filesystem::path Source;
		std::string Entry; // Empty: every entry point.
		std::vector<std::string> Includes;
		std::vector<std::string> Defines;
		// The source and everything it includes; replaced from the compile's depfile.
		std::vector<std::filesystem::path> Files;
	};

	struct ShaderCompileResult
	{
		bool Compiled = false;
		std::filesystem::path Bytecode; // .spv, or .dxil with DxcDirectory set.
		std::filesystem::path Reflection;
		std::string Log; // The compiler's output on failure.
	};

	// Compiles a program in a child process (blocking; any thread). Results are cached by a
	// hash of the command line and every input file, so an earlier version comes back at once.
	ShaderCompileResult CompileShaderProgram(const ShaderCompileSettings& settings, ShaderCompileJob& job);

	// A make-style depfile's dependencies.
	std::vector<std::filesystem::path> ReadShaderDepfile(const std::filesystem::path& path);

	// The shader compiler for this process: DevPaths.cfg in development builds (the build's
	// pinned slangc and DXC), else the copy the build deployed beside the executable
	// (<exe>/ShaderCompiler: slangc, its libraries, dxcompiler and dxil). Compiler is empty
	// when neither exists. DxcDirectory is filled only when dxil is set (backends that run DXIL).
	ShaderCompileSettings FindShaderCompiler(const Swim::Platform::FileSystem& files, bool dxil);

} // namespace Engine
