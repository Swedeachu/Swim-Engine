#include "Art/Stadium.h"
#include "Art/GroundParts.h"
#include "Art/PitchLayout.h"
#include "Art/StadiumShape.h"
#include "GroundScene.h"
#include "Tests/BakedModel.h"
#include "Sim/Teams.h"
#include "Tests/Framework/Test.h"

#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The grounds as they are baked: laid out round pitches of any size, with nothing standing on
// the pitch or in front of the broadcast camera.
namespace
{

	using namespace SuperStrikers;
	using namespace SuperStrikers::Grounds;
	using namespace SuperStrikers::Tests;

	Pitch PitchOf(int players, int percent, bool walls)
	{
		MatchRules rules;
		rules.TeamSize = players;
		rules.PitchSize = percent;
		rules.Walls = walls;
		return MakePitch(rules);
	}

	template <typename T> std::optional<T> Part(const Engine::EntityRecord& record, const char* type)
	{
		const Engine::ComponentRecord* found = record.Find(type);

		if (!found)
		{
			return std::nullopt;
		}

		T value;
		GetGroundTypes().Find(type)->Write(&value, found->Fields);
		return value;
	}

	glm::mat4 WhereIs(const Engine::SceneDocument& ground, const Engine::EntityRecord& record)
	{
		const Engine::EntityRecord* parent = record.Parent != 0 ? ground.Find(record.Parent) : nullptr;
		const auto transform = Part<Engine::Transform>(record, "Transform").value_or(Engine::Transform{});
		const glm::mat4 own = glm::scale(glm::translate(glm::mat4(1.0f), transform.GetPosition()) * glm::mat4_cast(transform.GetRotation()), transform.GetScale());
		return parent ? WhereIs(ground, *parent) * own : own;
	}

	const std::vector<BakedNode>& ModelOf(const std::string& path)
	{
		static std::map<std::string, std::vector<BakedNode>> read;
		const auto known = read.find(path);
		return known != read.end() ? known->second : read.emplace(path, ReadBakedModel(path)).first->second;
	}

	// All that stands still.
	template <typename F> void EachTriangle(const Engine::SceneDocument& ground, const F& take)
	{
		for (const Engine::EntityRecord& record : ground.GetEntities())
		{
			const auto model = Part<Engine::ModelShape>(record, "Model");

			if (!model || record.Name == "Body")
			{
				continue; // Of something that moves.
			}

			// The engine stands a model on the middle of its underside.
			glm::vec3 low(1.0e9f);
			glm::vec3 high(-1.0e9f);

			for (const BakedNode& node : ModelOf(model->File.Path))
			{
				for (const glm::vec3& p : node.Positions)
				{
					low = glm::min(low, p);
					high = glm::max(high, p);
				}
			}

			const glm::mat4 where = glm::translate(WhereIs(ground, record), -glm::vec3((low.x + high.x) * 0.5f, low.y, (low.z + high.z) * 0.5f));

			for (const BakedNode& node : ModelOf(model->File.Path))
			{
				for (std::size_t i = 0; i + 2 < node.Positions.size(); i += 3)
				{
					take(record.Name + " " + node.Name, glm::vec3(where * glm::vec4(node.Positions[i], 1.0f)), glm::vec3(where * glm::vec4(node.Positions[i + 1], 1.0f)), glm::vec3(where * glm::vec4(node.Positions[i + 2], 1.0f)));
				}
			}
		}
	}

	// Does a triangle cut the box? Points on it, close enough together for what is looked for.
	template <typename F> bool Touches(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const F& inside)
	{
		const glm::vec3 low = glm::min(a, glm::min(b, c));
		const glm::vec3 high = glm::max(a, glm::max(b, c));
		const int steps = std::clamp(static_cast<int>(glm::length(high - low) / 0.4f), 1, 60);

		for (int i = 0; i <= steps; ++i)
		{
			for (int k = 0; k <= steps - i; ++k)
			{
				if (inside(a + (b - a) * (static_cast<float>(i) / steps) + (c - a) * (static_cast<float>(k) / steps)))
				{
					return true;
				}
			}
		}

		return false;
	}

