#pragma once

#include "Engine/Systems/Renderer/RHI/RhiDeviceDiagnostics.h"
#include "Engine/Systems/Renderer/RHI/RhiMemoryBudget.h"
#include "Engine/Systems/Renderer/RHI/RhiSwapchainColor.h"
#include "Engine/Systems/Renderer/RHI/RhiPipelineCache.h"

#include "Engine/Systems/Renderer/RHI/RhiDiagnostics.h"

#include "Engine/Systems/Renderer/RHI/RhiTypes.h"
#include "Engine/Systems/Renderer/RHI/RhiTimestamps.h"
#include "Engine/Systems/Renderer/RHI/RhiVertexInput.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Platform
{

	class Window;

}

namespace Swim::Rhi
{

	class Adapter;
	class Device;
	class Buffer;
	class Texture;
	class TextureView;
	class Sampler;
	class ShaderProgram;
	class PipelineLayout;
	class GraphicsPipeline;
	class ComputePipeline;
	class DescriptorTable;
	class CommandList;
	class Semaphore;
	class Fence;
	class Timeline;
	class QueryPool;
	class Upscaler;
	class AccelerationStructure;
	class RayTracingDevice;

	inline constexpr std::uint64_t InfiniteTimeout = std::numeric_limits<std::uint64_t>::max();

	enum class QueueType : std::uint8_t
	{
		Graphics,
		Compute,
		Transfer,
	};

	enum class IndexType : std::uint8_t
	{
		Uint16,
		Uint32,
	};

	enum class QueryType : std::uint8_t
	{
		Timestamp,
		Occlusion,
		PipelineStatistics,
	};

	struct Extent2D
	{
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
	};

	struct Extent3D
	{
		std::uint32_t Width = 1;
		std::uint32_t Height = 1;
		std::uint32_t Depth = 1;
	};

	struct Offset3D
	{
		std::int32_t X = 0;
		std::int32_t Y = 0;
		std::int32_t Z = 0;
	};

	struct BufferDesc
	{
		std::uint64_t Size = 0;
		BufferUsage Usage = BufferUsage::None;
		MemoryPreference Memory = MemoryPreference::DeviceLocal;
		std::string_view DebugName;
		bool PersistentMap = false; // Host-visible only; mapping lives until buffer destruction.
	};

	struct TextureDesc
	{
		TextureDimension Dimension = TextureDimension::Texture2D;
		Extent3D Extent{};
		Format PixelFormat = Format::Undefined;
		TextureUsage Usage = TextureUsage::None;
		std::uint32_t MipLevels = 1;
		std::uint32_t ArrayLayers = 1;
		SampleCount Samples = SampleCount::X1;
		std::string_view DebugName;
	};

	struct TextureViewDesc
	{
		TextureViewDimension Dimension = TextureViewDimension::Texture2D;
		Format PixelFormat = Format::Undefined;
		std::uint32_t BaseMipLevel = 0;
		std::uint32_t MipLevelCount = 1;
		std::uint32_t BaseArrayLayer = 0;
		std::uint32_t ArrayLayerCount = 1;
		std::string_view DebugName;
		TextureAspect Aspect = TextureAspect::Automatic;
	};

	struct SamplerDesc
	{
		Filter MinFilter = Filter::Linear;
		Filter MagFilter = Filter::Linear;
		Filter MipFilter = Filter::Linear;
		SamplerAddressMode AddressU = SamplerAddressMode::Repeat;
		SamplerAddressMode AddressV = SamplerAddressMode::Repeat;
		SamplerAddressMode AddressW = SamplerAddressMode::Repeat;
		float MipLodBias = 0.0f;
		float MinLod = 0.0f;
		float MaxLod = 1000.0f;
		float MaxAnisotropy = 1.0f;
		// Vulkan keeps MagFilter with anisotropy; D3D12 has no anisotropic filter with nearest
		// magnification, so there a Nearest MagFilter keeps the plain filters and drops anisotropy.
		bool EnableAnisotropy = false;
		bool EnableComparison = false;
		CompareOp Comparison = CompareOp::Always;
		std::string_view DebugName;
	};

	struct ShaderStageArtifact
	{
		ShaderStageMask Stage = ShaderStageMask::None;
		std::string_view EntryPoint;
		std::span<const std::byte> Bytecode;
	};

	// Byte ranges are nonempty, four-byte aligned and bounded by MaxPushConstantBytes.
	// A stage appears in at most one range; different stages may overlap.
	struct PushConstantRange
	{
		std::uint32_t Offset = 0;
		std::uint32_t Size = 0;
		ShaderStageMask Stages = ShaderStageMask::None;
	};

	// Register classes of backends whose shaders bind by register instead of (space, binding).
	enum class NativeRegisterClass : std::uint8_t
	{
		ConstantBuffer,
		ShaderResource,
		UnorderedAccess,
		Sampler,
	};

	// Where such a backend's bytecode expects one reflected (Space, Binding), found by matching
	// parameter names between the two targets' reflection. The push-constant block uses
	// PushConstantSpace. Without an entry a binding uses Register = Binding, RegisterSpace = Space.
	struct NativeBinding
	{
		static constexpr std::uint32_t PushConstantSpace = 0xffffffffu;

