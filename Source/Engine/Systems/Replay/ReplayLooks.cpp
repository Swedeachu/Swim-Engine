#include "Engine/Systems/Replay/ReplayLooks.h"

#include <algorithm>
#include <cmath>

namespace Swim::Replay
{

	LookState CombineLooks(const LookState& below, const LookState& above)
	{
		// Each look's group comes from the layer where it is stronger; lens and curves from the
		// layer above when it sets them.
		LookState e = below;
		const LookState& a = below;
		const LookState& b = above;

		if (b.Glow > a.Glow)
		{
			e.GlowDeep = b.GlowDeep;
			e.GlowRadius = b.GlowRadius;
			e.GlowThreshold = b.GlowThreshold;
			e.GlowExposure = b.GlowExposure;
			e.GlowTint = b.GlowTint;
			e.GlowSaturation = b.GlowSaturation;
			e.GlowMask = b.GlowMask;
		}

		e.Glow = std::min(a.Glow + b.Glow, 4.0f);

		if (b.Halation > a.Halation)
		{
			e.HalationThreshold = b.HalationThreshold;
			e.HalationRadius = b.HalationRadius;
			e.HalationTint = b.HalationTint;
		}

		e.Halation = std::min(a.Halation + b.Halation, 2.0f);

		if (b.FilmBloom > a.FilmBloom)
		{
			e.FilmBloomRadius = b.FilmBloomRadius;
			e.FilmBloomThreshold = b.FilmBloomThreshold;
		}

		e.FilmBloom = std::min(a.FilmBloom + b.FilmBloom, 1.0f);

		if (b.GodRays > a.GodRays)
		{
			e.GodRaysSun = b.GodRaysSun;
			e.GodRaysCenter = b.GodRaysCenter;
			e.GodRaysLength = b.GodRaysLength;
			e.GodRaysThreshold = b.GodRaysThreshold;
			e.GodRaysTint = b.GodRaysTint;
		}

		e.GodRays = std::min(a.GodRays + b.GodRays, 2.0f);

		if (b.PixelSort > a.PixelSort)
		{
			e.PixelSort = b.PixelSort;
			e.SortLower = b.SortLower;
			e.SortUpper = b.SortUpper;
			e.SortAngle = b.SortAngle;
			e.SortLength = b.SortLength;
			e.SortReverse = b.SortReverse;
			e.SortMask = b.SortMask;
		}

		if (b.Datamosh > a.Datamosh)
		{
			e.Datamosh = b.Datamosh;
			e.MoshBlock = b.MoshBlock;
			e.MoshMotion = b.MoshMotion;
			e.MoshRefresh = b.MoshRefresh;
		}

		if (b.LensDistortion != 0.0f || b.LensEdgeWarp > 0.0f || b.LensChromatic > 0.0f)
		{
			e.LensDistortion = std::clamp(a.LensDistortion + b.LensDistortion, -0.3f, 1.0f);
			e.LensCompensate = b.LensCompensate;
			e.LensEdgeWarp = std::min(a.LensEdgeWarp + b.LensEdgeWarp, 1.0f);
			e.LensChromatic = std::min(a.LensChromatic + b.LensChromatic, 0.1f);
		}

		const LookState neutral;

		if (b.CurveBlack != neutral.CurveBlack || b.CurveWhite != neutral.CurveWhite || b.CurveContrast != neutral.CurveContrast ||
			b.CurveBend != neutral.CurveBend || b.CurveMatte != neutral.CurveMatte)
		{
			e.CurveBlack = b.CurveBlack;
			e.CurveWhite = b.CurveWhite;
			e.CurveContrast = b.CurveContrast;
			e.CurvePivot = b.CurvePivot;
			e.CurveBend = b.CurveBend;
			e.CurveMatte = b.CurveMatte;
		}

		if (b.Fog > a.Fog)
		{
			e.Fog = b.Fog;
			e.FogStart = b.FogStart;
			e.FogEnd = b.FogEnd;
			e.FogColor = b.FogColor;
		}

		if (b.Trails > a.Trails)
		{
			e.Trails = b.Trails;
			e.TrailSeconds = b.TrailSeconds;
			e.TrailWidth = b.TrailWidth;
			e.TrailGlow = b.TrailGlow;
			e.TrailColor = b.TrailColor;
			e.TrailMask = b.TrailMask;
		}

		return e;
	}

} // namespace Swim::Replay
