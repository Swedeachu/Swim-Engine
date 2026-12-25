#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Kit.h"

#include "Sim/Teams.h"

// What a ground shows of the two clubs. Everything is painted for each of them ahead, and a match
// puts the pictures of its two on the materials.
namespace SuperStrikers::Bake
{

	using namespace Grounds;

	namespace
	{

		TextureImage PaintFlag(int team, const Colours& colors)
		{
			const TeamInfo& info = GetTeam(team);
			Picture cloth(512, 340, colors.Main);
			const bool dark = glm::dot(colors.Second, glm::vec3(0.33f)) < 0.45f;

			if (team % 3 == 0)
			{
				cloth.Rect(0, 113, 512, 114, colors.Second);
			}
			else if (team % 3 == 1)
			{
				cloth.Polygon({ { 0, 0 }, { 230, 170 }, { 0, 340 } }, colors.Second);
			}
			else
			{
				cloth.Polygon({ { 0, 340 }, { 0, 200 }, { 512, 0 }, { 512, 140 } }, colors.Second);
			}

			cloth.Text(info.Short, { 300, 170 }, 120, 330, Type::Poster, colors.Accent, 0.0f, dark ? &colors.Second : &colors.Main, 7.0f);
			cloth.Each([](int x, int y, glm::vec3& c, float&) { c *= 0.9f + 0.1f * Fbm(static_cast<float>(x) * 0.05f, static_cast<float>(y) * 0.05f, 3, 3u); });
			return cloth.ToImage();
		}

		// Whether somebody at home may wear nearly the same (Grounds::ColoursOf).
		bool Clashes(int team)
		{
			for (int home = 0; home < TeamCount; ++home)
			{
				if (home != team && ColoursOf(team, home).Main != ColoursOf(team).Main)
				{
					return true;
				}
			}

			return false;
		}

	} // namespace

	Colours ColoursIn(int team, bool swapped)
	{
		Colours colours = ColoursOf(team);

		if (swapped)
		{
			std::swap(colours.Main, colours.Second);
		}

		return colours;
	}

	void EachClub(bool home, const std::function<void(int team, bool swapped)>& take)
	{
		// An evil twin only ever comes to visit, and only a visitor changes for the other.
		for (int team = 0; team < (home ? TeamCount : TeamCount * 2); ++team)
		{
			take(team, false);

			if (!home && Clashes(team))
			{
				take(team, true);
			}
		}
	}

	void AddClubs(Swim::AssetBaker::Baker& baker)
	{
		EachClub(false,
			[&](int team, bool swapped)
			{
				baker.AddPhoto(GetClubPicture(team, "Flag", swapped), [=] { return ToPicture(PaintFlag(team, ColoursIn(team, swapped))); }, PhotoQuality);
				baker.AddPicture(GetClubPicture(team, "Fans", swapped), [=] { return ToPicture(PaintFans(ColoursIn(team, swapped)).Color); });
			});

		for (int club = 0; club < TeamCount; ++club)
		{
			AddClubWord(baker, club);
		}

		AddClubBoards(baker);
		AddClubBanners(baker);
	}

} // namespace SuperStrikers::Bake
