#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// Things made of light, and things coming apart. Set the lists and Time every frame;
	// what is in them is drawn, also in the views through portals.
	//
	//   Deck     a hard-light slab that unfolds along its path, between bright edges
	//   Field    an upright veil between its left and right edges
	//   Stream   a carrying tube: a skin around a smooth volume (what a ray passes through of
	//            it is worked out for each pixel), with filaments that wind along in it and
	//            glowing motes, most of them where its path starts
	//            These three are woven of the same: folding filaments, mist, threads with
	//            sparks on them and motes. Along decks and streams, soft pulses run too.
	//   Ray      a thin camera-facing beam: a white-hot core in a flickering sheath
	//   Trail    a line inlaid in a surface, dark until its colour fills it up to Front
	//   Pieces   a box or a ball that breaks into glowing tiles, which lift off and burn out
	//
	// All but the pieces are in the transparent pass and mostly additive, so their order
	// hardly matters; the pieces are lit in the opaque pass. Programs: EnergySurface, EnergyDissolve.
	class EnergySurfaces final : public RenderFeature
	{

	  public:

		using Float3 = std::array<float, 3>;

		enum class Kind : std::uint32_t
		{
			Deck,
			Field,
			Stream,
			Ray,
			Trail,
		};

		struct Surface
		{
			Kind Type = Kind::Deck;
			Float3 Center{ 0.0f, 0.0f, 0.0f };
			// Half its size along each of its axes. Forward is the way it flows. A field has no
			// thickness (Forward is ignored), a trail neither (Up is ignored); a stream's or
			// ray's radius is Right's length.
			Float3 Right{ 1.0f, 0.0f, 0.0f };
			Float3 Up{ 0.0f, 1.0f, 0.0f };
			Float3 Forward{ 0.0f, 0.0f, 1.0f };
			Float3 Color{ 1.0f, 1.0f, 1.0f };
			Float3 Accent{ 1.0f, 1.0f, 1.0f };
			float Strength = 1.0f;
			float Flow = 1.0f;	   // m/s along Forward.
			float Start = 0.0f;	   // Of its path's length, at its back end: patterns go on from one run to the next.
			float Front = 1.0e6f;  // How much of the path is there (a trail: is lit).
		};

		// An oval hole in what trails lie on (an open portal): half its size along each axis.
		struct Opening
		{
			Float3 Center{ 0.0f, 0.0f, 0.0f };
			Float3 Right{ 1.0f, 0.0f, 0.0f };
			Float3 Up{ 0.0f, 1.0f, 0.0f };
		};

		// Shown in decks and fields near it.
		struct Touch
		{
			Float3 Position{ 0.0f, 0.0f, 0.0f };
			float Radius = 1.0f;
		};

		// A unit box or ball (0.5 from its middle to its sides) under a transform.
		struct Piece
		{
			std::array<float, 12> Transform{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 }; // Row-major 3x4.
			bool Ball = false;
			Float3 Color{ 0.5f, 0.5f, 0.5f };
			Float3 Glow{ 1.0f, 1.0f, 1.0f };
			float Amount = 0.0f; // 0 whole, 1 gone.
			float Seed = 0.0f;
		};

		static constexpr std::size_t MaxTouches = 32;

		std::vector<Surface> Surfaces;
		std::vector<Touch> Touches; // The first MaxTouches.
		std::vector<Piece> Pieces;
		std::vector<Opening> Openings;
		float Time = 0.0f;

		std::string_view GetName() const override { return "Energy surfaces"; }

		std::uint32_t GetGeometryPasses() const override;

		bool DrawsInPortals() const override { return true; }

		RenderGeometryResources PrepareGeometry(RenderFeatureContext& context) override;

		void DrawGeometry(RenderFeatureDrawContext& context) override;

	  private:

		// What this frame's buffers hold.
		std::vector<Kind> kinds;
		std::vector<bool> balls;
		std::uint32_t trailCount = 0;
		Swim::Render::GraphBuffer surfaceBuffer{};
		Swim::Render::GraphBuffer touchBuffer{};
		Swim::Render::GraphBuffer pieceBuffer{};

	};

} // namespace Engine
