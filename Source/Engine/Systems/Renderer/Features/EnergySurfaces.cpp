#include "Engine/Systems/Renderer/Features/EnergySurfaces.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Engine
{

	namespace
	{

		using Float4 = std::array<float, 4>;

		// EnergySurface.slang has the same layouts and vertex counts.
		struct SurfaceRecord
		{
			Float4 Center; // w: its kind.
			Float4 Right;
			Float4 Up;
			Float4 Forward;
			Float4 Color;  // w: strength.
			Float4 Accent; // w: flow.
			Float4 Path;   // x: start; y: front; z: the number of openings; w: where they are among the touches.
		};

		struct PieceRecord
		{
			std::array<float, 12> Transform;
			Float4 Color; // w: 1 for a ball.
			Float4 Glow;  // w: amount.
			Float4 Extra; // x: seed.
		};

		static_assert(sizeof(SurfaceRecord) == 112 && sizeof(PieceRecord) == 96);

		// Its side and both ends, its filaments and its motes.
		constexpr std::uint32_t StreamVertices = 48 * (6 + 3 + 3) + 4 * 128 * 6 + 1024 * 6;
		constexpr std::uint32_t BoxPieceVertices = 6 * 9 * 9 * 6;
		constexpr std::uint32_t BallPieceVertices = 36 * 18 * 6;

		std::uint32_t CountOf(EnergySurfaces::Kind kind)
		{
			switch (kind)
			{
			case EnergySurfaces::Kind::Deck:
				return 36;
			case EnergySurfaces::Kind::Stream:
				return StreamVertices;
			default:
				return 6;
			}
		}

		Float4 With(const EnergySurfaces::Float3& v, float w = 0.0f)
		{
			return { v[0], v[1], v[2], w };
		}

		struct Constants
		{
			std::uint32_t Index = 0;
			std::uint32_t Batch = 0; // 1: each six vertices are the next one.
			std::uint32_t Reserved[2]{};
		};

	} // namespace

	std::uint32_t EnergySurfaces::GetGeometryPasses() const
	{
		return (Surfaces.empty() ? 0u : RenderGeometryPassBit(RenderGeometryPass::Transparent)) |
			(Pieces.empty() ? 0u : RenderGeometryPassBit(RenderGeometryPass::Opaque));
	}

	RenderGeometryResources EnergySurfaces::PrepareGeometry(RenderFeatureContext& context)
	{
		kinds.clear();
		trailCount = 0;
		balls.clear();
		auto& graph = context.Graph();
		const auto usage = Swim::Rhi::BufferUsage::Storage;
		const float time = std::fmod(Time, 3600.0f);
		RenderGeometryResources resources;

		if (!Surfaces.empty())
		{
			std::vector<SurfaceRecord> records;
			records.reserve(Surfaces.size());
			const std::size_t touchCount = std::min(Touches.size(), MaxTouches);

			// Trails first: they lie on things, behind the rest, and are drawn all at once.
			std::vector<const Surface*> ordered;
			ordered.reserve(Surfaces.size());

			for (const Surface& surface : Surfaces)
			{
				ordered.push_back(&surface);
			}

			const auto rest = std::stable_partition(ordered.begin(), ordered.end(),
				[](const Surface* surface)
				{
					return surface->Type == Kind::Trail;
				});
			trailCount = static_cast<std::uint32_t>(rest - ordered.begin());

			for (const Surface* one : ordered)
			{
				const Surface& surface = *one;
				records.push_back({ With(surface.Center, float(surface.Type)), With(surface.Right), With(surface.Up),
					With(surface.Forward), With(surface.Color, std::max(surface.Strength, 0.0f)), With(surface.Accent, surface.Flow),
					{ surface.Start, surface.Front, float(Openings.size()), float(1 + touchCount) } });
				kinds.push_back(surface.Type);
			}

			// The time and how many there are come first.
			std::vector<Float4> touches{ { time, float(touchCount), 0.0f, 0.0f } };

			for (std::size_t i = 0; i < touchCount; ++i)
			{
				touches.push_back(With(Touches[i].Position, std::max(Touches[i].Radius, 0.01f)));
			}

			for (const Opening& opening : Openings)
			{
				touches.push_back(With(opening.Center));
				touches.push_back(With(opening.Right));
				touches.push_back(With(opening.Up));
			}

			surfaceBuffer = graph.CreateUpload(std::as_bytes(std::span(records)), "Energy surfaces", usage, 16);
			touchBuffer = graph.CreateUpload(std::as_bytes(std::span(touches)), "Energy touches", usage, 16);
			resources.Buffers.push_back(surfaceBuffer);
			resources.Buffers.push_back(touchBuffer);
		}

		if (!Pieces.empty())
		{
			std::vector<PieceRecord> records;
			records.reserve(Pieces.size());

			for (const Piece& piece : Pieces)
			{
				records.push_back({ piece.Transform, With(piece.Color, piece.Ball ? 1.0f : 0.0f),
					With(piece.Glow, std::clamp(piece.Amount, 0.0f, 1.0f)), { piece.Seed, 0.0f, 0.0f, 0.0f } });
				balls.push_back(piece.Ball);
			}

			pieceBuffer = graph.CreateUpload(std::as_bytes(std::span(records)), "Energy pieces", usage, 16);
			resources.Buffers.push_back(pieceBuffer);
		}

		return resources;
	}

	void EnergySurfaces::DrawGeometry(RenderFeatureDrawContext& context)
	{
		Constants constants;

		if (context.Pass() == RenderGeometryPass::Transparent)
		{
			if (trailCount > 0)
			{
				constants.Batch = 1;
				context.Program("EnergySurface")
					.Buffer("Surfaces", surfaceBuffer)
					.Buffer("Touches", touchBuffer)
					.Constants(constants)
					.Draw(trailCount * 6u);
				constants.Batch = 0;
				constants.Index = trailCount;
			}

			for (const Kind kind : std::span(kinds).subspan(trailCount))
			{
				context.Program("EnergySurface")
					.Buffer("Surfaces", surfaceBuffer)
					.Buffer("Touches", touchBuffer)
					.Constants(constants)
					.Draw(CountOf(kind));
				++constants.Index;
			}
		}
		else if (context.Pass() == RenderGeometryPass::Opaque)
		{
			for (const bool ball : balls)
			{
				context.Program("EnergyDissolve")
					.Buffer("Pieces", pieceBuffer)
					.Constants(constants)
					.Draw(ball ? BallPieceVertices : BoxPieceVertices);
				++constants.Index;
			}
		}
	}

} // namespace Engine
