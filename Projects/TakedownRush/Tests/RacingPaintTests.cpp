#include "Tools/Bake/Generators/CarModel.h"
#include "Racing/Making.h"
#include "Racing/RaceTypes.h"
#include "Tests/Framework/Test.h"

#include <cmath>
#include <map>
#include <set>
#include <string>
#include <tuple>

// Paint jobs: what a look is made of, and the accents cut into the bodywork.
namespace
{

	using namespace TakedownRush;

	float AreaOf(const FlatMesh& mesh, int swatch)
	{
		float area = 0.0f;
		const auto& v = mesh.Vertices();

		for (std::size_t i = 0; i + 2 < v.size(); i += 3)
		{
			area += swatch < 0 || v[i].Swatch == swatch ? glm::length(glm::cross(v[i + 1].Position - v[i].Position, v[i + 2].Position - v[i].Position)) * 0.5f : 0.0f;
		}

		return area;
	}

	SWIM_TEST("TakedownRush", "PaintedShapesAreCutInWithoutGaps")
	{
		// A 4 x 4 m sheet of triangles; the shape only takes hold on some of them.
		FlatMesh sheet;
		const glm::vec3 up(0, 1, 0);
		const auto at = [](int x, int z) { return glm::vec3(x * 0.4f - 2.0f, std::sin(x * 0.7f) * 0.1f, z * 0.4f - 2.0f); };

		for (int x = 0; x < 10; ++x)
		{
			for (int z = 0; z < 10; ++z)
			{
				sheet.Quad(at(x, z), at(x + 1, z), at(x + 1, z + 1), at(x, z + 1), SwPaint, &up);
			}
		}

		const float whole = AreaOf(sheet, -1);
		const auto flat = [](const glm::vec3& p) { return glm::vec2(p.x, p.z); };
		sheet.Recolour({ { -1.1f, -1.3f }, { 1.27f, -0.9f }, { 0.8f, 1.13f }, { -0.7f, 1.4f } }, flat,
			[](const FlatMesh::Vertex* t) { return t[0].Position.x + t[1].Position.x + t[2].Position.x < 0.5f ? static_cast<int>(SwGold) : t[0].Swatch; });
		SWIM_CHECK(AreaOf(sheet, SwGold) > 1.0f && AreaOf(sheet, SwGold) < 5.0f);
		sheet.CloseSeams();
		SWIM_CHECK(std::abs(AreaOf(sheet, -1) - whole) < whole * 1e-3f);

		// Every edge inside the sheet has a triangle on both sides, corner to corner.
		using Key = std::tuple<int, int, int>;
		std::map<std::pair<Key, Key>, int> edges;
		const auto key = [](const glm::vec3& p) { return Key(std::lround(p.x * 5000.0f), std::lround(p.y * 5000.0f), std::lround(p.z * 5000.0f)); };
		const auto& v = sheet.Vertices();

		for (std::size_t i = 0; i < v.size(); ++i)
		{
			const glm::vec3& a = v[i].Position;
			const glm::vec3& b = v[i % 3 == 2 ? i - 2 : i + 1].Position;
			const bool rim = (std::abs(std::abs(a.x) - 2.0f) < 1e-3f && std::abs(a.x - b.x) < 1e-3f) || (std::abs(std::abs(a.z) - 2.0f) < 1e-3f && std::abs(a.z - b.z) < 1e-3f);

			if (!rim)
			{
				++edges[std::minmax(key(a), key(b))];
			}
		}

		int alone = 0;

		for (const auto& [edge, count] : edges)
		{
			alone += count != 2 ? 1 : 0;
		}

		SWIM_CHECK(alone == 0);
	}

	SWIM_TEST("TakedownRush", "EveryCarHasRoomForEachAccent")
	{
		for (int car = 0; car < CarTypeCount; ++car)
		{
			const BodyStyle style = GetCarType(car).Style;
			const FlatMesh body = BuildCarBody(style);
			float area[3] = {};

			for (int bits = 1; bits <= 15; ++bits)
			{
				const float painted = AreaOf(body, SwLivery + bits - 1);
				area[0] += (bits & LiveryStripes) != 0 ? painted : 0.0f;
				area[1] += (bits & LiveryFlash) != 0 ? painted : 0.0f;
				area[2] += (bits & LiveryTwoTone) != 0 ? painted : 0.0f;
			}

			SWIM_CHECK(area[0] > 0.1f && area[1] > 0.1f && area[2] > 0.3f);
			SWIM_CHECK(AreaOf(body, SwPaint) > 1.0f);
			SWIM_CHECK(body.TriangleCount() < 32000);
			SWIM_CHECK((AreaOf(body, SwDuo) > 1.0f) == (style == BodyStyle::Interceptor));
		}
	}

	SWIM_TEST("TakedownRush", "LooksNameTheirMaterials")
	{
		std::set<std::string> keys;
		std::set<std::string> names;

		for (int finish = -1; finish < static_cast<int>(PaintFinish::Count); ++finish)
		{
			for (int accents = 0; accents < static_cast<int>(CarAccents::Count); ++accents)
			{
				CarLook look{ 3 };
				look.Finish = finish;
				look.Accents = static_cast<CarAccents>(accents);
				keys.insert(LookKey(look));
			}

			if (finish >= 0)
			{
				names.insert(FinishName(static_cast<PaintFinish>(finish)));
			}
		}

		// The paint's own finish picked by hand is the same material or another, never a clash.
		SWIM_CHECK(keys.size() >= static_cast<std::size_t>(PaintFinish::Count) * static_cast<std::size_t>(CarAccents::Count));
		SWIM_CHECK(names.size() == static_cast<std::size_t>(PaintFinish::Count));

		CarLook a{ 3 };
		CarLook b = a;
		b.AccentPaint = 5;
		CarLook c = a;
		c.Rims = static_cast<int>(RimColor::Gold);
		SWIM_CHECK(LookKey(a) != LookKey(b) && LookKey(b) != LookKey(c) && !(a == b));

		for (int paint = 0; paint < PaintCount + WonPaintCount; ++paint)
		{
			// Accents stand out from the paint they lie on.
			SWIM_CHECK(glm::distance(AccentColorOf(CarLook{ paint }), GetPaint(paint)) > 0.2f);
		}
	}

} // namespace
