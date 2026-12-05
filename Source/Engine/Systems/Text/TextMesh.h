#pragma once

#include "Engine/Systems/Text/FontFace.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace Swim::Text
{

	enum class TitleAlign : std::uint8_t
	{
		Left,
		Center,
		Right,
	};

	// Simple title layout: lines split at '\n', each shaped as one run, aligned on x = 0
	// (left, centre or right), the first baseline at y = 0 and later ones below (y up).
	struct TitleLayoutDesc
	{
		float Size = 1.0f;		  // Em size in output units.
		float Tracking = 0.0f;	  // Extra advance per glyph, in em.
		float LineSpacing = 1.2f; // Baseline to baseline, in em.
		TitleAlign Align = TitleAlign::Center;
	};

	struct TitleGlyph
	{
		std::uint32_t Glyph = 0;
		float X = 0.0f; // Baseline origin, output units, y up.
		float Y = 0.0f;
	};

	struct TitleLayout
	{
		std::vector<TitleGlyph> Glyphs;
		float Left = 0.0f; // Bounds of the advances and line boxes (ascender to descender).
		float Right = 0.0f;
		float Top = 0.0f;
		float Bottom = 0.0f;
	};

	TitleLayout LayOutTitle(const FontFace& face, std::string_view utf8, const TitleLayoutDesc& desc = {});

	// Triangulates polygons with holes (non-zero: counter-clockwise outer contours,
	// clockwise holes, as FontFace::GetOutline gives them) by ear clipping with hole bridges.
	// Returns indices into the contours' points taken in order (contour 0's points first).
	std::vector<std::uint32_t> TriangulateContours(const std::vector<FontFace::GlyphContour>& contours);

	// Indexed triangles (counter-clockwise front faces), normals and UVs.
	struct TextMeshData
	{
		std::vector<std::array<float, 3>> Positions;
		std::vector<std::array<float, 3>> Normals;
		std::vector<std::array<float, 2>> Uvs;
		std::vector<std::uint32_t> Indices;
	};

	struct ExtrudeDesc
	{
		TitleLayoutDesc Layout;
		float Depth = 0.2f;		   // Along z, in em (front face at +Depth / 2, facing +z).
		float Tolerance = 0.002f;  // Curve flattening, in em.
		float SmoothAngle = 35.0f; // Side normals are shared across corners below this (degrees).
	};

	// 3D extruded text: front and back caps from the glyph outlines and side walls between
	// them, laid out like LayOutTitle (x right, y up, centred on z = 0). Front-cap UVs span the
	// text's bounds; side UVs run along the outline (u, em) and through the depth (v).
	TextMeshData ExtrudeText(const FontFace& face, std::string_view utf8, const ExtrudeDesc& desc = {});

} // namespace Swim::Text
