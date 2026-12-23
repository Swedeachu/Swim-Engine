#include "Tools/Cinema/CinemaGpu.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace Cinema
{

	namespace
	{

		constexpr auto Working = Rhi::ResourceState::ShaderRead | Rhi::ResourceState::ShaderWrite;

	} // namespace

	Gpu::Gpu(const std::filesystem::path& shaderDirectory, bool validation)
	{
		Swim::Platform::PlatformDesc platformDesc;
		platformDesc.Headless = true;

		if (!platform.Initialize(platformDesc))
		{
			throw std::runtime_error("Cinema: the platform layer did not start");
		}

		Engine::RenderDeviceDesc desc;
		desc.Width = desc.Height = 64;
		desc.Upscalers = false;
		desc.Validation = validation;
		device = std::make_unique<Engine::RenderDevice>(desc);
		auto& d = device->GetDevice();

		if (!d.GetRayTracing())
		{
			throw std::runtime_error("Cinema needs a GPU with ray queries");
		}

		shaders = std::make_unique<Engine::ShaderLibrary>(d, shaderDirectory);
		pool = d.CreateCommandPool(Rhi::QueueType::Graphics);
		list = pool->CreateCommandList();
		fence = d.CreateFence();
	}

	Gpu::~Gpu()
	{
		device->GetDevice().WaitIdle();
	}

	Rhi::CommandList& Gpu::List()
	{
		if (!recording)
		{
			list->Begin();
			recording = true;
		}

		return *list;
	}

	void Gpu::Submit()
	{
		if (recording)
		{
			list->End();
			Rhi::CommandList* lists[] = { list.get() };
			Rhi::SubmitDesc submit;
			submit.CommandLists = lists;
			submit.CompletionFence = fence.get();
			device->GetDevice().GetQueue(Rhi::QueueType::Graphics).Submit(submit);
			fence->Wait();
			fence->Reset();
			pool->Reset();
			recording = false;
		}

		retired.clear();
	}

	void Gpu::Create(const std::string& name, std::uint64_t bytes, bool geometry)
	{
		Release(name);
		auto usage = Rhi::BufferUsage::Storage | Rhi::BufferUsage::TransferSource | Rhi::BufferUsage::TransferDestination;

		if (geometry)
		{
			usage = usage | Rhi::BufferUsage::ShaderDeviceAddress | Rhi::BufferUsage::AccelerationStructureBuildInput;
		}

		Entry entry;
		entry.Buffer = device->GetDevice().CreateBuffer({ std::max<std::uint64_t>((bytes + 15) & ~15ull, 16), usage, Rhi::MemoryPreference::DeviceLocal, name });

		if (!entry.Buffer)
		{
			throw std::runtime_error("Cinema: no memory for " + name);
		}

		buffers[name] = std::move(entry);
	}

	void Gpu::Release(const std::string& name)
	{
		if (const auto found = buffers.find(name); found != buffers.end())
		{
			retired.push_back(std::move(found->second.Buffer));
			buffers.erase(found);
		}
	}

	Gpu::Entry& Gpu::Find(const std::string& name)
	{
		const auto alias = aliases.find(name);
		const auto found = buffers.find(alias != aliases.end() ? alias->second : name);

		if (found == buffers.end())
		{
			throw std::runtime_error("Cinema: no buffer " + name);
		}

		if (!found->second.Used)
		{
			found->second.Used = true;
			List().Transition(*found->second.Buffer, Rhi::ResourceState::Undefined, Working);
		}

		return found->second;
	}

	void Gpu::Write(const std::string& name, std::span<const std::byte> data, std::uint64_t offset)
	{
		if (data.empty())
		{
			return;
		}

		auto& target = *Find(name).Buffer;
		auto staging = device->GetDevice().CreateBuffer({ data.size(), Rhi::BufferUsage::TransferSource, Rhi::MemoryPreference::CpuToGpu, "Cinema upload" });
		staging->Write(0, data);
		auto& commands = List();
		commands.Transition(target, Working, Rhi::ResourceState::CopyDestination);
		commands.CopyBuffer(*staging, target, { 0, offset, data.size() });
		commands.Transition(target, Rhi::ResourceState::CopyDestination, Working);
		retired.push_back(std::move(staging));
	}

	void Gpu::Read(const std::string& name, std::span<std::byte> out, std::uint64_t offset)
	{
		if (out.empty())
		{
			return;
		}

		auto& source = *Find(name).Buffer;
		auto readback = device->GetDevice().CreateBuffer({ out.size(), Rhi::BufferUsage::TransferDestination, Rhi::MemoryPreference::GpuToCpu, "Cinema readback" });
		auto& commands = List();
		commands.Transition(source, Working, Rhi::ResourceState::CopySource);
		commands.CopyBuffer(source, *readback, { offset, 0, out.size() });
		commands.Transition(source, Rhi::ResourceState::CopySource, Working);
		commands.Transition(*readback, Rhi::ResourceState::CopyDestination, Rhi::ResourceState::HostRead);
		Submit();
		readback->Read(0, out);
	}

	void Gpu::Dispatch(const std::string& name, std::array<std::uint32_t, 3> groups, std::array<std::uint32_t, 4> push)
	{
		auto& program = programs[name];

		if (!program.Compiled.Pipeline)
		{
			program.Compiled = shaders->LoadCompute(name);
		}

		std::vector<Rhi::DescriptorWrite> writes;
		std::vector<std::uint64_t> bound;
		std::vector<Rhi::Buffer*> used;

		for (const auto& binding : program.Compiled.Bindings)
		{
			Rhi::DescriptorWrite write;
			write.Binding = binding.Binding;

			if (binding.Type == Rhi::DescriptorType::AccelerationStructure)
			{
				write.AccelerationStructureResource = tlas.get();
				bound.push_back(tlas ? tlas->GetCreationId() : 0);
			}
			else
			{
				write.BufferResource = Find(binding.Name).Buffer.get();
				bound.push_back(write.BufferResource->GetCreationId());
				used.push_back(write.BufferResource);
			}

			writes.push_back(write);
		}

		if (!program.Table || program.Bound != bound)
		{
			if (program.Table)
			{
				retired.push_back(std::move(program.Table));
			}

			program.Table = device->GetDevice().CreateDescriptorTable({ program.Compiled.Layout.get(), program.Compiled.Space, 0, name });
			program.Table->Write(writes);
			program.Bound = bound;
		}

		auto& commands = List();
		commands.BindComputePipeline(*program.Compiled.Pipeline);
		commands.BindDescriptorTable(program.Compiled.Space, *program.Table);

		if (!program.Compiled.Program->GetInterface().PushConstants.empty())
		{
			commands.PushConstants(Rhi::ShaderStageMask::Compute, 0, std::as_bytes(std::span(push)));
		}

		commands.Dispatch(groups[0], groups[1], groups[2]);
		std::vector<Rhi::CommandList::BufferBarrier> barriers;

		for (auto* buffer : used)
		{
			barriers.push_back({ buffer, Working, Working, Rhi::ShaderStageMask::Compute, Rhi::ShaderStageMask::Compute });
		}

		commands.Transitions(barriers, {});
	}

	Rhi::Buffer& Gpu::Scratch(std::uint64_t bytes)
	{
		if (!scratch || scratch->GetDesc().Size < bytes)
		{
			if (scratch)
			{
				retired.push_back(std::move(scratch));
			}

			scratch = device->GetDevice().CreateBuffer({ (bytes + bytes / 4 + 65535) & ~65535ull, Rhi::BufferUsage::Storage | Rhi::BufferUsage::ShaderDeviceAddress,
				Rhi::MemoryPreference::DeviceLocal, "Cinema scratch" });
			List().Transition(*scratch, Rhi::ResourceState::Undefined, Rhi::ResourceState::ShaderWrite);
		}
		else
		{
			List().Transition(*scratch, Rhi::ResourceState::ShaderWrite, Rhi::ResourceState::ShaderWrite);
		}

		return *scratch;
	}

	void Gpu::BuildBlas(const std::string& name, const std::string& vertices, std::uint32_t stride, std::uint32_t vertexCount, const std::string& indices,
		std::uint32_t indexCount, bool fast)
	{
		auto& rt = *device->GetDevice().GetRayTracing();
		auto& vertexBuffer = *Find(vertices).Buffer;
		auto& indexBuffer = *Find(indices).Buffer;
		Rhi::TriangleGeometryDesc triangles;
		triangles.Vertices = &vertexBuffer;
		triangles.VertexStride = stride;
		triangles.VertexCount = vertexCount;
		triangles.Indices = &indexBuffer;
		triangles.IndexCount = indexCount;
		Rhi::AccelerationStructureBuildInputs inputs;
		inputs.Flags = fast ? Rhi::AccelerationStructureBuildFlags::PreferFastBuild : Rhi::AccelerationStructureBuildFlags::PreferFastTrace;
		inputs.Triangles = { &triangles, 1 };
		const auto sizes = rt.GetAccelerationStructureSizes(inputs);
		auto& slot = blas[name];

		if (!slot || slot->GetDesc().Size < sizes.Result)
		{
			if (slot)
			{
				retired.push_back(std::move(slot));
			}

			slot = rt.CreateAccelerationStructure({ Rhi::AccelerationStructureType::BottomLevel, sizes.Result + sizes.Result / 8, "Cinema BLAS" });
		}

		auto& work = Scratch(sizes.BuildScratch);
		auto& commands = List();
		commands.Transition(vertexBuffer, Working, Rhi::ResourceState::ShaderRead);
		commands.Transition(indexBuffer, Working, Rhi::ResourceState::ShaderRead);
		const Rhi::AccelerationStructureBuild build{ &inputs, slot.get(), nullptr, &work, 0 };
		rt.BuildAccelerationStructures(commands, { &build, 1 });
		commands.Transition(vertexBuffer, Rhi::ResourceState::ShaderRead, Working);
		commands.Transition(indexBuffer, Rhi::ResourceState::ShaderRead, Working);
	}

	void Gpu::BuildTlas(std::span<const Instance> instances)
	{
		auto& rt = *device->GetDevice().GetRayTracing();
		std::vector<Rhi::AccelerationStructureInstance> records;

		for (const auto& instance : instances)
		{
			Rhi::AccelerationStructureInstance record;
			record.Transform[0][0] = record.Transform[1][1] = record.Transform[2][2] = 1.0f;
			record.InstanceId = static_cast<std::uint32_t>(records.size());
			record.Mask = instance.Mask;
			record.Flags = static_cast<std::uint32_t>(Rhi::AccelerationStructureInstanceFlags::CullDisable) |
						   static_cast<std::uint32_t>(instance.Opaque ? Rhi::AccelerationStructureInstanceFlags::ForceOpaque : Rhi::AccelerationStructureInstanceFlags::ForceNonOpaque);
			record.AccelerationStructure = blas.at(instance.Blas)->GetGpuAddress();
			records.push_back(record);
		}

		if (instanceBuffer)
		{
			retired.push_back(std::move(instanceBuffer));
		}

		instanceBuffer = device->GetDevice().CreateBuffer({ records.size() * sizeof(records[0]),
			Rhi::BufferUsage::Storage | Rhi::BufferUsage::ShaderDeviceAddress | Rhi::BufferUsage::AccelerationStructureBuildInput, Rhi::MemoryPreference::CpuToGpu,
			"Cinema instances" });
		instanceBuffer->Write(0, std::as_bytes(std::span(records)));
		Rhi::AccelerationStructureBuildInputs inputs;
		inputs.Type = Rhi::AccelerationStructureType::TopLevel;
		inputs.Instances = instanceBuffer.get();
		inputs.InstanceCount = static_cast<std::uint32_t>(records.size());
		const auto sizes = rt.GetAccelerationStructureSizes(inputs);

		if (tlas)
		{
			retired.push_back(std::move(tlas));
		}

		tlas = rt.CreateAccelerationStructure({ Rhi::AccelerationStructureType::TopLevel, sizes.Result, "Cinema TLAS" });
		const Rhi::AccelerationStructureBuild build{ &inputs, tlas.get(), nullptr, &Scratch(sizes.BuildScratch), 0 };
		rt.BuildAccelerationStructures(List(), { &build, 1 });
	}

} // namespace Cinema
