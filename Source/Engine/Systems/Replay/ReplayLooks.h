#pragma once

#include "Engine/Systems/Replay/ReplayTypes.h"

#include <cstdint>

namespace Swim::Replay
{

	// The editing looks a clip's effects drive (EffectState::Look), mirrored by the renderer's
	// ScreenLookSettings (Engine::ApplySequenceLooks). Values are display-referred: thresholds
	// compare the frame's 0..1 brightness. Mask fields are render mask layer sets
	// (bit 1 << layer: 0 world, 1 viewmodel, 2 entity, 3 player, 4 projectile, 5 emissive,
	// 6 terrain, 7 custom, 8 sky; Engine::RenderMaskLayer).
	inline constexpr std::uint32_t LookMaskAll = 0x1ffu;

	struct LookState
	{
		// Glow (deep: multi-scale and wide; simple: tight).
		float Glow = 0.0f; // 0..4.
		bool GlowDeep = true;
		float GlowRadius = 0.5f;
		float GlowThreshold = 0.6f;
		float GlowExposure = 0.0f; // Stops.
		Vec3 GlowTint{ 1.0f, 1.0f, 1.0f };
		float GlowSaturation = 1.0f;
		std::uint32_t GlowMask = LookMaskAll;

		float Halation = 0.0f; // 0..2.
		float HalationThreshold = 0.7f;
		float HalationRadius = 0.35f;
		Vec3 HalationTint{ 1.0f, 0.3f, 0.08f };

		float FilmBloom = 0.0f; // 0..1.
		float FilmBloomRadius = 0.6f;
		float FilmBloomThreshold = 0.35f;

		float GodRays = 0.0f; // 0..2.
		bool GodRaysSun = true;
		Vec2 GodRaysCenter{ 0.5f, 0.2f };
		float GodRaysLength = 0.6f;
		float GodRaysThreshold = 0.5f;
		Vec3 GodRaysTint{ 1.0f, 0.9f, 0.75f };

		float PixelSort = 0.0f; // 0..1.
		float SortLower = 0.35f;
		float SortUpper = 1.0f;
		float SortAngle = 90.0f;
		float SortLength = 0.25f;
		bool SortReverse = false;
		std::uint32_t SortMask = LookMaskAll;

		float Datamosh = 0.0f; // 0..1.
		float MoshBlock = 16.0f;
		float MoshMotion = 1.0f;
		float MoshRefresh = 0.05f;

		float LensDistortion = 0.0f; // -0.3..1 (barrel > 0).
		bool LensCompensate = true;
		float LensEdgeWarp = 0.0f;
		float LensChromatic = 0.0f; // Edge-weighted colour split.

		float CurveBlack = 0.0f;
		float CurveWhite = 1.0f;
		float CurveContrast = 0.0f; // -1..1.
		float CurvePivot = 0.5f;
		Vec3 CurveBend{ 0.0f, 0.0f, 0.0f };
		float CurveMatte = 0.0f;

		// Depth fog over the scene (the renderer's screen-space fog, replacing the host's while on).
		float Fog = 0.0f; // 0..1 most cover.
		float FogStart = 8.0f; // Metres.
		float FogEnd = 80.0f;
		Vec3 FogColor{ 0.6f, 0.65f, 0.75f };

		// Glowing trails along moving nodes (drawn by the host from the recorded paths:
		// Engine::ApplySequenceTrails).
		float Trails = 0.0f;	   // Intensity; 0 = off.
		float TrailSeconds = 0.5f; // How far back the trail reaches.
		float TrailWidth = 3.0f;   // Pixels at 1080p.
		float TrailGlow = 4.0f;
		Vec3 TrailColor{ 1.0f, 0.6f, 0.2f };
		std::uint32_t TrailMask = 1u << 4; // Which nodes: projectiles by default.

		bool operator==(const LookState&) const = default;
	};

	// Two layers' looks (an adjustment clip over a clip): each look comes from the stronger
	// layer and amounts add (clamped); lens and curves from the upper layer when it sets them.
	LookState CombineLooks(const LookState& below, const LookState& above);

} // namespace Swim::Replay
