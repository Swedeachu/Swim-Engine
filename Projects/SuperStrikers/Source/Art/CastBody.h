#pragma once

#include "Art/CastRig.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{

	class TypeRegistry;

}

// The cast as the files of the project have it. For each club a captain, one kind of minion and a
// keeper, in the folder of the club's number:
//
//   Assets/Models/Cast/<club>/<part>.glb        skeleton and mesh: "Body", and the minions' "Back"
//   Assets/Models/Cast/<club>/<part>.swimdata   proportions, loose joints and how they carry themselves
//   Assets/Materials/Cast/<club>/<part> <coat>.swimmat
//
// SuperStrikersBaker makes them from Tools/Bake/CastModels*.cpp.
namespace SuperStrikers::Art
{

	enum class Part : std::uint8_t
	{
		Captain,
		Minion,
		Keeper,
		Count
	};

	inline constexpr int PartCount = static_cast<int>(Part::Count);

	inline constexpr Part PartOf(int slot) { return slot == 0 ? Part::Keeper : (slot == 1 ? Part::Captain : Part::Minion); }

	// Other paint on the same body.
	enum class Coat : std::uint8_t
	{
		Home,
		Away,
		Evil,
		Count
	};

	inline constexpr int CoatCount = static_cast<int>(Coat::Count);

	// A twin never changes its shirt: nobody but the twin wears those colours.
	Coat CoatOf(int team, bool away);

	// How somebody carries themselves; 1 is usual.
	struct Manner
	{
		float Bounce = 1.0f;   // Up and down in the run.
		float ArmSwing = 1.0f;
		float Stride = 1.0f;   // Length of the step.
		float Lean = 1.0f;
		float Sway = 1.0f;	   // Hips and shoulders.
		float Knees = 1.0f;	   // How high they come.
		float Wide = 1.0f;	   // How far apart the feet land.
		int Idle = 0;		   // Which habits: see CastPoses.
		int Party = 0;		   // A captain's own celebration.
	};

	// A data asset. The loose chains lie one after the other in lists of their numbers.
	struct BodyAsset
	{
		Build Shape;
		Manner Style;
		std::vector<Joint> Roots;
		std::vector<int> Lengths;		// Points of each chain.
		std::vector<glm::vec3> Points;	// Of all of them.
		std::vector<float> Stiff;
		std::vector<float> Damp;
		std::vector<float> Weight;
		std::vector<float> Most;
		std::vector<Chain::Life> Alive;
		std::vector<float> OffBody;
		std::vector<float> OffLegs;
	};

	BodyAsset MakeBodyAsset(const Skeleton& skeleton, const Manner& manner);

	Skeleton MakeSkeleton(const BodyAsset& body);

	void RegisterBodyType(Engine::TypeRegistry& types);

	// "Models/Cast/3/Captain", without an ending.
	std::string GetCastModel(int team, Part part);

	// `number`: of a minion's back with that number on it.
	std::string GetCastMaterial(int team, Part part, Coat coat, int number = 0);

	std::string GetBallMaterial(int team);

	inline constexpr const char* BallFile = "Models/Cast/Ball.glb";
	inline constexpr const char* IceFile = "Models/Cast/Ice.glb";
	inline constexpr const char* IceMaterial = "Materials/Pitch Things/Ice.swimmat"; // The wall's.

	// Reads the data asset; what is wrong is said once, and somebody of the usual build comes of it.
	BodyAsset ReadBody(int team, Part part);

	// Shirts would look the same from the stand.
	bool KitsClash(int home, int away);

} // namespace SuperStrikers::Art