		std::uint32_t Space = 0;
		std::uint32_t Binding = 0;
		NativeRegisterClass Class = NativeRegisterClass::ShaderResource;
		std::uint32_t Register = 0;
		std::uint32_t RegisterSpace = 0;
		std::uint32_t StructureStride = 0; // Structured buffers; zero for raw buffers.
		bool SizeQueried = false;		   // The shaders read the buffer's element count.
	};

	// The input-signature semantic such a backend's vertex stage reads a vertex attribute
	// Location from.
	struct NativeVertexInput
	{
		std::uint32_t Location = 0;
		std::string SemanticName;
		std::uint32_t SemanticIndex = 0;
	};

	struct ShaderProgramInterfaceDesc
	{
		std::span<const DescriptorSchemaDesc> DescriptorSchemas;
		std::span<const PushConstantRange> PushConstants;
		// Fixed local size from the sole compute entry point; zero for graphics.
		std::array<std::uint32_t, 3> ComputeThreadGroupSize{};
		std::span<const NativeBinding> NativeBindings;
		std::span<const NativeVertexInput> NativeVertexInputs;
	};

	struct ShaderProgramInterface
	{
		std::vector<DescriptorSchemaDesc> DescriptorSchemas;
		std::vector<PushConstantRange> PushConstants;
		// Fixed local size from the sole compute entry point; zero for graphics.
		std::array<std::uint32_t, 3> ComputeThreadGroupSize{};
		std::vector<NativeBinding> NativeBindings;
		std::vector<NativeVertexInput> NativeVertexInputs;
	};

	struct ShaderProgramDesc
	{
		std::span<const ShaderStageArtifact> Stages;
		ShaderProgramInterfaceDesc Interface{};
		std::string_view DebugName;
	};

	struct PipelineLayoutDesc
	{
		ShaderProgram* Program = nullptr;
		std::string_view DebugName;
		// Explicit layouts that replace the program's reflected layout for their spaces,
		// so tables can be shared between pipelines (for example one bindless space for
		// every program). Each reflected binding in such a space must appear with the
		// same type, sampled class/dimension and a stage mask covering its reflected
		// stages; fixed arrays keep their count. Runtime-sized reflected arrays (Count 0)
		// must be given here with a capacity, PartiallyBound and UpdateAfterBind.
		// Explicit bindings may be visible to stages the program lacks. A space may also
		// be supplied that the program does not reflect at all.
		std::span<const DescriptorSchemaDesc> DescriptorSpaces{};
	};

	struct DescriptorTableDesc
	{
		PipelineLayout* Layout = nullptr;
		std::uint32_t Space = 0;
		std::uint32_t VariableDescriptorCount = 0;
		std::string_view DebugName;
	};

	struct GraphicsPipelineDesc
	{
		ShaderProgram* Program = nullptr;
		PipelineLayout* Layout = nullptr;
		std::span<const Format> ColorFormats;
		std::span<const BlendAttachmentState> BlendAttachments;
		Format DepthStencilFormat = Format::Undefined;
		PrimitiveTopology Topology = PrimitiveTopology::TriangleList;
		RasterState Raster{};
		DepthStencilState DepthStencil{};
		SampleCount Samples = SampleCount::X1;
		std::string_view DebugName;
		// Empty layouts retain shader-generated vertices. Creation copies these
		// spans; locations and numeric types must match the vertex shader.
		std::span<const VertexBindingDesc> VertexBindings;
		std::span<const VertexAttributeDesc> VertexAttributes;
		// Multisampled pipelines: colour target 0's alpha also masks the samples written
		// (alpha to coverage). Ignored with one sample.
		bool AlphaToCoverage = false;
	};

	// One compute entry point. An empty EntryPoint selects the program entry; otherwise it must match.
	struct ComputePipelineDesc
	{
		ShaderProgram* Program = nullptr;
		PipelineLayout* Layout = nullptr;
		std::string_view EntryPoint;
		std::string_view DebugName;
	};

	enum class PresentMode : std::uint8_t
	{
		Auto,	   // SwapchainDesc::Vsync decides: Fifo, or Mailbox then Immediate.
		Fifo,	   // Vsync: waits for the display, never tears.
		Mailbox,   // No tearing, newest frame wins (Immediate, then Fifo where unsupported).
		Immediate, // Lowest latency, may tear (Mailbox, then Fifo where unsupported).
	};

	struct SwapchainDesc
	{
		// Preference within the requested color mode; HDR defaults to 10-bit PQ,
		// then RGBA16Float linear. Always inspect the resulting format/color space.
		Format PreferredFormat = Format::BGRA8UnormSrgb;
		std::uint32_t ImageCount = 3;
		bool Vsync = true;
		SwapchainColorMode ColorMode = SwapchainColorMode::Sdr;
		PresentMode Mode = PresentMode::Auto;
	};

	// Tightly packed indexed-draw arguments as the GPU reads them (Vulkan/D3D12 layout).
	struct DrawIndexedIndirectCommand
	{
		std::uint32_t IndexCount = 0;
		std::uint32_t InstanceCount = 0;
		std::uint32_t FirstIndex = 0;
		std::int32_t VertexOffset = 0;
		std::uint32_t FirstInstance = 0;
	};

