#include "Art/GoalNets.h"
#include "Sim/SimMath.h"
#include "Tools/Bake/Bake.h"

#include "Engine/Systems/Physics/ClothSheet.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

// The nets in the goals, tied knot by knot and let hang until they are still.
namespace SuperStrikers::Bake
{

	namespace
	{

		constexpr float Mesh = 0.12f;		 // Metres between the knots.
		constexpr float CordRadius = 0.0022f;
		constexpr float RopeRadius = 0.0045f; // The net's own edges.
		constexpr float Slack = 1.045f;

		int Cells(float length)
		{
			return std::max(static_cast<int>(std::lround(length / Mesh)), 2);
		}

		NetAsset TieNet(const Pitch& pitch)
		{
			constexpr float Floor = GoalNets::Floor;
			constexpr float KnotMass = GoalNets::KnotMass;
			const float half = pitch.GoalHalfWidth + GoalNets::StayRadius;
			const float top = pitch.GoalHeight + GoalNets::StayRadius;
			const float roof = GoalNets::RoofDepth(pitch) + GoalNets::StayRadius;
			const float foot = pitch.GoalDepth + GoalNets::StayRadius;
			const float front = pitch.PostRadius * 0.85f; // Tied to the back of the frame.
			const int across = Cells(half * 2.0f);
			const int deep = Cells(roof - front);
			const int down = Cells(std::hypot(top - Floor, foot - roof));

			Engine::ClothSheetDesc desc;
			desc.ParticleMass = KnotMass;
			std::vector<bool> pinned;
			const auto knot = [&](const glm::vec3& p, bool pin)
			{
				desc.Points.push_back(p);
				pinned.push_back(pin);
				return static_cast<std::uint32_t>(desc.Points.size() - 1);
			};
			std::vector<float> radii;
			const auto cord = [&](std::uint32_t a, std::uint32_t b, bool rope)
			{
				const float slack = pinned[a] && pinned[b] ? 1.0f : (rope ? 1.015f : Slack);
				desc.Links.push_back({ a, b, glm::length(desc.Points[a] - desc.Points[b]) * slack, 1.0f, 0.0f });
				radii.push_back(rope ? RopeRadius : CordRadius);
			};

			// From the bar over the roof and down the back: one strip, `strip` knots along.
			const int strip = deep + down + 1;
			const auto profile = [&](int row) -> glm::vec2
			{
				if (row <= deep)
				{
					return { Mix(front, roof, float(row) / float(deep)), top };
				}

				const float t = float(row - deep) / float(down);
				return { Mix(roof, foot, t), Mix(top, Floor, t) };
			};
			std::vector<std::uint32_t> back(std::size_t(strip) * std::size_t(across + 1));
			const auto at = [&](int row, int column) -> std::uint32_t& { return back[std::size_t(row) * std::size_t(across + 1) + std::size_t(column)]; };

			for (int row = 0; row < strip; ++row)
			{
				for (int column = 0; column <= across; ++column)
				{
					const glm::vec2 p = profile(row);
					const bool edge = column == 0 || column == across;
					// To the bar, along the ground, and at its back corners to the stays every third knot.
					const bool pin = row == 0 || row == strip - 1 || (edge && row >= deep && (row - deep) % 3 == 0);
					at(row, column) = knot({ p.x, p.y, Mix(-half, half, float(column) / float(across)) }, pin);
				}
			}

			for (int row = 0; row < strip; ++row)
			{
				for (int column = 0; column <= across; ++column)
				{
					if (column < across)
					{
						cord(at(row, column), at(row, column + 1), row == 0 || row == strip - 1);
					}

					if (row + 1 < strip)
					{
						cord(at(row, column), at(row + 1, column), column == 0 || column == across);
					}
				}
			}

			// The sides: the same mesh cut off along the slope, where every row ends in the strip's
			// edge and every new column starts from it.
			const float pace = (roof - front) / float(deep);

			for (const int column : { 0, across })
			{
				const float z = column == 0 ? -half : half;
				std::vector<std::uint32_t> above;

				for (int u = 0; u <= deep; ++u)
				{
					above.push_back(at(u, column));
				}

				for (int v = 1; v <= down; ++v)
				{
					const glm::vec2 end = profile(deep + v);
					const std::uint32_t corner = at(deep + v - 1, column);
					std::vector<std::uint32_t> row;

					for (int u = 0; u == 0 || front + pace * float(u) < end.x - pace * 0.4f; ++u)
					{
						row.push_back(knot({ front + pace * float(u), end.y, z }, u == 0 || v == down));
						const auto over = std::size_t(u) < above.size() ? above[std::size_t(u)] : corner;

						cord(over, row.back(), u == 0);

						if (u > 0)
						{
							cord(row[std::size_t(u) - 1], row.back(), v == down);
						}
					}

					cord(row.back(), at(deep + v, column), v == down);
					above = std::move(row);
				}
			}

			desc.InverseMasses.assign(desc.Points.size(), 1.0f / KnotMass);

			for (std::size_t i = 0; i < pinned.size(); ++i)
			{
				desc.InverseMasses[i] = pinned[i] ? 0.0f : 1.0f / KnotMass;
			}

			NetAsset net;
			net.Points = desc.Points;
			net.Radii = radii;

			for (const Engine::ClothLink& link : desc.Links)
			{
				net.From.push_back(static_cast<int>(link.A));
				net.To.push_back(static_cast<int>(link.B));
				net.Lengths.push_back(link.Length);
			}

			for (std::size_t i = 0; i < pinned.size(); ++i)
			{
				if (pinned[i])
				{
					net.Pinned.push_back(static_cast<int>(i));
				}
			}

			Engine::ClothSheet sheet(std::move(desc));
			sheet.Settings.Step = 1.0f / 180.0f;
			sheet.Settings.Iterations = 3;
			sheet.Settings.Damping = 4.0f;
			sheet.Settings.AirDrag = 4.0f;
			const Engine::ClothPlane ground{ { 0.0f, 1.0f, 0.0f }, Floor };

			for (int i = 0; i < 90 && sheet.IsAwake(); ++i)
			{
				sheet.Update(1.0f / 60.0f, { {}, {}, std::span(&ground, 1), {} });
			}

			net.Hanging.assign(sheet.GetPositions().begin(), sheet.GetPositions().end());
			return net;
		}

	} // namespace

	void AddNets(Swim::AssetBaker::Baker& baker)
	{
		for (int i = 0; i < GoalSizeCount; ++i)
		{
			MatchRules rules;
			rules.Goals = static_cast<GoalSize>(i);
			const Pitch pitch = MakePitch(rules);
			baker.AddText(GoalNets::FileOf(pitch), [pitch] { return Dump(TieNet(pitch)); });
		}

		Engine::MaterialAsset cord;
		cord.BaseColor = { 0.86f, 0.87f, 0.86f, 1.0f };
		cord.Metallic = 0.0f;
		cord.Roughness = 0.75f;
		AddMaterial(baker, GoalNets::CordMaterial, cord);
	}

} // namespace SuperStrikers::Bake
