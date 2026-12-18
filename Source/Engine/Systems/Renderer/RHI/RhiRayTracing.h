#pragma once

#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

#include <cstdint>
#include <span>
#include <string_view>

// Hardware ray tracing: acceleration structures built on the GPU and traced with inline ray
// queries (RayQuery in compute). Available when GraphicsCapabilities::RayQuery is set.
//
// Builds run in the order given; one BuildAccelerationStructures call is one batch whose builds
// may overlap, so each needs its own scratch range. The call ends with a barrier that makes its
// results readable by later builds and by shaders, so a top-level build after the bottom-level
// batch it references needs no barrier of its own.
//
// States expected by a build:
//  - vertex, index and instance inputs: ResourceState::ShaderRead (host-visible buffers need none);
//  - scratch: ResourceState::ShaderWrite, Storage usage, aligned to
//    RayTracingLimits::ScratchAlignment.
namespace Swim::Rhi
{

	enum class AccelerationStructureType : std::uint8_t
	{
		BottomLevel,
		TopLevel
	};

	enum class AccelerationStructureBuildFlags : std::uint32_t
	{
		None = 0,
		AllowUpdate = 1u << 0, // A later build may refit it (same topology, moved vertices).
		AllowCompaction = 1u << 1,
		PreferFastTrace = 1u << 2,
		PreferFastBuild = 1u << 3,
		MinimizeMemory = 1u << 4,
	};

	constexpr AccelerationStructureBuildFlags operator|(AccelerationStructureBuildFlags left, AccelerationStructureBuildFlags right)
	{
		return EnumOr(left, right);
	}

	constexpr bool Has(AccelerationStructureBuildFlags flags, AccelerationStructureBuildFlags flag)
	{
		return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(flag)) != 0;
	}

	struct TriangleGeometryDesc
	{
		const Buffer* Vertices = nullptr; // AccelerationStructureBuildInput usage.
		std::uint64_t VertexOffset = 0;
		std::uint32_t VertexStride = 0;
		std::uint32_t VertexCount = 0;
		Format VertexFormat = Format::RGB32Float; // Position at the start of each vertex.
		const Buffer* Indices = nullptr; // Null: non-indexed triangles.
		std::uint64_t IndexOffset = 0;
		IndexType IndexFormat = IndexType::Uint32;
		std::uint32_t IndexCount = 0;
		// Opaque geometry never runs candidate (alpha-test) processing in ray queries.
		bool Opaque = true;
	};

	// Instance flags (the same bits in both APIs).
	enum class AccelerationStructureInstanceFlags : std::uint8_t
	{
		None = 0,
		CullDisable = 1u << 0, // Double-sided.
		FrontCounterClockwise = 1u << 1,
		ForceOpaque = 1u << 2,
		ForceNonOpaque = 1u << 3,
	};

	// One top-level instance, laid out as both APIs read it (64 bytes, in an instance buffer).
	struct AccelerationStructureInstance
	{
		float Transform[3][4]{}; // Row-major 3x4: object to world.
		std::uint32_t InstanceId : 24 = 0; // CommittedInstanceID() in shaders.
		std::uint32_t Mask : 8 = 0xff;
		std::uint32_t HitGroupOffset : 24 = 0;
		std::uint32_t Flags : 8 = 0; // AccelerationStructureInstanceFlags.
		std::uint64_t AccelerationStructure = 0; // AccelerationStructure::GetGpuAddress() of a bottom level.
	};

	static_assert(sizeof(AccelerationStructureInstance) == 64);

	struct AccelerationStructureBuildInputs
	{
		AccelerationStructureType Type = AccelerationStructureType::BottomLevel;
		AccelerationStructureBuildFlags Flags = AccelerationStructureBuildFlags::PreferFastTrace;
		std::span<const TriangleGeometryDesc> Triangles; // Bottom level.
		const Buffer* Instances = nullptr; // Top level: AccelerationStructureInstance records.
		std::uint64_t InstanceOffset = 0; // 16-byte aligned.
		std::uint32_t InstanceCount = 0;
	};

	struct AccelerationStructureSizes
	{
		std::uint64_t Result = 0;
		std::uint64_t BuildScratch = 0;
		std::uint64_t UpdateScratch = 0;
	};

	struct AccelerationStructureDesc
	{
		AccelerationStructureType Type = AccelerationStructureType::BottomLevel;
		std::uint64_t Size = 0; // AccelerationStructureSizes::Result.
		std::string_view DebugName;
	};

	// Owns its storage; released on the GPU timeline like buffers.
	class AccelerationStructure : public RhiObject
	{

	  public:
		virtual const AccelerationStructureDesc& GetDesc() const = 0;

		// The address an AccelerationStructureInstance references.
		virtual std::uint64_t GetGpuAddress() const = 0;
	};

	struct AccelerationStructureBuild
	{
		const AccelerationStructureBuildInputs* Inputs = nullptr;
		AccelerationStructure* Destination = nullptr;
		// Set to refit: the structure it updates (built with AllowUpdate; may be Destination).
		const AccelerationStructure* Source = nullptr;
		Buffer* Scratch = nullptr;
		std::uint64_t ScratchOffset = 0;
	};

	struct RayTracingLimits
	{
		std::uint64_t ScratchAlignment = 256;
		std::uint32_t MaxInstances = 0;
		std::uint32_t MaxPrimitives = 0;
	};

	// Implemented by devices whose capabilities report RayQuery (Device::GetRayTracing).
	class RayTracingDevice
	{

	  public:
		virtual ~RayTracingDevice() = default;

		virtual RayTracingLimits GetRayTracingLimits() const = 0;

		virtual AccelerationStructureSizes GetAccelerationStructureSizes(const AccelerationStructureBuildInputs& inputs) const = 0;

		virtual std::unique_ptr<AccelerationStructure> CreateAccelerationStructure(const AccelerationStructureDesc& desc) = 0;

		// Records builds into a list of the graphics or compute queue (see the header comment).
		virtual void BuildAccelerationStructures(CommandList& commands, std::span<const AccelerationStructureBuild> builds) = 0;
	};

} // namespace Swim::Rhi