	static_assert(sizeof(DrawIndexedIndirectCommand) == 20);

	// Tightly packed non-indexed draw arguments (Vulkan/D3D12 layout), for vertex pulling.
	struct DrawIndirectCommand
	{
		std::uint32_t VertexCount = 0;
		std::uint32_t InstanceCount = 0;
		std::uint32_t FirstVertex = 0;
		std::uint32_t FirstInstance = 0;
	};

	static_assert(sizeof(DrawIndirectCommand) == 16);

	struct BufferCopyRegion
	{
		std::uint64_t SourceOffset = 0;
		std::uint64_t DestinationOffset = 0;
		std::uint64_t Size = 0;
	};

	struct TextureSubresource
	{
		std::uint32_t MipLevel = 0;
		std::uint32_t ArrayLayer = 0;
	};

	struct TextureSubresourceRange
	{
		std::uint32_t BaseMipLevel = 0;
		std::uint32_t MipLevelCount = 0xffffffffu;
		std::uint32_t BaseArrayLayer = 0;
		std::uint32_t ArrayLayerCount = 0xffffffffu;
	};

	struct TextureCopyRegion
	{
		TextureSubresource Source{};
		TextureSubresource Destination{};
		Offset3D SourceOffset{};
		Offset3D DestinationOffset{};
		Extent3D Extent{};
	};

	// Tightly packed, single-subresource copies. Compressed and depth/stencil
	// buffer/image transfers need explicit block/aspect contracts in a later pass.
	struct BufferTextureCopyRegion
	{
		std::uint64_t BufferOffset = 0;
		TextureSubresource Subresource{};
		Offset3D TextureOffset{};
		Extent3D Extent{};
	};

	struct ClearColor
	{
		std::array<float, 4> Value{ 0.0f, 0.0f, 0.0f, 0.0f };
	};

	struct RenderingAttachmentDesc
	{
		TextureView* View = nullptr;
		LoadOp Load = LoadOp::Load;
		StoreOp Store = StoreOp::Store;
		ClearColor Clear{};
	};

	struct DepthStencilAttachmentDesc
	{
		TextureView* View = nullptr;
		// This baseline uses the same load/store policy for both depth and stencil.
		LoadOp DepthLoad = LoadOp::Load;
		StoreOp DepthStore = StoreOp::Store;
		float ClearDepth = 1.0f;
		std::uint32_t ClearStencil = 0;
	};

	struct RenderingDesc
	{
		std::span<const RenderingAttachmentDesc> ColorAttachments;
		const DepthStencilAttachmentDesc* DepthStencilAttachment = nullptr;
		Extent2D RenderArea{};
	};

	struct TimelinePoint
	{
		Timeline* Semaphore = nullptr;
		std::uint64_t Value = 0;
	};

	struct SubmitDesc
	{
		std::span<CommandList* const> CommandLists;
		std::span<Semaphore* const> WaitSemaphores;
		std::span<Semaphore* const> SignalSemaphores;
		std::span<const TimelinePoint> WaitTimelines;
		std::span<const TimelinePoint> SignalTimelines;
		Fence* CompletionFence = nullptr;
	};

	struct DescriptorWrite
	{
		std::uint32_t Binding = 0;
		std::uint32_t ArrayIndex = 0;
		Buffer* BufferResource = nullptr;
		TextureView* TextureResource = nullptr;
		Sampler* SamplerResource = nullptr;
		const AccelerationStructure* AccelerationStructureResource = nullptr; // DescriptorType::AccelerationStructure.
		std::uint64_t BufferOffset = 0;
		std::uint64_t BufferRange = 0;
	};

	struct QueryPoolDesc
	{
		QueryType Type = QueryType::Timestamp;
		std::uint32_t Count = 0;
		std::string_view DebugName;
		QueueType Queue = QueueType::Graphics; // Pool is restricted to this queue type.
	};

	struct AdapterInfo
	{
		std::string Name;
		std::string DriverName;
		std::string DriverInfo;
		std::string ApiVersion;
		std::uint32_t DriverVersion = 0; // Backend/vendor encoding; do not decode as an API version.
		std::uint32_t VendorId = 0;
		std::uint32_t DeviceId = 0;
		std::uint64_t DedicatedVideoMemory = 0;
		bool Discrete = false;
		bool Integrated = false;
		// The operating system's adapter id (Windows LUID), when the driver reports one: matches
		// the adapter that drives a display.
		std::array<std::uint8_t, 8> Luid{};
		bool LuidValid = false;
		GraphicsCapabilities Capabilities{};
		GraphicsApi Api = GraphicsApi::Null; // The backend that reports this adapter.
	};

	// Callers retain recorded resources until GPU completion, using frame retirement when needed.
	class RhiObject
	{

	  public:

		RhiObject() : creationId(NextCreationId()) {}

		virtual ~RhiObject() = default;

		RhiObject(const RhiObject&) = delete;

		RhiObject& operator=(const RhiObject&) = delete;

		virtual std::uintptr_t GetNativeHandle() const = 0;

		// Unique per object for the process's lifetime (1, 2, ... in creation order, never
		// reused): unlike an address, it tells a new object from a destroyed one it replaced.
		std::uint64_t GetCreationId() const { return creationId; }

	  private:

