#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// Thick liquid: blobs in the air that run together, and the wet coat they leave on flat
	// faces. Set the lists every frame; what is in them is drawn lit in the opaque pass, also
	// in the views through portals.
	//
	//   blobs    Each is a quad whose pixels trace the surface shared with its nearest
	//            neighbours and write its depth, so near ones join smoothly. Each can be
	//            stretched and squashed, with ripples that run over it.
	//   sheets   A face with a grid of cells, each with a kind and an amount. The amounts are
	//            filtered smoothly, so the coat has soft, rounded edges whatever the cell size.
	//
	// Programs: GelBlobs, GelSheets.
	class GelSurfaces final : public RenderFeature
	{

	  public:

		using Float3 = std::array<float, 3>;

		static constexpr std::size_t KindCount = 3;
		static constexpr float CellSize = 0.25f; // Metres.
		static constexpr std::uint8_t MaxAmount = 63;
		static constexpr std::uint8_t CoatAmount = 20; // From here on a cell counts as coated.

		struct Blob
		{
			Float3 Position{ 0.0f, 0.0f, 0.0f };
			Float3 Previous{ 0.0f, 0.0f, 0.0f }; // A frame ago.
			float Radius = 0.15f;
			std::uint32_t Kind = 0;
			// The logarithm of how it is stretched: a symmetric matrix (xx, yy, zz, xy, xz, yz),
			// up to about 0.5 in all. Its volume stays the same if the first three add up to zero.
			std::array<float, 6> Stretch{};
			float Ripple = 0.0f; // How high the ripples are, of its radius.
			float Phase = 0.0f;	 // Where they are: they run as it grows.
		};

		struct Sheet
		{
			Float3 Origin{ 0.0f, 0.0f, 0.0f }; // The corner where its first cell starts.
			Float3 Right{ 1.0f, 0.0f, 0.0f };  // Unit axes.
			Float3 Up{ 0.0f, 1.0f, 0.0f };
			Float3 Normal{ 0.0f, 0.0f, 1.0f };
			std::uint32_t Columns = 0;
			std::uint32_t Rows = 0;
			std::uint32_t FirstCell = 0;	// In Cells.
			std::array<float, 4> Bounds{};	// What to draw of it: from x, y to x, y, in metres.
		};

		// An oval hole in what sheets lie on (an open portal): half its size along each axis.
		struct Opening
		{
			Float3 Center{ 0.0f, 0.0f, 0.0f };
			Float3 Right{ 1.0f, 0.0f, 0.0f };
			Float3 Up{ 0.0f, 1.0f, 0.0f };
		};

		std::vector<Blob> Blobs;
		std::vector<Sheet> Sheets;
		std::vector<std::uint8_t> Cells; // Row by row: its amount * 4 + its kind + 1, or zero.
		std::vector<Opening> Openings;
		std::array<Float3, KindCount> Colors{};
		float Time = 0.0f;

		std::string_view GetName() const override { return "Gel"; }

		std::uint32_t GetGeometryPasses() const override;

		bool DrawsInPortals() const override { return true; }

		RenderGeometryResources PrepareGeometry(RenderFeatureContext& context) override;

		void DrawGeometry(RenderFeatureDrawContext& context) override;

	  private:

		// What this frame's buffers hold.
		std::uint32_t blobCount = 0;
		std::uint32_t sheetCount = 0;
		std::uint32_t openingCount = 0;
		Swim::Render::GraphBuffer blobBuffer{};
		Swim::Render::GraphBuffer sheetBuffer{};
		Swim::Render::GraphBuffer cellBuffer{};
		Swim::Render::GraphBuffer openingBuffer{};

	};

} // namespace Engine
