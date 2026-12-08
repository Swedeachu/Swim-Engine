#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

// Man Cat's characters: one 25-joint skeleton (a person with a tail and ears), procedural
// key poses and clips, and the meshes built on it from primitives (the hero's armour and
// fur, the thugs, the ninjas). Model space: feet at the origin, facing -Z, +X the right.
namespace Game::ManCat
{

	enum Joint : std::uint8_t
	{
		Pelvis,
		Spine,
		Chest,
		Neck,
		Head,
		ShoulderL,
		ArmL,
		ForearmL,
		HandL,
		ShoulderR,
		ArmR,
		ForearmR,
		HandR,
		ThighL,
		ShinL,
		FootL,
		ThighR,
		ShinR,
		FootR,
		Tail1,
		Tail2,
		Tail3,
		Tail4,
		EarL,
		EarR,
		JointCount
	};

	using JointMatrices = std::array<glm::mat4, JointCount>;
	using Palette = std::vector<std::array<float, 12>>;

	// Local joint rotations (from the bind pose, where every rotation is identity) and the
	// pelvis moved from its bind position.
	//
	// Angle conventions (degrees, X then Y then Z): on a limb that hangs down (arms, legs) +X
	// swings it forward; on the spine, neck and head +X leans back. +Y turns toward the left.
	// +Z tips anything hanging down toward +X (so the right arm lifts sideways with +Z, the
	// left with -Z) and leans an upright chain toward -X.
	struct Pose
	{
		std::array<glm::quat, JointCount> Rotation;
		glm::vec3 Offset{ 0.0f };

		Pose();
	};

	struct JointAngles
	{
		Joint Which;
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
	};

	glm::quat Euler(float x, float y, float z);

	// A relaxed stance with every listed joint replaced.
	Pose MakePose(std::initializer_list<JointAngles> angles, const glm::vec3& offset = glm::vec3(0.0f));

	Pose Lerp(const Pose& a, const Pose& b, float t);

	// `weight` of `b`'s rotations multiplied onto `a` (for additive layers: breathing, hit flinches).
	Pose Add(const Pose& a, const Pose& b, float weight);

	const std::array<int, JointCount>& Parents();

	const std::array<glm::vec3, JointCount>& BindPositions();

	JointMatrices ComputeJoints(const Pose& pose);

	// Foot IK: the ground under each foot, in model space relative to where the actor stands
	// (0 = his own floor, +0.15 a kerb under that foot). Each foot's animated path is carried
	// up or down by the ground under it, the pelvis drops when a foot has to reach down, and
	// each leg is solved as two bones (hip and knee) so the foot lands there with its own
	// orientation kept. `weight` fades it (0 off, in the air).
	void PlantFeet(Pose& pose, float groundL, float groundR, float weight);
	// A hand onto `target` (model space), blended in by `weight` (0..1).
	void ReachHand(Pose& pose, bool left, const glm::vec3& target, float weight);

	// Model-space joints into a skin palette (joint x inverse bind), relative to `space`
	// (the inverse of what the joints are expressed in, usually identity).
	void ComputePalette(const JointMatrices& joints, Palette& palette, const glm::mat4& space = glm::mat4(1.0f));

	// Keyed poses, eased between. Impact: when a strike connects (seconds).
	struct Clip
	{
		float Duration = 0.5f;
		float Impact = 0.0f;
		std::vector<std::pair<float, Pose>> Keys;
	};

	Pose Sample(const Clip& clip, float time);

