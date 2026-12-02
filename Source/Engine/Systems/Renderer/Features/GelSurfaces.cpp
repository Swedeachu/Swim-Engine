#include "Engine/Systems/Renderer/Features/GelSurfaces.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Engine
{

	namespace
	{

		using Float4 = std::array<float, 4>;

		constexpr std::size_t NearCount = 8;
		constexpr std::uint32_t NoBlob = UINT32_MAX;
		constexpr float Reach = 2.0f; // How far a blob is felt, of its radius. As in Gel.slang.

		// Gel.slang has the same layouts.
		struct BlobRecord
		{
			Float4 Place;  // w: radius.
			Float4 Before; // w: kind.
			std::array<std::uint32_t, NearCount> Near;
			std::array<Float4, 3> Inverse; // Undoes its stretch. w: ripples (metres), their phase, and how much further it reaches.
		};

		struct SheetRecord
		{
			Float4 Origin; // w: columns.
			Float4 Right;  // w: rows.
			Float4 Up;	   // w: its first cell.
			Float4 Normal;
			Float4 Bounds;
		};

		static_assert(sizeof(BlobRecord) == 112 && sizeof(SheetRecord) == 80);

		struct Constants
		{
			std::array<Float4, GelSurfaces::KindCount> Colors{};
			float Time = 0.0f;
			std::uint32_t Openings = 0;
			float CellSize = GelSurfaces::CellSize;
			float Coat = float(GelSurfaces::CoatAmount) / float(GelSurfaces::MaxAmount);
		};

		Float4 With(const GelSurfaces::Float3& v, float w = 0.0f)
		{
			return { v[0], v[1], v[2], w };
		}

		float SizeOf(const std::array<float, 6>& s)
		{
			return std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2] + 2.0f * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]));
		}

		// How much further than a ball it can be felt.
		float ReachOf(const GelSurfaces::Blob& blob)
		{
			return std::exp(std::min(SizeOf(blob.Stretch), 0.7f)) + std::abs(blob.Ripple) * 0.9f;
		}

		// exp(-stretch), by its series.
		std::array<Float4, 3> Unstretch(const GelSurfaces::Blob& blob)
		{
			using Matrix = std::array<std::array<float, 3>, 3>;
			const auto& s = blob.Stretch;
			const float size = SizeOf(s);
			const float scale = size > 0.7f ? -0.7f / size : -1.0f;
			const Matrix m{ { { s[0] * scale, s[3] * scale, s[4] * scale }, { s[3] * scale, s[1] * scale, s[5] * scale },
				{ s[4] * scale, s[5] * scale, s[2] * scale } } };
			Matrix term{ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };
			Matrix sum = term;

			for (int n = 1; n <= 6; ++n)
			{
				Matrix next{};

				for (std::size_t r = 0; r < 3; ++r)
				{
					for (std::size_t c = 0; c < 3; ++c)
					{
						next[r][c] = (term[r][0] * m[0][c] + term[r][1] * m[1][c] + term[r][2] * m[2][c]) / float(n);
						sum[r][c] += next[r][c];
					}
				}

				term = next;
			}

			const std::array<float, 3> more{ blob.Ripple * blob.Radius, std::fmod(blob.Phase, 6.2831853f), ReachOf(blob) };
			std::array<Float4, 3> rows{};

			for (std::size_t r = 0; r < 3; ++r)
			{
				rows[r] = { sum[r][0], sum[r][1], sum[r][2], more[r] };
			}

			return rows;
		}

	} // namespace

	std::uint32_t GelSurfaces::GetGeometryPasses() const
	{
		return Blobs.empty() && Sheets.empty() ? 0u : RenderGeometryPassBit(RenderGeometryPass::Opaque);
	}

	RenderGeometryResources GelSurfaces::PrepareGeometry(RenderFeatureContext& context)
	{
		auto& graph = context.Graph();
		const auto usage = Swim::Rhi::BufferUsage::Storage;
		RenderGeometryResources resources;
		blobCount = static_cast<std::uint32_t>(Blobs.size());
		sheetCount = static_cast<std::uint32_t>(Sheets.size());
		openingCount = static_cast<std::uint32_t>(Openings.size());

		if (blobCount > 0)
		{
			std::vector<BlobRecord> records;
			records.reserve(Blobs.size());

			for (std::size_t i = 0; i < Blobs.size(); ++i)
			{
				const Blob& blob = Blobs[i];
				BlobRecord record{ With(blob.Position, blob.Radius), With(blob.Previous, float(blob.Kind)), {}, Unstretch(blob) };
				record.Near.fill(NoBlob);
				const float felt = blob.Radius * ReachOf(blob);
				std::array<float, NearCount> distances;
				distances.fill(1.0e9f);

				for (std::size_t j = 0; j < Blobs.size(); ++j)
				{
					const Blob& other = Blobs[j];
					const float dx = other.Position[0] - blob.Position[0];
					const float dy = other.Position[1] - blob.Position[1];
					const float dz = other.Position[2] - blob.Position[2];
					const float distance = dx * dx + dy * dy + dz * dz;
					const float reach = (felt + other.Radius * ReachOf(other)) * Reach;

					if (i == j || distance > reach * reach || distance >= distances.back())
					{
						continue;
					}

					// Nearest first.
					std::size_t at = NearCount - 1;

					while (at > 0 && distances[at - 1] > distance)
					{
						distances[at] = distances[at - 1];
						record.Near[at] = record.Near[at - 1];
						--at;
					}

					distances[at] = distance;
					record.Near[at] = static_cast<std::uint32_t>(j);
				}

				records.push_back(record);
			}

			blobBuffer = graph.CreateUpload(std::as_bytes(std::span(records)), "Gel blobs", usage, 16);
			resources.Buffers.push_back(blobBuffer);
		}

		if (sheetCount > 0)
		{
			std::vector<SheetRecord> records;
			records.reserve(Sheets.size());

			for (const Sheet& sheet : Sheets)
			{
				records.push_back({ With(sheet.Origin, float(sheet.Columns)), With(sheet.Right, float(sheet.Rows)),
					With(sheet.Up, float(sheet.FirstCell)), With(sheet.Normal), sheet.Bounds });
			}

			// Four cells to a word.
			std::vector<std::uint32_t> words(Cells.size() / 4 + 1, 0u);

			for (std::size_t i = 0; i < Cells.size(); ++i)
			{
				words[i / 4] |= std::uint32_t(Cells[i]) << ((i % 4) * 8);
			}

			std::vector<Float4> holes;

			for (const Opening& opening : Openings)
			{
				holes.push_back(With(opening.Center));
				holes.push_back(With(opening.Right));
				holes.push_back(With(opening.Up));
			}

			if (holes.empty())
			{
				holes.push_back({});
			}

			sheetBuffer = graph.CreateUpload(std::as_bytes(std::span(records)), "Gel sheets", usage, 16);
			cellBuffer = graph.CreateUpload(std::as_bytes(std::span(words)), "Gel cells", usage, 4);
			openingBuffer = graph.CreateUpload(std::as_bytes(std::span(holes)), "Gel openings", usage, 16);
			resources.Buffers.push_back(sheetBuffer);
			resources.Buffers.push_back(cellBuffer);
			resources.Buffers.push_back(openingBuffer);
		}

		return resources;
	}

	void GelSurfaces::DrawGeometry(RenderFeatureDrawContext& context)
	{
		if (context.Pass() != RenderGeometryPass::Opaque)
		{
			return;
		}

		Constants constants;
		constants.Time = std::fmod(Time, 3600.0f);
		constants.Openings = openingCount;

		for (std::size_t i = 0; i < KindCount; ++i)
		{
			constants.Colors[i] = With(Colors[i]);
		}

		if (sheetCount > 0)
		{
			context.Program("GelSheets")
				.Buffer("Sheets", sheetBuffer)
				.Buffer("Cells", cellBuffer)
				.Buffer("Openings", openingBuffer)
				.Constants(constants)
				.Draw(sheetCount * 6u);
		}

		if (blobCount > 0)
		{
			context.Program("GelBlobs").Buffer("Blobs", blobBuffer).Constants(constants).Draw(blobCount * 6u);
		}
	}

} // namespace Engine