		static std::uint64_t NextCreationId()
		{
			static std::atomic<std::uint64_t> next{ 1 };
			return next.fetch_add(1, std::memory_order_relaxed);
		}

		const std::uint64_t creationId;

	};

	class Buffer : public RhiObject
	{

	  public:

		virtual const BufferDesc& GetDesc() const = 0;

		// CPU access does not wait for GPU work. Callers own completion and must
		// finish writes before submission; reads require HostRead + a timeline wait.
		// Write accepts CpuToGpu, Read accepts GpuToCpu. Both maintain CPU caches.
		virtual void Write(std::uint64_t offset, std::span<const std::byte> data) = 0;

		virtual void Read(std::uint64_t offset, std::span<std::byte> data) = 0;

		// Empty when persistent writes are unsupported or were not requested.
		// Write-only bytes: no CPU alignment beyond byte access is promised. Finish
		// host writes and FlushMappedWrites before submission. Neither call waits;
		// retain the buffer and do not overwrite GPU-visible bytes before completion.
		virtual std::span<std::byte> GetMappedWriteSpan() { return {}; }

		virtual void FlushMappedWrites(std::uint64_t offset, std::uint64_t size)
		{
			throw std::logic_error("Persistent buffer writes are not supported");
		}

		// GpuToCpu persistent mapping is read-only. Before accessing returned bytes,
		// finish GPU writes, transition to HostRead, wait for completion and invalidate.
		// These calls perform no wait; unsupported/unrequested mapping returns empty.
		virtual std::span<const std::byte> GetMappedReadSpan() { return {}; }

		virtual void InvalidateMappedReads(std::uint64_t offset, std::uint64_t size)
		{
			throw std::logic_error("Persistent buffer reads are not supported");
		}

	};

	class Texture : public RhiObject
	{

	  public:

		virtual const TextureDesc& GetDesc() const = 0;

	};

	class TextureView : public RhiObject
	{

	  public:

		virtual Texture& GetTexture() const = 0;

		virtual const TextureViewDesc& GetDesc() const = 0;

	};

	class Sampler : public RhiObject
	{

	  public:

		virtual const SamplerDesc& GetDesc() const = 0;

	};

	class ShaderProgram : public RhiObject
	{

	  public:

		virtual const ShaderProgramInterface& GetInterface() const = 0;

	};

	// The originating shader program must outlive the layout returned by the device.
	class PipelineLayout : public RhiObject
	{

	  public:

		virtual ShaderProgram& GetProgram() const = 0;

		virtual const ShaderProgramInterface& GetInterface() const = 0;

	};

	class GraphicsPipeline : public RhiObject
	{
	};

	class ComputePipeline : public RhiObject
	{
	};

	// Ray tracing scenes (see RhiRayTracing.h); here because descriptor tables tell them apart.
	enum class AccelerationStructureType : std::uint8_t
	{
		BottomLevel,
		TopLevel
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

	class DescriptorTable : public RhiObject
	{

	  public:

		virtual PipelineLayout& GetLayout() const = 0;

		virtual std::uint32_t GetSpace() const = 0;

		// Initialize every descriptor before binding, except PartiallyBound elements, which
		// only need to be written before shaders access them. First binding freezes this
		// table's other bindings; later resource changes use a replacement table and
		// normal GPU retirement. UpdateAfterBind elements stay writable after binding and
		// while submitted work is pending, as long as that work does not access the
		// element being rewritten (retire element reuse on the GPU timeline).
		// A table binds to any pipeline whose layout defines its space identically.
		// Writes/first binding require external host synchronization. Keep the layout
		// and referenced resources alive for the table's use; writes do not add barriers.
		// BufferRange == 0 selects the remaining buffer range, subject to device limits.
		// SampledTexture writes require matching SampledClass (Float/Uint/Sint) and
		// SampledDimension. Image layers are independent of descriptor ArrayIndex.
		// Depth sampling requires a depth-only aspect and Float class. Use EnableComparison
		// for SampleCmp; reflection does not distinguish sampler comparison types or pairings.
		// Integer texel loads need no sampler; this API does not validate shader/sampler pairings.
		// StorageTexture writes require an exact StorageTextureFormat match and a
		// single-sampled 2D view of one mip/layer. Images must be in the storage state
		// (ShaderRead | ShaderWrite) at dispatch; writing a descriptor does not transition or
		// initialize its image.
		void Write(std::span<const DescriptorWrite> writes);

		// Write, unless it repeats this table's previous write exactly (the same bindings,
		// elements, offsets, ranges and resources by creation ID): writing it again would
		// change nothing, so a reused table that still holds those descriptors costs no update.
		// Skipped writes are not validated again. True when it wrote.
		bool WriteIfChanged(std::span<const DescriptorWrite> writes);

		// Writes that updated descriptors, and WriteIfChanged calls skipped as repeats.
		std::uint64_t GetWriteCount() const { return writeCount; }

		std::uint64_t GetSkippedWriteCount() const { return skippedWrites; }

		// Once the GPU has finished every use of this table: makes all its bindings writable
		// again, so it can be rewritten and bound anew instead of replaced. False when the
		// backend cannot (use a new table).
		virtual bool ReopenForWrites() { return false; }

	  protected:

		// The backend's descriptor update (see Write).
		virtual void WriteDescriptors(std::span<const DescriptorWrite> writes) = 0;

	  private:

		struct WriteKey
		{
			std::uint32_t Binding = 0;
			std::uint32_t ArrayIndex = 0;
			std::uint64_t BufferId = 0;
			std::uint64_t TextureId = 0;
			std::uint64_t SamplerId = 0;
			std::uint64_t AccelerationStructureId = 0;
			std::uint64_t BufferOffset = 0;
			std::uint64_t BufferRange = 0;

			bool operator==(const WriteKey&) const = default;
		};

		static WriteKey Key(const DescriptorWrite& write)
		{
			return { write.Binding, write.ArrayIndex, write.BufferResource ? write.BufferResource->GetCreationId() : 0,
				write.TextureResource ? write.TextureResource->GetCreationId() : 0, write.SamplerResource ? write.SamplerResource->GetCreationId() : 0,
				write.AccelerationStructureResource ? write.AccelerationStructureResource->GetCreationId() : 0, write.BufferOffset, write.BufferRange };
		}

		std::vector<WriteKey> lastWrites; // The previous Write, valid when lastValid.
		bool lastValid = false;
		std::uint64_t writeCount = 0;
		std::uint64_t skippedWrites = 0;

	};

	inline bool DescriptorTable::WriteIfChanged(std::span<const DescriptorWrite> writes)
	{
		if (lastValid && lastWrites.size() == writes.size() && !writes.empty())
		{
			// The same bindings in the same order: only the descriptors that changed are written
			// (the table still holds the rest from its previous write).
			thread_local std::vector<DescriptorWrite> changed;
			changed.clear();
			bool sameSlots = true;

			for (std::size_t i = 0; i < writes.size() && sameSlots; ++i)
			{
				const auto key = Key(writes[i]);
				sameSlots = lastWrites[i].Binding == key.Binding && lastWrites[i].ArrayIndex == key.ArrayIndex;

				if (sameSlots && !(lastWrites[i] == key))
				{
					changed.push_back(writes[i]);
				}
			}

			if (sameSlots)
			{
				if (changed.empty())
				{
					++skippedWrites;
					return false;
				}

				lastValid = false;
				WriteDescriptors(changed);

				for (std::size_t i = 0; i < writes.size(); ++i)
				{
					lastWrites[i] = Key(writes[i]);
				}

				lastValid = true;
				++writeCount;
				return true;
			}
		}

		Write(writes);
		return true;
	}

	inline void DescriptorTable::Write(std::span<const DescriptorWrite> writes)
	{
		lastValid = false;
		WriteDescriptors(writes); // May throw: the table then holds no known write.
		lastWrites.resize(writes.size());

		for (std::size_t i = 0; i < writes.size(); ++i)
		{
			lastWrites[i] = Key(writes[i]);
		}

		lastValid = true;
		++writeCount;
	}

	class Semaphore : public RhiObject
	{
	};

	class Fence : public RhiObject
	{

	  public:

		virtual bool IsSignaled() const = 0;

		virtual bool Wait(std::uint64_t timeoutNanoseconds = InfiniteTimeout) = 0;

		virtual void Reset() = 0;

	};

	class Timeline : public RhiObject
	{

	  public:

		virtual std::uint64_t GetCompletedValue() const = 0;

		virtual bool Wait(std::uint64_t value, std::uint64_t timeoutNanoseconds = InfiniteTimeout) = 0;

	};

	class QueryPool : public RhiObject
	{

	  public:

		virtual const QueryPoolDesc& GetDesc() const = 0;

		virtual TimestampInfo GetTimestampInfo() const = 0;

		// Nonblocking. Output is cleared on errors; unavailable entries have zero ticks.
		// Before reading, prove the most recent GPU reset executed (normally wait
		// for the writing submission's timeline/fence). Availability alone can be
		// stale while a reset is queued. Never race reads with another reset/reuse.
		virtual QueryReadStatus ReadTimestamps(std::uint32_t first, std::span<TimestampResult> results) = 0;

	};

	class CommandList : public RhiObject
	{

	  public:

		virtual void Begin() = 0;

		virtual void End() = 0;

		// Optional GPU-tool annotations. RHI regions must balance within one command
		// list. Names must be nonempty without embedded NUL, and colors finite RGBA
		// in [0, 1]. Backends without debug utilities may omit native annotations.
		virtual void BeginDebugLabel(std::string_view, const std::array<float, 4>& = { 1, 1, 1, 1 }) {}

		virtual void EndDebugLabel() {}

		virtual void InsertDebugLabel(std::string_view, const std::array<float, 4>& = { 1, 1, 1, 1 }) {}

		virtual void Transition(Buffer& buffer, ResourceState before, ResourceState after) = 0;

		// Texture ShaderRead selects sampled access; ShaderRead | ShaderWrite selects
		// storage-image access, including storage-only reads.
		// Dependent storage passes require an explicit barrier even without a state change.
		virtual void Transition(Texture& texture, ResourceState before, ResourceState after, const TextureSubresourceRange& range = {}) = 0;