	enum class ClipId : std::uint8_t
	{
		JabL,
		CrossR,
		HookL,
		UppercutR,
		FrontKickR,
		RoundhouseL,
		KneeR,
		ElbowL,
		TailWhip,
		FlyingKick,
		BackfistR,
		DropKick,
		Counter,
		CapeStun,
		GroundPound,
		Throw,
		Fire,
		Hit,
		Crit,
		SpinKick,
		Flip,
		GetUp,
		BatWindup,
		BatSwing,
		PunchWindup,
		Punch,
		ChairLift,
		ChairThrow,
		NinjaWindup,
		NinjaStrike,
		Block,
		Perch,
		Taunt,
		// More of the hero's blows, so a long fight never loops the same few.
		HammerfistR,
		SideKickL,
		AxeKickR,
		BodyHookR,
		Headbutt,
		SweepL,
		JumpKneeL,
		SpinElbowR,
		Haymaker,
		DoublePalm,
		LowKickR,
		PushKickL,
		ElbowDownR,
		JumpSpinKick,
		// The thugs' other attacks (each windup leads into its own swing) and more ways to take a blow.
		ThugHookWindup,
		ThugHook,
		ThugKickWindup,
		ThugKick,
		BatSideWindup,
		BatSide,
		NinjaSpinWindup,
		NinjaSpin,
		HitHead,
		HitGut,
		HitSpin,
		Count
	};

	const Clip& GetClip(ClipId id);

	// The base poses movement blends between.
	Pose IdlePose(float time, bool guard);
	// speed 0..1 jog, 1..2 sprint; turn -1..1 leans the body into a turn (positive: to the left).
	Pose StridePose(float phase, float speed, float turn = 0.0f);
	Pose SlidePose();
	Pose AirPose(float rising);
	Pose GlidePose(float dive, float bank);
	// The glide alive: the legs trail and shiver in the wind (harder with speed), the arms
	// tremble on the wings, a turn rolls the wings (the inside one dips) and twists the hips,
	// the head looks into it.
	Pose GlidePose(float dive, float bank, float time, float speed);
	// Through a slide (0 dropping in .. 1 about to rise): down into it, then gathering to stand.
	Pose SlidePose(float progress);
	// The same pose for the other side of the body (left for right).
	Pose Mirror(const Pose& pose);
	// The small life nobody holds still without: slow drifting sway in the spine, head and
	// shoulders, arms and fingers never quite fixed (additive; `amount` 0..1).
	Pose LifeLayer(float time, float seed, float amount);
	Pose GrapplePose(float time);
	// Shot straight up by the grapnel boost: a bullet, head first, arms pinned, a corkscrew; then
	// (over 0..1 of `over`) nosing over toward the glide.
	Pose LaunchPose(float time, float over);
	Pose PerchPose(float time);
	// Flying at a thug across the crowd: leaning hard in, arms swept back, one knee driving.
	Pose LeapPose(float progress);
	Pose DizzyPose(float time);
	Pose FrozenPose();
	Pose LyingPose();

	// The tail and ears are never still.
	void AnimateTail(Pose& pose, float time, float speed, float alert);

	enum class Look : std::uint8_t
	{
		Hero,
		Thug,
		BatThug,
		Ninja,
		Count
	};

	struct CharacterMeshes
	{
		Engine::ProceduralMeshes::SkinnedMeshData Body;
		Engine::ProceduralMeshes::SkinnedMeshData Fur;	// Shells (empty but for the hero).
		Engine::ProceduralMeshes::SkinnedMeshData Eyes; // Glowing lenses (hero only).
	};

	CharacterMeshes BuildCharacter(Look look);

	const char* MeshName(Look look);

	// Shared textures: the characters' colour and metal/roughness atlases, the fur strands.
	struct TextureImage
	{
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		std::vector<std::uint8_t> Rgba;
	};

	TextureImage BuildAtlas();
	TextureImage BuildAtlasSurface(); // glTF metal/roughness: G roughness, B metal.

	// The colour, metal/roughness and normal atlases in one pass.
	struct AtlasImages
	{
		TextureImage Color;
		TextureImage Surface;
		TextureImage Normal;
	};

	AtlasImages BuildAtlasImages();
	TextureImage BuildFurTexture();

	inline constexpr int FurShells = 8;

} // namespace Game::ManCat
