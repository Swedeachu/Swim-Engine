#pragma once
#include <cstddef>
#include <cstdint>

namespace Swim::Render
{

	// Shaders/Slang/PathTracing/RtRecords.slang mirrors these.
	struct RtVertex
	{
		float Position[3] = { 0.0f, 0.0f, 0.0f };
		std::uint32_t Normal = 0;  // Octahedral snorm16x2.
		float Uv[2] = { 0.0f, 0.0f };
		std::uint32_t Tangent = 0; // Octahedral snorm16x2, or a linear RGBA8 tint (RtInstanceFlags::Voxel).
		std::uint32_t Material = 0xFFFFFFu; // Palette entry (bits 0-23), tangent sign (bit 31).
	};

	struct RtInstanceRecord
	{
		std::uint32_t VertexBase = 0;
		std::uint32_t IndexBase = 0;
		std::uint32_t Material = 0;
		std::uint32_t Flags = 0;
		std::uint32_t ObjectId = 0;
		std::uint32_t Reserved[3] = {};
	};

	struct RtPaletteEntry
	{
		std::uint32_t Layer = 0; // Bits 0-15 layer; RtPaletteAlphaTest, RtPaletteTinted, RtPaletteNoSurfaceMaps.
		float Roughness = 1.0f;
		float Metallic = 0.0f;
		float Emission = 0.0f;
	};

	namespace RtInstanceFlags
	{
		constexpr std::uint32_t Voxel = 1u << 0;
		constexpr std::uint32_t DoubleSided = 1u << 1;
		constexpr std::uint32_t AlphaTest = 1u << 2;
		constexpr std::uint32_t Emissive = 1u << 3;
	} // namespace RtInstanceFlags

	constexpr std::uint32_t RtVertexInstanceMaterial = 0xFFFFFFu;
	constexpr std::uint32_t RtVertexTangentSign = 1u << 31;
	constexpr std::uint32_t RtPaletteAlphaTest = 1u << 16;
	constexpr std::uint32_t RtPaletteTinted = 1u << 17;
	constexpr std::uint32_t RtPaletteNoSurfaceMaps = 1u << 18; // Keeps the entry's values where surface maps are set.

	// TLAS instance masks.
	namespace RtMask
	{
		constexpr std::uint8_t Opaque = 0x01;
		constexpr std::uint8_t AlphaTested = 0x02;
		constexpr std::uint8_t Translucent = 0x04; // Not traced by the integrator yet.
		// Seen by primary-visibility passes only (the texel detail pass): the integrator's rays
		// skip it, so far geometry costs builds and memory but no tracing.
		constexpr std::uint8_t Distant = 0x08;
		constexpr std::uint8_t Traced = Opaque | AlphaTested;
	} // namespace RtMask

	static_assert(sizeof(RtVertex) == 32);
	static_assert(sizeof(RtInstanceRecord) == 32);
	static_assert(sizeof(RtPaletteEntry) == 16);

} // namespace Swim::Render