		// BeforeStages and AfterStages narrow the shader states (ShaderRead, ShaderWrite,
		// UniformBuffer) to the shaders that used them before and will use them after:
		// AllGraphics for draws, Compute for dispatches. All (the default) keeps every stage.
		struct BufferBarrier
		{
			Buffer* Resource = nullptr;
			ResourceState Before = ResourceState::Undefined;
			ResourceState After = ResourceState::Undefined;
			ShaderStageMask BeforeStages = ShaderStageMask::All;
			ShaderStageMask AfterStages = ShaderStageMask::All;
		};

		struct TextureBarrier
		{
			Texture* Resource = nullptr;
			ResourceState Before = ResourceState::Undefined;
			ResourceState After = ResourceState::Undefined;
			TextureSubresourceRange Range{};
			ShaderStageMask BeforeStages = ShaderStageMask::All;
			ShaderStageMask AfterStages = ShaderStageMask::All;
		};

		// Several transitions as one dependency (backends may record them as a single barrier
		// command). Same rules as Transition for each; backends that ignore the stage masks
		// keep every stage.
		virtual void Transitions(std::span<const BufferBarrier> buffers, std::span<const TextureBarrier> textures)
		{
			for (const auto& barrier : buffers)
			{
				Transition(*barrier.Resource, barrier.Before, barrier.After);
			}

			for (const auto& barrier : textures)
			{
				Transition(*barrier.Resource, barrier.Before, barrier.After, barrier.Range);
			}
		}

		virtual void CopyBuffer(Buffer& source, Buffer& destination, const BufferCopyRegion& region) = 0;

		virtual void CopyTexture(Texture& source, Texture& destination, const TextureCopyRegion& region) = 0;

		virtual void CopyBufferToTexture(Buffer& source, Texture& destination, const BufferTextureCopyRegion& region) = 0;

		virtual void CopyTextureToBuffer(Texture& source, Buffer& destination, const BufferTextureCopyRegion& region) = 0;

		// Transitions/copies are outside rendering. Resources remain alive until
		// submission completion. Transitions do not move resources between queue types.
		// Color-image transfers and buffer/image barriers support graphics and compute
		// queues. Compute barriers exclude attachment/present/vertex/index states.
		// Transfer queues support CopyBuffer. Keep each resource on one queue type.
		virtual void BeginRendering(const RenderingDesc& desc) = 0;

		virtual void EndRendering() = 0;

		// One active graphics/compute pipeline. Binding either clears table bindings;
		// explicitly rebind tables for the selected pipeline before draw/dispatch.
		virtual void BindGraphicsPipeline(GraphicsPipeline& pipeline) = 0;

		virtual void BindComputePipeline(ComputePipeline& pipeline) = 0;

		// The kinds of pipeline bound since the last call (AllGraphics, Compute or both),
		// then none. The render graph checks each pass against the stages its barriers name.
		ShaderStageMask TakeBoundStages()
		{
			const auto stages = boundStages;
			boundStages = ShaderStageMask::None;
			return stages;
		}

		virtual void BindDescriptorTable(std::uint32_t space, DescriptorTable& table) = 0;

		// Update the active graphics/compute pipeline's reflected push-constant layout, inside
		// or outside rendering. Data is copied during recording. Offset/size must be
		// nonzero-size, four-byte aligned and covered by every requested stage.
		// Include every stage whose range overlaps the update. Initialize all reflected
		// range bytes before drawing/dispatching. Compatible layouts preserve values; after a push
		// with an incompatible layout, initialize that layout fully. Pool reuse resets
		// initialization. Binding a pipeline alone does not disturb pushed values.
		virtual void PushConstants(ShaderStageMask stages, std::uint32_t offset, std::span<const std::byte> data) = 0;

		virtual void SetViewport(const Viewport& viewport) = 0;

		virtual void SetScissor(const ScissorRect& scissor) = 0;

		// Bindings survive pipeline/rendering changes, but reset with command-pool
		// reuse. Buffers require Vertex usage and must live until GPU completion.
		virtual void BindVertexBuffer(std::uint32_t slot, Buffer& buffer, std::uint64_t offset) = 0;

		virtual void BindIndexBuffer(Buffer& buffer, std::uint64_t offset, IndexType type) = 0;

		virtual void Draw(
			std::uint32_t vertexCount, std::uint32_t instanceCount = 1, std::uint32_t firstVertex = 0, std::uint32_t firstInstance = 0) = 0;

		virtual void DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1, std::uint32_t firstIndex = 0,
			std::int32_t vertexOffset = 0, std::uint32_t firstInstance = 0) = 0;

		// GPU-generated indexed draws (same state requirements as DrawIndexed, with an index
		// buffer and every vertex binding bound; argument contents are not validated).
		// `arguments` needs Indirect usage and holds DrawIndexedIndirectCommand records from
		// a four-byte aligned offset; stride is at least 20 and four-byte aligned. Arguments
		// must be in IndirectArgument state. FirstInstance may be nonzero (for example a
		// per-draw record index read through the instance id).
		virtual void DrawIndexedIndirect(Buffer& arguments, std::uint64_t offset, std::uint32_t drawCount,
			std::uint32_t stride = sizeof(DrawIndexedIndirectCommand)) = 0;

