#include "Engine/Systems/Text/TextMesh.h"
#include "Tests/Fixtures/TextFontFixture.h"
#include "Tests/Framework/Test.h"

#include <cmath>

using namespace Swim::Text;
using Swim::Testing::LoadTextFontFixture;

namespace
{

	double SignedArea(const FontFace::GlyphContour& contour)
	{
		double area = 0.0;

		for (std::size_t i = 0, j = contour.size() - 1; i < contour.size(); j = i++)
		{
			area += double(contour[j][0]) * contour[i][1] - double(contour[i][0]) * contour[j][1];
		}

		return area * 0.5;
	}

} // namespace

SWIM_TEST("Text.Mesh", "TriangulatesGlyphsWithHolesAndExtrudesClosedText")
{
	const auto font = LoadTextFontFixture();

	// 'O' and 'B' have holes: the triangles cover the outline less its holes, all facing forward.
	for (const char32_t c : { U'O', U'B', U'A' })
	{
		const auto contours = font->GetOutline(font->GetGlyph(c));
		SWIM_REQUIRE(contours.size() >= 2);
		std::vector<std::array<float, 2>> points;
		double expected = 0.0;

		for (const auto& contour : contours)
		{
			expected += SignedArea(contour);
			points.insert(points.end(), contour.begin(), contour.end());
		}

		const auto indices = TriangulateContours(contours);
		SWIM_REQUIRE(!indices.empty() && indices.size() % 3 == 0);
		double area = 0.0;

		for (std::size_t i = 0; i < indices.size(); i += 3)
		{
			const auto& a = points[indices[i]];
			const auto& b = points[indices[i + 1]];
			const auto& p = points[indices[i + 2]];
			const double twice = (double(b[0]) - a[0]) * (double(p[1]) - a[1]) - (double(b[1]) - a[1]) * (double(p[0]) - a[0]);
			SWIM_CHECK(twice >= -1e-7);
			area += twice * 0.5;
		}

		SWIM_CHECK(expected > 0.0);
		SWIM_CHECK_NEAR(area, expected, expected * 1e-3);
	}

	// Two lines laid out downwards; the extruded mesh has unit normals and valid indices.
	const TitleLayout layout = LayOutTitle(*font, "AB\nO", { 2.0f, 0.0f, 1.2f, TitleAlign::Center });
	SWIM_CHECK(layout.Glyphs.size() == 3 && layout.Glyphs[2].Y < layout.Glyphs[0].Y);
	SWIM_CHECK_NEAR(layout.Left + layout.Right, 0.0f, 1e-4f);
	const TextMeshData mesh = ExtrudeText(*font, "BO", {});
	SWIM_REQUIRE(!mesh.Indices.empty() && mesh.Indices.size() % 3 == 0);
	SWIM_CHECK(mesh.Normals.size() == mesh.Positions.size() && mesh.Uvs.size() == mesh.Positions.size());

	for (const std::uint32_t i : mesh.Indices)
	{
		SWIM_REQUIRE(i < mesh.Positions.size());
	}

	for (const auto& n : mesh.Normals)
	{
		SWIM_CHECK_NEAR(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1.0f, 1e-3f);
	}
}
