#pragma once

#include "Engine/Systems/Renderer/GpuScene/RenderObjectFlags.h"

#include <cstdint>
#include <optional>
#include <string_view>

// Render masks: which kind of thing each pixel of the frame shows, so post effects can apply
// to the map but not the held item, only to players, only to emissive flashes and so on.
//
// Hosts tag objects with a layer in their RenderObjectFlags (MeshRenderer::Flags):
//
//   renderer.Flags = WithRenderMask(renderer.Flags, RenderMaskLayer::Viewmodel);
//
// Untagged geometry is World (terrain, props, feature geometry), pixels without geometry are
// Sky, and untagged first-person overlay objects (RenderObjectFlags::Overlay) are Viewmodel.
//
// Feature geometry (RenderFeature::DrawGeometry) has no scene object to tag: its opaque
// program writes the layer's reserved object id instead (ForwardMaskObject(layer) in
// ForwardFrame.slang, RenderMaskObjectId here), e.g. first-person hands drawn by a feature:
//
//   return ForwardOpaqueWrite(lit, surface, ForwardMaskObject(1u /* Viewmodel */), clip, previous);
// The renderer builds the mask only on frames whose looks select layers (ScreenLooks):
// one pass over the GPU scene's rows into a small hash table of tagged object ids, then one
// pass over the frame's object id target. Transparent surfaces and particles take the layer
// of the opaque pixel behind them.
namespace Engine
{

	enum class RenderMaskLayer : std::uint32_t
	{
		World = 0, // Untagged geometry.
		Viewmodel = 1,
		Entity = 2,
		Player = 3,
		Projectile = 4,
		Emissive = 5, // Muzzle flashes, glowing parts.
		Terrain = 6,  // For hosts that tell terrain apart from other world geometry.
		Custom = 7,
		Sky = 8, // No geometry.
	};

	inline constexpr std::uint32_t RenderMaskLayerCount = 9;
	inline constexpr std::uint32_t RenderMaskShift = 12;

	// A set of layers (bit 1 << layer); All selects every pixel.
	inline constexpr std::uint32_t RenderMaskAll = (1u << RenderMaskLayerCount) - 1u;

	constexpr std::uint32_t RenderMaskBit(RenderMaskLayer layer)
	{
		return 1u << static_cast<std::uint32_t>(layer);
	}

	// The object id feature geometry writes to be drawn on a layer (World to Custom): above every
	// scene object id and exact in the R32Float object id target. Matches ForwardMaskObject.
	inline constexpr std::uint32_t RenderMaskObjectBase = 0xFFFFF0u;
	static_assert(RenderMaskObjectBase + 8u < (1u << 24), "the target stores id + 1 as a float");

	constexpr std::uint32_t RenderMaskObjectId(RenderMaskLayer layer)
	{
		return RenderMaskObjectBase + (static_cast<std::uint32_t>(layer) & 7u);
	}

	// The flags with their mask layer replaced (World and Sky clear the tag).
	constexpr Swim::Render::RenderObjectFlags WithRenderMask(Swim::Render::RenderObjectFlags flags, RenderMaskLayer layer)
	{
		const auto value = static_cast<std::uint32_t>(layer);
		const std::uint32_t tag = value >= 1u && value <= 7u ? value << RenderMaskShift : 0u;
		const std::uint32_t kept = static_cast<std::uint32_t>(flags) & ~static_cast<std::uint32_t>(Swim::Render::RenderObjectFlags::MaskLayerMask);
		return static_cast<Swim::Render::RenderObjectFlags>(kept | tag);
	}

	constexpr RenderMaskLayer GetRenderMask(Swim::Render::RenderObjectFlags flags)
	{
		return static_cast<RenderMaskLayer>(
			(static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(Swim::Render::RenderObjectFlags::MaskLayerMask)) >>
			RenderMaskShift);
	}

	// "world", "viewmodel", "entity", "player", "projectile", "emissive", "terrain", "custom", "sky".
	std::string_view ToString(RenderMaskLayer layer);

	std::optional<RenderMaskLayer> ParseRenderMaskLayer(std::string_view name);

	// A layer set from names separated by commas or spaces; "all" and "" select everything,
	// and a leading "!" or "-" inverts the set ("!viewmodel": everything but the held item).
	// Unknown names are skipped.
	std::uint32_t ParseRenderMaskSet(std::string_view text);

} // namespace Engine