		// As DrawIndexedIndirect, with the draw count read on the GPU from a uint32 at
		// countOffset (four-byte aligned, Indirect usage, IndirectArgument state) and clamped
		// to maxDrawCount. Requires GraphicsCapabilities::IndirectCount.
		virtual void DrawIndexedIndirectCount(Buffer& arguments, std::uint64_t offset, Buffer& count, std::uint64_t countOffset,
			std::uint32_t maxDrawCount, std::uint32_t stride = sizeof(DrawIndexedIndirectCommand)) = 0;

		// Non-indexed GPU-generated draws (DrawIndirectCommand records, stride at least 16);
		// otherwise the same rules as the indexed forms. Backends without them throw.
		virtual void DrawIndirect(Buffer& arguments, std::uint64_t offset, std::uint32_t drawCount,
			std::uint32_t stride = sizeof(DrawIndirectCommand))
		{
			(void)arguments;
			(void)offset;
			(void)drawCount;
			(void)stride;
			throw std::logic_error("DrawIndirect is not supported by this backend");
		}

		// Requires GraphicsCapabilities::IndirectCount.
		virtual void DrawIndirectCount(Buffer& arguments, std::uint64_t offset, Buffer& count, std::uint64_t countOffset,
			std::uint32_t maxDrawCount, std::uint32_t stride = sizeof(DrawIndirectCommand))
		{
			(void)arguments;
			(void)offset;
			(void)count;
			(void)countOffset;
			(void)maxDrawCount;
			(void)stride;
			throw std::logic_error("DrawIndirectCount is not supported by this backend");
		}

		// Workgroup counts, bounded per axis by Capabilities.Compute.MaxGroupCount.
		// Zero counts are valid no-work dispatches but still require complete state.
		// Requires a compute-capable queue, active compute pipeline and no rendering.
		virtual void Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) = 0;

		// Query commands require recording outside rendering. Reset each slot before
		// its first write and every reuse; synchronize prior GPU uses before reset.
		// Keep the pool alive until all submissions using it complete.
		virtual void ResetQueries(QueryPool& pool, std::uint32_t first, std::uint32_t count) = 0;

		virtual void WriteTimestamp(QueryPool& pool, std::uint32_t index, TimestampStage stage = TimestampStage::End) = 0;

	  protected:

		// Backends call this from BindGraphicsPipeline (AllGraphics) and BindComputePipeline (Compute).
		void NoteBoundStages(ShaderStageMask stages) { boundStages = boundStages | stages; }

	  private:

