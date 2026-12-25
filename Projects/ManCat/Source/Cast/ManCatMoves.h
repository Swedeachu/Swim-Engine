#pragma once

#include "Cast/ManCatRig.h"

#include "Engine/Systems/Animation/ChannelRig.h"

#include <array>
#include <memory>
#include <string_view>

namespace Engine
{

	class ProjectFiles;

} // namespace Engine

// The movements in Assets/Animations: blows and reactions, played once with their keys in seconds, and the
// poses and cycles that moving about is blended from. Files changed in the editor are taken over at once.
namespace ManCat
{

	// A pose as the files say it: degrees of each joint (see Pose), and the body moved, in metres. What a
	// file has no channel for is 0.
	struct Shape
	{
		std::array<glm::vec3, JointCount> Degrees{};
		glm::vec3 Offset{ 0.0f };
	};

	inline constexpr std::size_t ShapeChannels = (static_cast<std::size_t>(JointCount) + 1) * 3;
	static_assert(sizeof(Shape) == ShapeChannels * sizeof(float));

	// "Pelvis X", "Pelvis Y" ... "Right Ear Z", "Body X", "Body Y", "Body Z".
	const std::array<std::string_view, ShapeChannels>& GetChannelNames();

	// What these are, for whoever edits a file.
	Swim::Animation::ChannelRig DescribeChannels();

	Pose ToPose(const Shape& shape);

	// Of any file, at the time of its keys.
	Pose PoseOf(const Swim::Animation::ChannelClip& file, float at);

	// Joint by joint, in degrees.
	Shape Mix(const Shape& a, const Shape& b, float t);
	Shape Sum(const Shape& a, const Shape& b, float weight = 1.0f);
	Shape Mirror(const Shape& shape);

	enum class Motion : std::uint8_t
	{
		AtEase,
		Breathing, // Added to it.
		LookAbout, // Added to it, and on guard.
		OnGuard,
		Bounce,	   // Added to it.
		Perch,
		PerchLook, // Added to it.
		Walk,	   // The slowest, the usual and the fastest run: one cycle is two steps.
		Jog,
		Sprint,
		Brake,
		Pivot,	   // Turning to the left.
		Slide,	   // 0..1: from dropping in to standing up.
		Air,	   // 0: falling, 1: rising.
		Leap,	   // 0..1: from the jump to the blow.
		Grapple,
		Launch,
		Glide,
		Dive,
		BankLeft,  // Added to them.
		Paddle,	   // Added to them.
		Dizzy,
		Frozen,
		Lying,
		Count
	};

	// Without the folder and the ending: "Movement/Jog".
	std::string_view GetFileName(ClipId id);
	std::string_view GetFileName(Motion motion);

	// At a key's time; of a cycle, at a part of it.
	Shape SampleMotion(Motion motion, float at);

	// Of a cycle, after so many seconds.
	Shape PlayMotion(Motion motion, float seconds);

	// Begins to read them, before anybody asks for one. Null changes nothing.
	void PrepareMoves(std::shared_ptr<const Engine::ProjectFiles> files);

	// Once a frame: takes over changed files. True: something is new.
	bool UpdateMoves();

} // namespace ManCat
