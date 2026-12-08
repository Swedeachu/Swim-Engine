#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// Electric arcs at human scale (a stun gun, a shorting cable, current crawling over a
	// body): drawn immediate-mode, each one submitted every frame it should show. An arc is
	// a jagged channel (midpoint displacement, a few short forks) that re-forms many times a
	// second from a seed bucketed by time, so it crawls and flickers like real current rather
	// than sliding; its brightness jumps between shapes and now and then drops out. Drawn in
	// the Forward+ transparent pass as additive camera-facing ribbons: a white-hot core
	// inside a wide glow of the arc's colour, bright enough that bloom carries the halo.
	// (The sky's lightning is Engine::Lightning: one bolt per strike with return strokes.)
	// Program: ElectricArcs.
	class ElectricArcs final : public RenderFeature
	{

	  public:

		struct Arc
		{
			std::array<float, 3> Start{ 0.0f, 0.0f, 0.0f };
			std::array<float, 3> End{ 0.0f, 1.0f, 0.0f };
			std::array<float, 3> Color{ 0.35f, 0.7f, 1.0f }; // The glow (linear); the core burns white.
			float Width = 0.015f;							 // m: core width.
			float Intensity = 1.0f;
			float Jaggedness = 0.24f; // Sideways offset per subdivision, as a share of the segment.
			float Branching = 0.5f;	  // 0..1: how many forks split off.
			float Rate = 24.0f;		  // Times a second the channel re-forms.
			std::uint32_t Seed = 1;
		};

		struct SettingsData
		{
			float Radiance = 45.0f;		 // Core radiance at intensity 1.
			float GlowWidth = 7.0f;		 // Glow ribbon width relative to the core.
			float GlowIntensity = 0.16f; // Glow radiance relative to the core.
			float CoreSharpness = 3.0f;
			float Flicker = 0.55f; // 0..1: how much the brightness jumps between shapes.
		};

		SettingsData Settings;

		// Draws an arc in the next rendered frame only.
		void Draw(const Arc& arc);

		std::size_t GetQueued() const { return pending.size(); }

		std::string_view GetName() const override { return "ElectricArcs"; }

		std::uint32_t GetGeometryPasses() const override;

		RenderGeometryResources PrepareGeometry(RenderFeatureContext& context) override;

		void DrawGeometry(RenderFeatureDrawContext& context) override;

	  private:

		void Build(const Arc& arc, float time);

		std::vector<Arc> pending;
		std::vector<std::array<float, 4>> upload; // Three per segment: start + width, end + intensity, colour.
		Swim::Render::GraphBuffer segments{};
		std::uint32_t segmentCount = 0;

	};

} // namespace Engine