	void CheckGround(int stadium, int players, int percent, bool walls)
	{
		const Pitch pitch = PitchOf(players, percent, walls);
		const Engine::SceneDocument ground = LayGround(stadium, pitch);
		int broken = 0;
		int onPitch = 0;
		int inView = 0;
		std::size_t triangles = 0;
		std::string first;
		std::string blocker;
		EachTriangle(ground,
			[&](const std::string& key, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
			{
				++triangles;

				for (const glm::vec3& p : { a, b, c })
				{
					broken += std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) ? 0 : 1;
				}

				// Over the pitch, inside the boards: nothing but the floor, up to where the cameras fly.
				const auto playing = [&](const glm::vec3& p)
				{
					const float cut = pitch.CornerRadius * 0.45f;
					return p.y > 0.05f && p.y < (StadiumIndoors(stadium) ? 12.0f : 20.0f) && std::abs(p.x) < pitch.HalfLength - cut - 0.1f && std::abs(p.z) < pitch.HalfWidth - 0.1f && std::abs(p.x) + std::abs(p.z) < pitch.HalfLength + pitch.HalfWidth - pitch.CornerRadius - 0.4f;
				};

				// From over the touchline back to where the broadcast camera stands furthest.
				const auto wedge = [&](const glm::vec3& p)
				{
					const float back = p.z - pitch.HalfWidth;
					return back > 1.6f && back < CameraBack && std::abs(p.x) < pitch.HalfLength + CameraSide - 0.6f && p.y > NearLimit(pitch, p.z) + (back < 4.0f ? 1.0f : 0.2f) && p.y < Ceiling(stadium);
				};

				if (Touches(a, b, c, playing))
				{
					++onPitch;
					first = first.empty() ? key : first;
				}

				if (Touches(a, b, c, wedge))
				{
					++inView;
					blocker = blocker.empty() ? key + " " + std::to_string(a.x) + " " + std::to_string(a.y) + " " + std::to_string(a.z) : blocker;
				}
			});

		if (onPitch || inView)
		{
			std::cout << "ground " << stadium << " size " << players << " on the pitch: " << onPitch << " " << first << ", in view: " << inView << " " << blocker << "\n";
		}

		SWIM_CHECK_EQUAL(broken, 0);
		SWIM_CHECK_EQUAL(onPitch, 0);
		SWIM_CHECK_EQUAL(inView, 0);
		SWIM_CHECK(triangles > 5000);
		SWIM_CHECK(triangles < 2500000);
		int people = 0;
		int screens = 0;

		for (const Engine::EntityRecord& record : ground.GetEntities())
		{
			if (const auto screen = Part<GroundScreen>(record, "Ground Screen"))
			{
				++screens;
				SWIM_CHECK(screen->View >= 0 && screen->View < StadiumViews);
			}

			const auto row = Part<GroundRow>(record, "Fan Row");

			if (!row)
			{
				continue;
			}

			people += static_cast<int>(row->Length / 0.55f * row->Fill);
			const glm::mat4 where = WhereIs(ground, record);

			// Nobody stands on the pitch or in front of the picture.
			for (const float end : { -0.5f, 0.5f })
			{
				const glm::vec3 p(where * glm::vec4(row->Length * end, 0.0f, 0.0f, 1.0f));
				SWIM_CHECK(std::abs(p.x) > pitch.HalfLength + 1.0f || std::abs(p.z) > pitch.HalfWidth + 1.0f);
				SWIM_CHECK(p.z < pitch.HalfWidth || std::abs(p.x) > pitch.HalfLength + CameraSide || p.y + 1.6f <= NearLimit(pitch, p.z) + 1.7f);
			}
		}

		SWIM_CHECK(people > 400);
		SWIM_CHECK(screens > 0);
	}

	// One NaN in the picture is a black block once the bloom has been over it.
	SWIM_TEST("Strikers", "NormalsAreUnitVectors")
	{
		const auto assets = std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets";
		int bad = 0;

		for (const auto& entry : std::filesystem::recursive_directory_iterator(assets / "Models"))
		{
			if (entry.path().extension() != ".glb")
			{
				continue;
			}

			for (const BakedNode& node : ReadBakedModel(std::filesystem::relative(entry.path(), assets).generic_string()))
			{
				const auto wrong = std::count_if(node.Normals.begin(), node.Normals.end(), [](const glm::vec3& n) { return !(glm::length(n) > 0.9f && glm::length(n) < 1.1f); }); // A NaN is wrong too.

				if (wrong > 0)
				{
					++bad;
					std::cout << entry.path().filename().string() << ' ' << node.Name << ": " << wrong << " bad normals of " << node.Normals.size() << '\n';
				}
			}
		}

		SWIM_CHECK_EQUAL(bad, 0);
	}

	// Everything is in the picture at once from the broadcast camera, so what a ground is made of is
	// what a frame costs.
	SWIM_TEST("Strikers", "GroundsStayCheap")
	{
		for (int stadium = 0; stadium < StadiumCount; ++stadium)
		{
			std::size_t triangles = 0;
			EachTriangle(LayGround(stadium, PitchOf(5, 100, true)), [&](const std::string&, const glm::vec3&, const glm::vec3&, const glm::vec3&) { ++triangles; });

			if (triangles >= 1100000)
			{
				std::cout << GetStadium(stadium).Name << ": " << triangles << " triangles\n";
			}

			SWIM_CHECK(triangles < 1100000);
		}
	}

