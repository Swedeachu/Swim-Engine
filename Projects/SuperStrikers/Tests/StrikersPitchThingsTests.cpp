#include "Art/GoalNets.h"
#include "GameFiles.h"
#include "Play/PitchThings.h"
#include "Sim/Teams.h"
#include "Tests/BakedModel.h"
#include "Tests/Framework/Test.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

// The baked nets, and what lies and rolls on the pitch.
namespace
{

	using namespace SuperStrikers;
	using namespace SuperStrikers::Tests;

	SWIM_TEST("Strikers", "NetsFitTheirGoals")
	{
		Engine::TypeRegistry types;
		RegisterNetType(types);
		const auto files = GetGameFiles();
		SWIM_REQUIRE(files != nullptr);

		for (int size = 0; size < GoalSizeCount; ++size)
		{
			MatchRules rules;
			rules.Goals = static_cast<GoalSize>(size);
			const Pitch pitch = MakePitch(rules);
			NetAsset net;
			std::string error;
			SWIM_REQUIRE(files->ReadAsset("Assets/" + GoalNets::FileOf(pitch), types, "Goal Net", &net, &error));
			SWIM_REQUIRE(net.IsWhole());
			SWIM_CHECK(!net.Pinned.empty());
			float wide = 0.0f;
			float high = 0.0f;

			for (const glm::vec3& knot : net.Hanging)
			{
				wide = std::max(wide, std::abs(knot.z));
				high = std::max(high, knot.y);
				SWIM_CHECK(knot.y > 0.0f);
			}

			// Tied to the outside of the frame, so a hand's breadth past the posts at the most.
			SWIM_CHECK(wide > pitch.GoalHalfWidth && wide < pitch.GoalHalfWidth + 0.35f);
			SWIM_CHECK(high > pitch.GoalHeight && high < pitch.GoalHeight + 0.35f);
		}
	}

	SWIM_TEST("Strikers", "PitchThingsAreThere")
	{
		for (const char* name : { "Keg", "Can", "Grease", "Mud", "Ice", "Wrecking Ball", "Wave", "Mark", "Bolt 1", "Bolt 2", "Bolt 3" })
		{
			const auto nodes = ReadBakedModel(std::string(PitchThings::KitFolder) + "/" + name + ".glb");
			const auto node = std::ranges::find(nodes, name, &BakedNode::Name);
			SWIM_REQUIRE(node != nodes.end());
			SWIM_CHECK(!node->Positions.empty());
		}

		const auto assets = std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets";

		for (const char* name : { "Keg", "Can", "Grease", "Mud", "Ice", "Wrecking Ball", "Wave", "Mark", "Bolt", "Receiver", "Landing" })
		{
			SWIM_CHECK(std::filesystem::exists(assets / PitchThings::MaterialOf(name)));
		}

		for (int club = 0; club < TeamCount; ++club)
		{
			SWIM_CHECK(std::filesystem::exists(assets / PitchThings::CanPicture(club)));
		}
	}

} // namespace
