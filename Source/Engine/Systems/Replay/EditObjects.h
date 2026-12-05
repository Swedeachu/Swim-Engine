#pragma once

#include "Engine/Systems/Replay/ReplayTrack.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Material overrides on an imported model, keyed in the clip's source seconds. An empty
	// track keeps the model's own value.
	struct ObjectMaterial
	{
		Track<Vec3> Tint;		// Multiplies the base colour (linear).
		Track<float> Roughness; // 0..1, replaces.
		Track<float> Metallic;	// 0..1, replaces.
		Track<Vec3> Emissive;	// Linear radiance added (replaces the model's).
		Track<float> Opacity;	// 0..1; below 1 draws blended.
	};

	// Plays one of the model's animation clips. Its time is (source - Start) * Speed + Offset,
	// wrapped by the host when Loop is on (or held at the ends).
	struct ObjectAnimation
	{
		std::string Clip;	// The model's animation name; empty: its first.
		double Start = 0.0; // Clip source seconds where it starts.
		float Speed = 1.0f;
		double Offset = 0.0;
		bool Loop = true;
	};

	// A model placed in a clip's scene (imported glTF, a "model" bin item). The transform is
	// always there; material and animation are components added when needed.
	struct SceneObject
	{
		std::string Id; // Unique in its clip ("obj-1"...).
		std::string Name;
		std::string Model; // Bin item id.
		bool Visible = true;
		Track<Vec3> Position; // World units.
		Track<Vec3> Rotation; // Degrees: pitch, yaw, roll.
		Track<Vec3> Scale;	  // Per axis (default 1).
		std::optional<ObjectMaterial> Material;
		std::optional<ObjectAnimation> Animation;
	};

	Tooling::Json ToJson(const SceneObject& object);

	// Reads the fields present in json over base (a partial update). Components: "material"
	// (null removes it) and "animation" (null removes it).
	SceneObject SceneObjectFromJson(const Tooling::Json& json, SceneObject base = {});

	// Keys a channel at source seconds (remove: deletes the key there). Channels: position,
	// rotation, scale (vectors; a number for scale means uniform), tint, emissive (colours),
	// roughness, metallic, opacity (numbers). Material channels add the material component.
	// Throws std::invalid_argument on an unknown channel or a bad value.
	void KeyObject(SceneObject& object, std::string_view channel, double source, const Tooling::Json& value, EaseSpec ease = Ease::Linear,
		bool remove = false);

	// One object as a host draws it at a time: everything evaluated.
	struct EditObjectView
	{
		std::uint64_t Clip = 0;
		std::string Object;
		std::string Name;
		std::string Model;	   // Bin item id.
		std::string ModelPath; // The bin item's file, resolved against the project folder.
		Vec3 Position{ 0.0f, 0.0f, 0.0f };
		Vec3 Rotation{ 0.0f, 0.0f, 0.0f };
		Vec3 Scale{ 1.0f, 1.0f, 1.0f };
		// Material overrides (unset: the model's own).
		std::optional<Vec3> Tint;
		std::optional<float> Roughness;
		std::optional<float> Metallic;
		std::optional<Vec3> Emissive;
		std::optional<float> Opacity;
		// Animation (Animate false: none): the clip and its time in seconds, before looping.
		bool Animate = false;
		std::string AnimationClip;
		double AnimationTime = 0.0;
		bool Loop = true;
	};

	// Evaluates an object at the clip's source seconds (Clip, ModelPath left to the caller).
	EditObjectView EvaluateObject(const SceneObject& object, double source);

} // namespace Swim::Replay
