#pragma once

#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Systems/Renderer/RHI/RhiRayTracing.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

// Cinema: the engine's offline renderer (SwimCinema). Scenes are source code; everything runs
// headless. See docs/Cinema.md.
namespace Cinema
{

	namespace Rhi = Swim::Rhi;

	// Named storage buffers and compute programs in one queue, run one after another: each dispatch
	// sees what the ones before it wrote. A program's buffers are found by their shader names.
	class Gpu
	{

	  public:
		Gpu(const std::filesystem::path& shaderDirectory, bool validation);

		~Gpu();

		Gpu(const Gpu&) = delete;

		Gpu& operator=(const Gpu&) = delete;

		// Replaces a buffer of that name.
		void Create(const std::string& name, std::uint64_t bytes, bool geometry = false);

		bool Has(const std::string& name) const { return buffers.contains(name); }

		void Release(const std::string& name);

		void Write(const std::string& name, std::span<const std::byte> data, std::uint64_t offset = 0);

		template <typename T> void Write(const std::string& name, const std::vector<T>& data, std::uint64_t offset = 0)
		{
			Write(name, std::as_bytes(std::span(data)), offset);
		}

		// Submits what was recorded, waits and copies the bytes out.
		void Read(const std::string& name, std::span<std::byte> out, std::uint64_t offset = 0);

		// What a program calls `binding` is the buffer `name` until bound again.
		void Alias(const std::string& binding, const std::string& name) { aliases[binding] = name; }

		void Dispatch(const std::string& program, std::array<std::uint32_t, 3> groups, std::array<std::uint32_t, 4> push = {});

		// A bottom-level structure over tightly packed vertices (position first) in a geometry buffer.
		void BuildBlas(const std::string& name, const std::string& vertices, std::uint32_t stride, std::uint32_t vertexCount, const std::string& indices,
			std::uint32_t indexCount, bool fast);

		struct Instance
		{
			std::string Blas;
			std::uint32_t Mask = 1;
			bool Opaque = true;
		};

		// The scene the programs trace; instance ids count up in this order.
		void BuildTlas(std::span<const Instance> instances);

		void Submit();

	  private:
		struct Entry
		{
			std::unique_ptr<Rhi::Buffer> Buffer;
			bool Used = false;
		};

		struct Program
		{
			Engine::RuntimeComputeProgram Compiled;
			std::unique_ptr<Rhi::DescriptorTable> Table;
			std::vector<std::uint64_t> Bound;
		};

		Rhi::CommandList& List();

		Entry& Find(const std::string& name);

		Rhi::Buffer& Scratch(std::uint64_t bytes);

		Swim::Platform::PlatformSystem platform; // Loads the graphics library; no window.
		std::unique_ptr<Engine::RenderDevice> device;
		std::unique_ptr<Engine::ShaderLibrary> shaders;
		std::map<std::string, Entry> buffers;
		std::map<std::string, std::string> aliases;
		std::map<std::string, Program> programs;
		std::map<std::string, std::unique_ptr<Rhi::AccelerationStructure>> blas;
		std::unique_ptr<Rhi::AccelerationStructure> tlas;
		std::unique_ptr<Rhi::Buffer> instanceBuffer;
		std::unique_ptr<Rhi::Buffer> scratch;
		std::unique_ptr<Rhi::CommandPool> pool;
		std::unique_ptr<Rhi::CommandList> list;
		std::unique_ptr<Rhi::Fence> fence;
		std::vector<std::unique_ptr<Rhi::RhiObject>> retired; // Until the next Submit.
		bool recording = false;
	};

} // namespace Cinema