	SWIM_TEST("Strikers", "GroundsFitEveryPitch")
	{
		for (int stadium = 0; stadium < StadiumCount; ++stadium)
		{
			CheckGround(stadium, 5, 100, true);
			CheckGround(stadium, 3, 70, true);
			CheckGround(stadium, 11, 150, false);
		}
	}

	// Stands and people are moved each in their own way when a pitch is not the baked size.
	SWIM_TEST("Strikers", "FansStandOnTheStands")
	{
		constexpr struct
		{
			int Players, Percent;
		} sizes[] = { { 5, 100 }, { 3, 70 }, { 5, 120 }, { 7, 100 }, { 9, 100 }, { 11, 100 }, { 11, 150 } };

		for (int stadium = 0; stadium < StadiumCount; ++stadium)
		{
			for (const auto& size : sizes)
			{
				const Engine::SceneDocument ground = LayGround(stadium, PitchOf(size.Players, size.Percent, true));
				std::vector<std::array<glm::vec3, 9>> feet; // Of a row, a few places: any one may be over a gap or an aisle.
				std::vector<bool> stands;

				for (const Engine::EntityRecord& record : ground.GetEntities())
				{
					if (const auto row = Part<GroundRow>(record, "Fan Row"))
					{
						const glm::mat4 where = WhereIs(ground, record);
						auto& places = feet.emplace_back();

						for (int k = 0; k < 9; ++k)
						{
							places[static_cast<std::size_t>(k)] = glm::vec3(where * glm::vec4(static_cast<float>(k % 3 - 1) * row->Length * 0.3f, 0.0f, static_cast<float>(k / 3 - 1) * 0.25f, 1.0f));
						}

						stands.push_back(places[0].y < 0.3f); // On the street.
					}
				}

				EachTriangle(ground,
					[&](const std::string&, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
					{
						const glm::vec2 u(b.x - a.x, b.z - a.z);
						const glm::vec2 v(c.x - a.x, c.z - a.z);
						const float area = u.x * v.y - u.y * v.x;

						if (std::abs(area) < 1e-6f)
						{
							return;
						}

						for (std::size_t i = 0; i < feet.size(); ++i)
						{
							for (const glm::vec3& foot : feet[i])
							{
								const glm::vec2 p(foot.x - a.x, foot.z - a.z);
								const float s = (p.x * v.y - p.y * v.x) / area;
								const float t = (u.x * p.y - u.y * p.x) / area;

								if (s >= 0.0f && t >= 0.0f && s + t <= 1.0f && std::abs(a.y + (b.y - a.y) * s + (c.y - a.y) * t - foot.y) < 0.3f)
								{
									stands[i] = true;
								}
							}
						}
					});
				const auto falling = std::ranges::count(stands, false);

				if (falling > 2) // Two short rows are over a stairway of the Colosseum and the pier.
				{
					std::cout << "ground " << stadium << " size " << size.Players << "/" << size.Percent << ": " << falling << " of " << feet.size() << " rows in the air\n";
				}

				SWIM_CHECK(falling <= 2);
			}
		}
	}

	SWIM_TEST("Strikers", "NeonGoesWithTheCage")
	{
		for (const int players : { 5, 7, 11 })
		{
			for (const bool walls : { true, false })
			{
				const Engine::SceneDocument ground = LayGround(static_cast<int>(StadiumId::Rooftop), PitchOf(players, 100, walls));
				const auto& all = ground.GetEntities();
				SWIM_CHECK_EQUAL(std::any_of(all.begin(), all.end(), [](const Engine::EntityRecord& record) { return record.Name.starts_with("Cage "); }), walls);
			}
		}
	}

	SWIM_TEST("Strikers", "GoalFramesAndBoardsStandWhereThePitchSays")
	{
		for (const int players : { 3, 5, 8, 11 })
		{
			const Pitch pitch = PitchOf(players, 100, true);
			glm::vec3 low(1.0e9f);
			glm::vec3 high(-1.0e9f);
			// The boards' faces are on the lines, all round, and as high as the rules say.
			float end = 1.0e9f;
			float top = 0.0f;
			std::set<std::string> known;

			for (const BakedNode& node : ModelOf("Models/Grounds/Crusher/Pitch.glb"))
			{
				known.insert(node.Name);
			}

			for (const PitchPiece& piece : LayPitch(0, pitch))
			{
				const glm::mat4 where = glm::scale(glm::translate(glm::mat4(1.0f), piece.At) * glm::mat4_cast(piece.Turn), piece.Scale);
				SWIM_CHECK(known.contains(piece.Name));
				SWIM_CHECK(piece.Face.empty() || known.contains(piece.Face));

				for (const BakedNode& node : ModelOf("Models/Grounds/Crusher/Pitch.glb"))
				{
					const bool goal = node.Name == piece.Name && piece.Name.starts_with("Goal ");

					if (!goal && node.Name != piece.Face)
					{
						continue;
					}

					for (const glm::vec3& from : node.Positions)
					{
						const glm::vec3 p(where * glm::vec4(from, 1.0f));

						if (goal)
						{
							low = glm::min(low, p);
							high = glm::max(high, p);
						}
						else
						{
							top = std::max(top, p.y);
							end = std::abs(p.z) < pitch.HalfWidth - pitch.CornerRadius ? std::min(end, std::abs(p.x)) : end;
						}
					}
				}
			}

			// The bar's top edge, the posts' outer edges, the back of the frame.
			SWIM_CHECK(std::abs(high.y - (pitch.GoalHeight + pitch.PostRadius)) < 0.08f);
			SWIM_CHECK(std::abs(high.z - (pitch.GoalHalfWidth + pitch.PostRadius)) < 0.08f);
			SWIM_CHECK(std::abs(high.x - (pitch.HalfLength + pitch.GoalDepth)) < 0.12f);
			SWIM_CHECK(std::abs(low.x + high.x) < 0.01f);

			SWIM_CHECK(std::abs(top - pitch.WallHeight) < 0.12f);
			SWIM_CHECK(end > pitch.HalfLength - 0.02f && end < pitch.HalfLength + 0.15f);
		}
	}

	SWIM_TEST("Strikers", "CamerasStayOutOfTheStands")
	{
		for (const bool walls : { true, false })
		{
			const Pitch pitch = PitchOf(walls ? 5 : 11, 100, walls);
			// The broadcast camera is left where it is.
			const glm::vec3 broadcast(3.0f, 14.0f, pitch.HalfWidth + 24.0f);
			SWIM_CHECK(glm::length(Stadium::ClampCamera(pitch, broadcast) - broadcast) < 0.001f);
			const glm::vec3 player(4.0f, 1.2f, -2.0f);
			SWIM_CHECK(glm::length(Stadium::ClampCamera(pitch, player) - player) < 0.001f);

			for (const glm::vec3& p : { glm::vec3(500, -4, 0), glm::vec3(-500, 90, -500), glm::vec3(0, 0, 500), glm::vec3(1, 0.2f, pitch.HalfWidth + 2.0f) })
			{
				const glm::vec3 kept = Stadium::ClampCamera(pitch, p);
				SWIM_CHECK(kept.y > 0.0f && kept.y <= 25.0f);
				SWIM_CHECK(std::abs(kept.x) <= pitch.HalfLength + CameraSide + 0.001f);
				SWIM_CHECK(kept.z <= pitch.HalfWidth + CameraBack + 0.001f && kept.z >= -pitch.HalfWidth - FarClear);
				SWIM_CHECK(glm::length(Stadium::ClampCamera(pitch, kept) - kept) < 0.001f);
			}
		}
	}

	// What is painted on the ground, for the pitches that the game styles are played on.
	SWIM_TEST("Strikers", "SheetsAreBaked")
	{
		constexpr struct
		{
			GroundSize Size;
			int Players, Percent;
			GoalSize Goals;
			bool Walls;
		} usual[] = { { GroundSize::Small, 5, 100, GoalSize::Street, true }, { GroundSize::Small, 5, 100, GoalSize::Large, true }, { GroundSize::Medium, 7, 115, GoalSize::Large, false }, { GroundSize::Large, 11, 120, GoalSize::Full, false } };

		for (int stadium = 0; stadium < StadiumCount; ++stadium)
		{
			for (const auto& one : usual)
			{
				MatchRules rules;
				rules.TeamSize = one.Players;
				rules.PitchSize = one.Percent;
				rules.Goals = one.Goals;
				rules.Walls = one.Walls;
				const Pitch pitch = MakePitch(rules);
				const auto baked = ReadBakedModel(GetSheetFile(stadium, one.Size));

				for (const PitchSheet& sheet : LaySheets(stadium, pitch, GetBakedPitch(stadium, one.Size)))
				{
					const auto found = std::ranges::find(baked, sheet.Name + GetMeasures(pitch), &BakedNode::Name);
					SWIM_REQUIRE(found != baked.end());
					SWIM_REQUIRE(found->Positions.size() == sheet.Mesh.Indices.size());

					for (std::size_t i = 0; i < sheet.Mesh.Indices.size(); ++i)
					{
						const auto& at = sheet.Mesh.Vertices[sheet.Mesh.Indices[i]].Position;
						SWIM_REQUIRE(glm::distance(found->Positions[i], glm::vec3(at[0], at[1], at[2])) < 0.0005f);
					}
				}
			}
		}
	}

} // namespace
