#include "Engine/Systems/Replay/Runtime/SequenceLooks.h"

#include <algorithm>
#include <cmath>
#include <variant>

namespace Engine
{

	namespace
	{

		constexpr double TrailStepsPerSecond = 60.0;
		constexpr std::size_t TrailCacheSteps = 600;

		std::array<float, 3> ToArray(const Swim::Replay::Vec3& v)
		{
			return { v[0], v[1], v[2] };
		}

	} // namespace

	void ApplySequenceLooks(const Swim::Replay::LookState& e, RenderSettings& settings)
	{
		auto& l = settings.Looks;
		l.Glow.Amount = e.Glow;
		l.Glow.Deep = e.GlowDeep;
		l.Glow.Radius = e.GlowRadius;
		l.Glow.Threshold = e.GlowThreshold;
		l.Glow.Exposure = e.GlowExposure;
		l.Glow.Tint = ToArray(e.GlowTint);
		l.Glow.Saturation = e.GlowSaturation;
		l.Glow.Mask = e.GlowMask;
		l.Halation.Amount = e.Halation;
		l.Halation.Threshold = e.HalationThreshold;
		l.Halation.Radius = e.HalationRadius;
		l.Halation.Tint = ToArray(e.HalationTint);
		l.FilmBloom.Amount = e.FilmBloom;
		l.FilmBloom.Radius = e.FilmBloomRadius;
		l.FilmBloom.Threshold = e.FilmBloomThreshold;
		l.GodRays.Amount = e.GodRays;
		l.GodRays.FollowSun = e.GodRaysSun;
		l.GodRays.Center = { e.GodRaysCenter[0], e.GodRaysCenter[1] };
		l.GodRays.Length = e.GodRaysLength;
		l.GodRays.Threshold = e.GodRaysThreshold;
		l.GodRays.Tint = ToArray(e.GodRaysTint);
		l.PixelSort.Amount = e.PixelSort;
		l.PixelSort.Lower = e.SortLower;
		l.PixelSort.Upper = e.SortUpper;
		l.PixelSort.Angle = e.SortAngle;
		l.PixelSort.Length = e.SortLength;
		l.PixelSort.Reverse = e.SortReverse;
		l.PixelSort.Mask = e.SortMask;
		l.Datamosh.Amount = e.Datamosh;
		l.Datamosh.Block = e.MoshBlock;
		l.Datamosh.Motion = e.MoshMotion;
		l.Datamosh.Refresh = e.MoshRefresh;
		l.Lens.Distortion = e.LensDistortion;
		l.Lens.Compensate = e.LensCompensate;
		l.Lens.EdgeWarp = e.LensEdgeWarp;
		l.Lens.EdgeChromatic = e.LensChromatic;
		l.Curves.BlackPoint = e.CurveBlack;
		l.Curves.WhitePoint = e.CurveWhite;
		l.Curves.Contrast = e.CurveContrast;
		l.Curves.Pivot = e.CurvePivot;
		l.Curves.Bend = ToArray(e.CurveBend);
		l.Curves.Matte = e.CurveMatte;
		l.Trails.clear();

		if (e.Fog > 0.0f)
		{
			// The scene fog as a depth fog: smooth from FogStart to FogEnd, at most Fog cover.
			auto& fog = settings.ScreenSpace.Fog;
			fog.Enabled = true;
			fog.Curve = FogCurve::Smooth;
			fog.Color = ToArray(e.FogColor);
			fog.SunColor = { 0.0f, 0.0f, 0.0f };
			fog.StartDistance = std::max(e.FogStart, 0.0f);
			fog.EndDistance = std::max(e.FogEnd, fog.StartDistance + 0.1f);
			fog.MaxDistance = std::max(fog.MaxDistance, fog.EndDistance + 1.0f);
			fog.MaxOpacity = std::clamp(e.Fog, 0.0f, 1.0f);
		}
	}

	const SequenceTrails::Sample& SequenceTrails::At(Swim::Replay::ReplayPlayer& player, std::int64_t step, std::uint32_t mask)
	{
		if (const auto found = cache.find(step); found != cache.end())
		{
			return found->second;
		}

		if (cache.size() >= TrailCacheSteps)
		{
			cache.clear();
		}

		Sample sample;
		const auto maskKey = player.GetNames().Find("mask");

		if (maskKey)
		{
			const Swim::Replay::ReplayView view = player.Peek(double(step) / TrailStepsPerSecond);
			const auto find = [&](Swim::Replay::NodeId id) -> const Swim::Replay::NodeState*
			{
				const auto it = std::lower_bound(view.Nodes.begin(), view.Nodes.end(), id,
					[](const Swim::Replay::NodeState& n, Swim::Replay::NodeId value)
					{
						return n.Id < value;
					});
				return it != view.Nodes.end() && it->Id == id ? &*it : nullptr;
			};

			for (const auto& node : view.Nodes)
			{
				const Swim::Replay::Value* value = node.Find(*maskKey);
				const std::int64_t* layer = value ? std::get_if<std::int64_t>(value) : nullptr;

				if (layer && *layer >= 0 && *layer < 32 && ((mask >> *layer) & 1u) != 0u && node.Visible)
				{
					Swim::Replay::Transform world = node.Pose;
					Swim::Replay::NodeId parent = node.Parent;

					for (int depth = 0; parent != Swim::Replay::NoNode && depth < 64; ++depth)
					{
						const Swim::Replay::NodeState* p = find(parent);

						if (!p)
						{
							break;
						}

						world = Swim::Replay::Compose(p->Pose, world);
						parent = p->Parent;
					}

					sample.Nodes.emplace_back(node.Id, ToArray(world.Position));
				}
			}
		}

		return cache.emplace(step, std::move(sample)).first->second;
	}

	void SequenceTrails::Apply(
		const Swim::Replay::LookState& look, Swim::Replay::ReplayPlayer& player, double timelineTime, RenderSettings& settings)
	{
		settings.Looks.Trails.clear();

		if (!(look.Trails > 0.0f) || !player.IsOpen())
		{
			return;
		}

		if (cachedPlayer != &player || cachedMask != look.TrailMask)
		{
			cache.clear();
			cachedPlayer = &player;
			cachedMask = look.TrailMask;
		}

		const double now = timelineTime;
		const auto last = static_cast<std::int64_t>(std::floor(now * TrailStepsPerSecond));
		const auto steps = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::max(look.TrailSeconds, 0.0f) * TrailStepsPerSecond), 1, 120);
		// Every node's points, oldest first; a node missing from a step breaks its trail there.
		std::map<Swim::Replay::NodeId, std::vector<std::array<float, 3>>> paths;

		for (std::int64_t step = std::max<std::int64_t>(last - steps, 0); step <= last; ++step)
		{
			for (const auto& [id, position] : At(player, step, look.TrailMask).Nodes)
			{
				paths[id].push_back(position);
			}
		}

		for (auto& [id, points] : paths)
		{
			if (points.size() < 2)
			{
				continue;
			}

			ScreenLookSettings::Trail trail;
			trail.Points = std::move(points);
			trail.Color = ToArray(look.TrailColor);
			trail.Width = look.TrailWidth;
			trail.Glow = look.TrailGlow;
			trail.Intensity = look.Trails;
			settings.Looks.Trails.push_back(std::move(trail));
		}
	}

} // namespace Engine