		ShaderStageMask boundStages = ShaderStageMask::None;

	};

	class CommandPool : public RhiObject
	{

	  public:

		virtual std::unique_ptr<CommandList> CreateCommandList() = 0;

		virtual void Reset() = 0;

	};

	class Queue : public RhiObject
	{

	  public:

		virtual QueueType GetType() const = 0;

		virtual TimestampInfo GetTimestampInfo() const { return {}; }

		virtual void Submit(const SubmitDesc& desc) = 0;

		virtual void WaitIdle() = 0;

	};

	struct SwapchainAcquireResult
	{
		std::uint32_t ImageIndex = UINT32_MAX;
		bool OutOfDate = false;
		bool Suboptimal = false;
		bool Suspended = false;
		bool NotReady = false;

		bool HasImage() const { return ImageIndex != UINT32_MAX && !OutOfDate && !Suspended && !NotReady; }
	};

	class Swapchain : public RhiObject
	{

	  public:

		virtual Format GetFormat() const = 0;

		// Undefined until native images exist. Re-read after every successful
		// Resize: PreferHdr may switch encodings as surface capabilities change.
		virtual SwapchainColorSpace GetColorSpace() const { return SwapchainColorSpace::Undefined; }

		virtual Extent2D GetExtent() const = 0;

		virtual std::uint32_t GetImageCount() const = 0;

		virtual TextureView& GetImageView(std::uint32_t imageIndex) = 0;

		// A result without HasImage() does not signal the supplied synchronization
		// objects: skip submission/presentation. Pump events and retry NotReady;
		// Resize after OutOfDate, or after a suspended window becomes drawable.
		// Suboptimal still owns an image: consume its acquire signal and present
		// before resizing. Acquisition waits are bounded by the backend.
		virtual SwapchainAcquireResult AcquireNextImage(Semaphore& signalSemaphore, Fence* signalFence = nullptr) = 0;

		// False requests a rebuild (out of date or suboptimal). The presentation
		// attempt consumes ownership of the acquired image, including on false.
		virtual bool Present(Queue& queue, std::uint32_t imageIndex, std::span<Semaphore* const> waits) = 0;

		// Zero extent suspends acquisition without waiting or destroying images.
		// Positive extent resumes/rebuilds, even when unchanged. All acquired images
		// must first be presented; safeAfter covers every submission using old views.
		// Returns false while suspended, true after replacement. True invalidates
		// old views; recreate per-image present
		// semaphores after retirement. A failed replacement may discard old images;
		// retry Resize before acquiring again. Surface/device loss is fatal to this
		// object and requires recreating the surface/device, not a Resize retry.
		virtual bool Resize(Extent2D extent, const TimelinePoint& safeAfter) = 0;

		// The present mode wanted from the next Resize on.
		virtual void SetPresentMode(PresentMode mode) { (void)mode; }

		// The mode the current swapchain presents with (never Auto).
		virtual PresentMode GetPresentMode() const { return PresentMode::Fifo; }

	};

	class Device : public RhiObject
	{

	  public:

		// Retain this report across teardown. Device loss throws DeviceLostError
		// from fallible work; noexcept naming/destruction only records the loss.
		virtual std::shared_ptr<DeviceDiagnostics> GetDeviceDiagnostics() const { return {}; }

		// Tests: from here on the device answers as a lost one (every fallible call throws
		// DeviceLostError). False when the backend cannot do it.
		virtual bool SimulateLoss() { return false; }

		// On-demand telemetry, without a GPU wait. Unsupported backends return an
		// empty snapshot. A known device loss raises DeviceLostError.
		virtual MemoryBudgetSnapshot GetMemoryBudgetSnapshot() const { return {}; }

		// Seed once, before the first pipeline build. Invalid/incompatible data is
		// ignored; a cache creation failure leaves normal compilation available.
		virtual PipelineCacheLoadStatus LoadPipelineCache(std::span<const std::byte> data) { return PipelineCacheLoadStatus::Unsupported; }

		// Explicit export for caller-owned persistence. No file writes or GPU
		// waits; known device loss raises DeviceLostError in both operations.
		virtual PipelineCacheData GetPipelineCacheData() const { return {}; }

		virtual const AdapterInfo& GetAdapterInfo() const = 0;

		// Makes every queue submission and present on one thread of the device's, in issue
		// order: Queue::Submit returns at once (failures surface at the next submission or
		// wait), and a present that blocks in the driver holds back that thread instead of
		// the caller's. False when the backend does not support it.
		virtual bool SetSubmissionThread(bool) { return false; }

		// Changes whenever a pipeline layout is destroyed, so objects cached by layout address
		// (descriptor tables) can tell a reused address from the layout they were made for.
		// UINT64_MAX: not tracked (never cache by layout address).
		virtual std::uint64_t GetPipelineLayoutGeneration() const { return UINT64_MAX; }

		// Upscaling, frame generation and latency reduction (RhiUpscaling.h), when the graphics
		// system was created with GraphicsSystemDesc::Upscalers and the runtime supports this
		// adapter; else null. Lives as long as the device.
		virtual Upscaler* GetUpscaler() { return nullptr; }

		// Acceleration structures for inline ray queries (RhiRayTracing.h); null without RayQuery.
		virtual RayTracingDevice* GetRayTracing() { return nullptr; }

		virtual Queue& GetQueue(QueueType type) = 0;

		// Empty for unsupported backends/presentation queues; native query failures
		// throw. No GPU wait. Creation and resize requery the surface themselves.
		virtual SwapchainSupport QuerySwapchainSupport(Platform::Window&) const { return {}; }

		virtual std::unique_ptr<Swapchain> CreateSwapchain(Platform::Window& window, const SwapchainDesc& desc) = 0;

		virtual std::unique_ptr<Buffer> CreateBuffer(const BufferDesc& desc) = 0;

		virtual std::unique_ptr<Texture> CreateTexture(const TextureDesc& desc) = 0;

		virtual std::unique_ptr<TextureView> CreateTextureView(Texture& texture, const TextureViewDesc& desc) = 0;

		virtual std::unique_ptr<Sampler> CreateSampler(const SamplerDesc& desc) = 0;

		virtual std::unique_ptr<ShaderProgram> CreateShaderProgram(const ShaderProgramDesc& desc) = 0;

		virtual std::unique_ptr<PipelineLayout> CreatePipelineLayout(const PipelineLayoutDesc& desc) = 0;

		virtual std::unique_ptr<GraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) = 0;

		virtual std::unique_ptr<ComputePipeline> CreateComputePipeline(const ComputePipelineDesc& desc) = 0;

		virtual std::unique_ptr<DescriptorTable> CreateDescriptorTable(const DescriptorTableDesc& desc) = 0;

		virtual std::unique_ptr<CommandPool> CreateCommandPool(QueueType queueType) = 0;

		virtual std::unique_ptr<Semaphore> CreateGpuSemaphore() = 0;

		virtual std::unique_ptr<Fence> CreateFence(bool signaled = false) = 0;

		virtual std::unique_ptr<Timeline> CreateTimeline(std::uint64_t initialValue = 0) = 0;

		virtual std::unique_ptr<QueryPool> CreateQueryPool(const QueryPoolDesc& desc) = 0;

		virtual void WaitIdle() = 0;

	};

	class Adapter : public RhiObject
	{

	  public:

		virtual const AdapterInfo& GetInfo() const = 0;

		virtual std::unique_ptr<Device> CreateDevice() = 0;

	};

	class GraphicsSystem
	{

	  public:

		virtual ~GraphicsSystem() = default;

		virtual bool IsValidationEnabled() const { return false; }

		virtual ValidationConfiguration GetValidationConfiguration() const { return { IsValidationEnabled(), {} }; }

		virtual std::shared_ptr<DiagnosticLog> GetDiagnostics() const { return {}; }

		virtual std::uint32_t GetAdapterCount() const = 0;

		virtual Adapter& GetAdapter(std::uint32_t adapterIndex) = 0;

	};

} // namespace Swim::Rhi
