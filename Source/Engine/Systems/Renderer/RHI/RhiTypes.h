#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace Swim::Rhi
{

	enum class GraphicsApi : std::uint8_t
	{
		Vulkan,
		D3D12,
		Metal,
		Null,
		Count,
	};

	// The file extension of a runtime program's bytecode for an API: DXIL for D3D12, SPIR-V
	// otherwise (the null backend accepts any bytes).
	constexpr std::string_view ShaderBytecodeExtension(GraphicsApi api)
	{
		return api == GraphicsApi::D3D12 ? ".dxil" : ".spv";
	}

	constexpr std::string_view ToString(GraphicsApi api)
	{
		switch (api)
		{
		case GraphicsApi::Vulkan:
			return "Vulkan";
		case GraphicsApi::D3D12:
			return "D3D12";
		case GraphicsApi::Metal:
			return "Metal";
		case GraphicsApi::Null:
			return "Null";
		default:
			return "Unknown";
		}
	}

	enum class Format : std::uint16_t
	{
		Undefined = 0,

		R8Unorm,
		R8Snorm,
		R8Uint,
		R8Sint,
		R16Unorm,
		R16Snorm,
		R16Uint,
		R16Sint,
		R16Float,
		R32Uint,
		R32Sint,
		R32Float,

		RG8Unorm,
		RG8Snorm,
		RG8Uint,
		RG8Sint,
		RG16Unorm,
		RG16Snorm,
		RG16Uint,
		RG16Sint,
		RG16Float,
		RG32Uint,
		RG32Sint,
		RG32Float,

		RGB32Uint,
		RGB32Sint,
		RGB32Float,

		RGBA8Unorm,
		RGBA8UnormSrgb,
		RGBA8Snorm,
		RGBA8Uint,
		RGBA8Sint,
		BGRA8Unorm,
		BGRA8UnormSrgb,
		RGBA16Unorm,
		RGBA16Snorm,
		RGBA16Uint,
		RGBA16Sint,
		RGBA16Float,
		RGBA32Uint,
		RGBA32Sint,
		RGBA32Float,

		RGB10A2Unorm,
		RGB10A2Uint,
		R11G11B10Float,
		RGB9E5Float,

		D16Unorm,
		D24UnormS8Uint,
		D32Float,
		D32FloatS8Uint,

		BC1RGBAUnorm,
		BC1RGBAUnormSrgb,
		BC3Unorm,
		BC3UnormSrgb,
		BC4Unorm,
		BC4Snorm,
		BC5Unorm,
		BC5Snorm,
		BC6HUfloat,
		BC6HSfloat,
		BC7Unorm,
		BC7UnormSrgb,

		ETC2RGB8Unorm,
		ETC2RGB8UnormSrgb,
		ETC2RGBA8Unorm,
		ETC2RGBA8UnormSrgb,

		ASTC4x4Unorm,
		ASTC4x4UnormSrgb,
		ASTC6x6Unorm,
		ASTC6x6UnormSrgb,
		ASTC8x8Unorm,
		ASTC8x8UnormSrgb,

		BGR10A2Unorm, // Appended to preserve existing format identifiers.
	};

	constexpr bool IsDepthFormat(Format format)
	{
		switch (format)
		{
		case Format::D16Unorm:
		case Format::D24UnormS8Uint:
		case Format::D32Float:
		case Format::D32FloatS8Uint:
			return true;
		default:
			return false;
		}
	}

	// Formats supported by the typed 2D storage-texture contract. Device format
	// support is still required; sRGB, compressed and formatless access are excluded.
	// Storage textures are 2D or (square, 6n-layer) cube-compatible; shaders always
	// access one mip of one layer through a 2D view.
	constexpr bool IsStorageTextureFormat(Format format)
	{
		switch (format)
		{
		case Format::R32Float:
		case Format::R16Float: // Needs GraphicsCapabilities::StorageImageExtendedFormats in shaders.
		case Format::R32Uint:
		case Format::R32Sint:
		case Format::RGBA32Float:
		case Format::RGBA32Uint:
		case Format::RGBA32Sint:
		case Format::RGBA16Float:
		case Format::RGBA16Uint:
		case Format::RGBA16Sint:
		case Format::RGBA8Unorm:
		case Format::RGBA8Snorm:
		case Format::RGBA8Uint:
		case Format::RGBA8Sint:
			return true;
		default:
			return false;
		}
	}

	constexpr bool HasStencil(Format format)
	{
		return format == Format::D24UnormS8Uint || format == Format::D32FloatS8Uint;
	}

	enum class TextureDimension : std::uint8_t
	{
		Texture1D,
		Texture2D,
		Texture3D,
		TextureCube,
	};

	// Automatic selects all format aspects; sampled depth/stencil needs Depth.
	enum class TextureAspect : std::uint8_t
	{
		Automatic,
		Color,
		Depth,
		Stencil
	};

	enum class TextureViewDimension : std::uint8_t
	{
		Texture1D,
		Texture1DArray,
		Texture2D,
		Texture2DArray,
		Texture3D,
		TextureCube,
		TextureCubeArray,
	};

	enum class MemoryPreference : std::uint8_t
	{
		DeviceLocal,
		CpuToGpu,
		GpuToCpu,
	};

	enum class BufferUsage : std::uint32_t
	{
		None = 0,
		TransferSource = 1u << 0,
		TransferDestination = 1u << 1,
		Vertex = 1u << 2,
		Index = 1u << 3,
		Uniform = 1u << 4,
		Storage = 1u << 5,
		Indirect = 1u << 6,
		ShaderDeviceAddress = 1u << 7,
		AccelerationStructureStorage = 1u << 8,
		AccelerationStructureBuildInput = 1u << 9,
	};

	enum class TextureUsage : std::uint32_t
	{
		None = 0,
		TransferSource = 1u << 0,
		TransferDestination = 1u << 1,
		Sampled = 1u << 2,
		Storage = 1u << 3,
		ColorAttachment = 1u << 4,
		DepthStencilAttachment = 1u << 5,
		TransientAttachment = 1u << 6,
	};

	enum class ResourceState : std::uint32_t
	{
		Undefined = 0,
		Common = 1u << 0,
		CopySource = 1u << 1,
		CopyDestination = 1u << 2,
		VertexBuffer = 1u << 3,
		IndexBuffer = 1u << 4,
		UniformBuffer = 1u << 5,
		ShaderRead = 1u << 6,
		ShaderWrite = 1u << 7,
		IndirectArgument = 1u << 8,
		ColorAttachment = 1u << 9,
		DepthStencilRead = 1u << 10,
		DepthStencilWrite = 1u << 11,
		Present = 1u << 12,
		AccelerationStructureRead = 1u << 13,
		AccelerationStructureWrite = 1u << 14,
		HostRead = 1u << 15,
		HostWrite = 1u << 16,
	};

	template <typename Enum> constexpr Enum EnumOr(Enum left, Enum right)
	{
		return static_cast<Enum>(static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right));
	}

	template <typename Enum> constexpr Enum EnumAnd(Enum left, Enum right)
	{
		return static_cast<Enum>(static_cast<std::uint32_t>(left) & static_cast<std::uint32_t>(right));
	}

	constexpr BufferUsage operator|(BufferUsage left, BufferUsage right)
	{
		return EnumOr(left, right);
	}

	constexpr TextureUsage operator|(TextureUsage left, TextureUsage right)
	{
		return EnumOr(left, right);
	}

	constexpr ResourceState operator|(ResourceState left, ResourceState right)
	{
		return EnumOr(left, right);
	}

	constexpr bool HasAny(ResourceState value, ResourceState mask)
	{
		return EnumAnd(value, mask) != ResourceState::Undefined;
	}

	enum class DescriptorType : std::uint8_t
	{
		Sampler,
		SampledTexture,
		StorageTexture,
		UniformBuffer,
		StorageBuffer,
		ReadOnlyStorageBuffer,
		AccelerationStructure,
	};

	enum class ShaderStageMask : std::uint32_t
	{
		None = 0,
		Vertex = 1u << 0,
		Fragment = 1u << 1,
		Compute = 1u << 2,
		Geometry = 1u << 3,
		Hull = 1u << 4,
		Domain = 1u << 5,
		Mesh = 1u << 6,
		Task = 1u << 7,
		RayGeneration = 1u << 8,
		Intersection = 1u << 9,
		AnyHit = 1u << 10,
		ClosestHit = 1u << 11,
		Miss = 1u << 12,
		Callable = 1u << 13,
		AllGraphics = (1u << 0) | (1u << 1) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7),
		All = 0x3fffu,
	};

	constexpr ShaderStageMask operator|(ShaderStageMask left, ShaderStageMask right)
	{
		return EnumOr(left, right);
	}

	enum class LoadOp : std::uint8_t
	{
		Load,
		Clear,
		Discard,
	};

	enum class StoreOp : std::uint8_t
	{
		Store,
		Discard,
	};

	enum class CompareOp : std::uint8_t
	{
		Never,
		Less,
		Equal,
		LessEqual,
		Greater,
		NotEqual,
		GreaterEqual,
		Always,
	};

	enum class StencilOp : std::uint8_t
	{
		Keep,
		Zero,
		Replace,
		IncrementClamp,
		DecrementClamp,
		Invert,
		IncrementWrap,
		DecrementWrap,
	};

	enum class BlendFactor : std::uint8_t
	{
		Zero,
		One,
		SourceColor,
		OneMinusSourceColor,
		DestinationColor,
		OneMinusDestinationColor,
		SourceAlpha,
		OneMinusSourceAlpha,
		DestinationAlpha,
		OneMinusDestinationAlpha,
	};

	enum class BlendOp : std::uint8_t
	{
		Add,
		Subtract,
		ReverseSubtract,
		Min,
		Max,
	};

	enum class ColorWriteMask : std::uint8_t
	{
		None = 0,
		Red = 1u << 0,
		Green = 1u << 1,
		Blue = 1u << 2,
		Alpha = 1u << 3,
		All = 0x0fu,
	};

	constexpr ColorWriteMask operator|(ColorWriteMask left, ColorWriteMask right)
	{
		return static_cast<ColorWriteMask>(static_cast<std::uint8_t>(left) | static_cast<std::uint8_t>(right));
	}

	enum class CullMode : std::uint8_t
	{
		None,
		Front,
		Back,
	};

	enum class FrontFace : std::uint8_t
	{
		CounterClockwise,
		Clockwise,
	};

	enum class PrimitiveTopology : std::uint8_t
	{
		PointList,
		LineList,
		LineStrip,
		TriangleList,
		TriangleStrip,
	};

	enum class Filter : std::uint8_t
	{
		Nearest,
		Linear,
	};

	enum class SamplerAddressMode : std::uint8_t
	{
		Repeat,
		MirroredRepeat,
		ClampToEdge,
		ClampToBorder,
	};

	enum class SampleCount : std::uint8_t
	{
		X1 = 1,
		X2 = 2,
		X4 = 4,
		X8 = 8,
		X16 = 16,
	};

	struct BlendAttachmentState
	{
		bool Enabled = false;
		BlendFactor SourceColor = BlendFactor::One;
		BlendFactor DestinationColor = BlendFactor::Zero;
		BlendOp ColorOperation = BlendOp::Add;
		BlendFactor SourceAlpha = BlendFactor::One;
		BlendFactor DestinationAlpha = BlendFactor::Zero;
		BlendOp AlphaOperation = BlendOp::Add;
		ColorWriteMask WriteMask = ColorWriteMask::All;
	};

	struct StencilFaceState
	{
		StencilOp Fail = StencilOp::Keep;
		StencilOp DepthFail = StencilOp::Keep;
		StencilOp Pass = StencilOp::Keep;
		CompareOp Compare = CompareOp::Always;
		std::uint32_t CompareMask = 0xffffffffu;
		std::uint32_t WriteMask = 0xffffffffu;
		std::uint32_t Reference = 0;
	};

	struct RasterState
	{
		CullMode Cull = CullMode::Back;
		FrontFace Winding = FrontFace::CounterClockwise;
		bool DepthClamp = false;
		bool Wireframe = false;
		// Depth bias added to each fragment's depth before the depth test: Constant in units of
		// the depth format's smallest resolvable step (rounded to a whole step on back ends
		// with an integer bias), Slope times the primitive's maximum depth slope. Positive
		// moves fragments towards a larger depth value (nearer with reverse-Z). 0 = none.
		float DepthBiasConstant = 0.0f;
		float DepthBiasSlope = 0.0f;
	};

	struct DepthStencilState
	{
		bool DepthTest = true;
		bool DepthWrite = true;
		CompareOp DepthCompare = CompareOp::LessEqual;
		bool StencilTest = false;
		StencilFaceState Front{};
		StencilFaceState Back{};
	};

	// Positive framebuffer rectangle, measured from the top-left; NDC stays +Y-up.
	struct Viewport
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
		float MinDepth = 0.0f;
		float MaxDepth = 1.0f;
	};

	struct ScissorRect
	{
		std::int32_t X = 0;
		std::int32_t Y = 0;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
	};

	// Shader-visible numeric class, independent of channel count and bit width.
	enum class SampledTextureClass : std::uint8_t
	{
		Undefined,
		Float,
		Uint,
		Sint,
	};

	struct DescriptorBindingDesc
	{
		std::uint32_t Binding = 0;
		DescriptorType Type = DescriptorType::SampledTexture;
		std::uint32_t Count = 1;
		ShaderStageMask Stages = ShaderStageMask::None;
		bool VariableCount = false;
		bool PartiallyBound = false;
		// Required exact view format for StorageTexture; Undefined for other descriptors.
		Format StorageTextureFormat = Format::Undefined;
		// SampledTexture only; other descriptors retain Float. Appended for aggregate compatibility.
		SampledTextureClass SampledClass = SampledTextureClass::Float;
		// SampledTexture and StorageTexture view shape (storage: Texture2D or Texture2DArray),
		// independent of descriptor Count. Other types retain Texture2D.
		TextureViewDimension SampledDimension = TextureViewDimension::Texture2D;
		// Bindless element contract (Sampler/SampledTexture only, requires
		// GraphicsCapabilities::BindlessDescriptors and PartiallyBound): elements may be
		// written after the table is bound and while submitted work is pending,
		// provided that pending work does not dynamically access the rewritten element.
		bool UpdateAfterBind = false;
		// SampledTexture only: a multisampled Texture2D (Texture2DMS in the shader). Views bound
		// to it must be of a texture with more than one sample; the shader loads samples by index.
		bool Multisampled = false;
	};

	struct DescriptorSchemaDesc
	{
		std::uint32_t Space = 0;
		std::vector<DescriptorBindingDesc> Bindings;
	};

	struct DescriptorLimits
	{
		std::uint32_t MaxSampledTexturesPerStage = 0;
		std::uint32_t MaxSamplersPerStage = 0;
		std::uint32_t MaxStorageTexturesPerStage = 0;
		std::uint32_t MaxUniformBuffersPerStage = 0;
		std::uint32_t MaxStorageBuffersPerStage = 0;
		std::uint32_t MaxBindlessSampledTextures = 0;
		std::uint32_t MaxBindlessSamplers = 0;
	};

	struct QueueCapabilities
	{
		bool DedicatedCompute = false;
		bool DedicatedTransfer = false;
		bool AsyncCompute = false;
	};

	struct VertexInputLimits
	{
		std::uint32_t MaxBindings = 0;
		std::uint32_t MaxAttributes = 0;
		std::uint32_t MaxBindingStride = 0;
		std::uint32_t MaxAttributeOffset = 0;
	};

	struct ComputeLimits
	{
		std::array<std::uint32_t, 3> MaxGroupCount{};
		std::array<std::uint32_t, 3> MaxGroupSize{};
		std::uint32_t MaxInvocations = 0;
	};

	struct GraphicsCapabilities
	{
		DescriptorLimits Descriptors;
		QueueCapabilities Queues;
		VertexInputLimits VertexInput;

		std::uint32_t MaxPushConstantBytes = 0;
		ComputeLimits Compute{};
		std::uint32_t MaxColorAttachments = 0;
		std::uint32_t MaxTextureArrayLayers = 0; // 0: not reported.
		std::uint32_t MaxSamples = 1;
		// Every sample count (SampleCount values ORed: bit 1 = one sample ... bit 16 = 16) that
		// colour and depth attachments both support and that can also be sampled as
		// Texture2DMS. MaxSamples is the largest framebuffer count and may exceed this set.
		std::uint32_t SampleCounts = 1;
		std::uint32_t SubgroupSize = 0;
		std::uint64_t MinUniformBufferOffsetAlignment = 1;
		std::uint64_t MinStorageBufferOffsetAlignment = 1;
		// Approximate ticks/second. Use Queue::GetTimestampInfo for support and precise conversion.
		std::uint64_t TimestampFrequency = 0;

		bool DescriptorIndexing = false;
		bool DescriptorBuffer = false;
		bool BufferDeviceAddress = false;
		bool IndirectCount = false;
		bool SubgroupOperations = false;
		bool MeshShaders = false;
		bool TaskShaders = false;
		bool TimestampQueries = false; // At least one family supports the RHI timestamp lifecycle.
		bool RayQuery = false;
		bool RayTracingPipeline = false;
		bool SparseResidency = false;
		bool MemoryBudget = false; // Driver estimates; allocator telemetry does not require this extension.
		bool BcTextureCompression = false;
		bool Etc2TextureCompression = false;
		bool AstcTextureCompression = false;
		// Backend can negotiate HDR color spaces; query each window for usable pairs.
		bool HdrSwapchain = false;
		bool SampledCubeArray = false; // Optional enabled device feature; not required by the baseline.
		// Anisotropic filtering (SamplerDesc::EnableAnisotropy, up to MaxSamplerAnisotropy).
		// Without it an anisotropic sampler is made with plain filtering.
		bool SamplerAnisotropy = false;
		float MaxSamplerAnisotropy = 1.0f;
		// Storage images in the extended formats (r16f, rg16f, r8, ...). Optional enabled feature.
		bool StorageImageExtendedFormats = false;
		// Partially bound, update-after-bind (including while unused elements are pending)
		// and nonuniformly indexed sampler/sampled-texture arrays. Optional; bindless
		// descriptor spaces are rejected without it. Size them with Descriptors.MaxBindless*.
		bool BindlessDescriptors = false;
	};

} // namespace Swim::Rhi
