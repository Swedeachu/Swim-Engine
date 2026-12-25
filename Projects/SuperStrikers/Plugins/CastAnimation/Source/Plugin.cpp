#include "Editor/Plugin/AnimationFigure.h"
#include "Editor/Plugin/EditorPlugin.h"

#include "Art/CastBody.h"
#include "Art/CastPoses.h"
#include "Art/CastRig.h"
#include "Art/CastStore.h"
#include "GameFiles.h"
#include "Sim/Teams.h"

#include "Engine/Systems/Animation/ChannelClip.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The cast in the Animation panel: what its channels are, and a figure that stands as a clip has it.
namespace
{

	using namespace SuperStrikers;
	using namespace SuperStrikers::Art;
	using Swim::Animation::ChannelClip;
	using Swim::Animation::ChannelRig;
	using Swim::Animation::RigChannel;

	struct Character
	{
		int Team = 0;
		int Slot = 1;
	};

	// Before the last word of a channel's name comes its group: "Right Leg Knee". Those of the face are one word.
	ChannelRig MakeRig()
	{
		struct Known
		{
			const char* End; // Of the name.
			float Least;
			float Most;
			const char* Means;
			bool Flips = false;
		};

		// The first that fits counts.
		static constexpr Known all[]{
			{ "Turn Yaw", -360, 360, "The whole body about its hips, to its left.", true },
			{ "Turn Pitch", -360, 360, "The whole body forward: 90 lies on the face." },
			{ "Turn Roll", -360, 360, "The whole body to its right.", true },
			{ "Shift Right", -1.5f, 1.5f, "Of the hips, in leg lengths.", true },
			{ "Shift Up", -1.2f, 2.5f, "Of the hips, in leg lengths." },
			{ "Shift Forward", -1.5f, 1.5f, "Of the hips, in leg lengths." },
			{ "Hips Twist", -90, 90, "The pelvis alone, to the left.", true },
			{ "Hips Tip", -60, 60, "The pelvis alone, forward." },
			{ "Hips Side", -45, 45, "The pelvis alone, down to the right.", true },
			{ "Spine Bend", -60, 90, "Forward." },
			{ "Spine Twist", -60, 60, "To the left.", true },
			{ "Spine Side", -45, 45, "To the right.", true },
			{ "Chest Bend", -45, 60, "Forward." },
			{ "Chest Twist", -60, 60, "To the left.", true },
			{ "Chest Side", -45, 45, "To the right.", true },
			{ "Head Nod", -60, 60, "Forward." },
			{ "Head Turn", -90, 90, "To the left.", true },
			{ "Head Side", -45, 45, "To the right.", true },
			{ "Arm Swing", -90, 200, "Forward." },
			{ "Arm Raise", -20, 180, "Out to the side." },
			{ "Arm Twist", -90, 90, "Turns the elbow's bend across the body." },
			{ "Arm Elbow", 0, 150, "Bent." },
			{ "Arm Roll", -90, 120, "The palm from inward to forward." },
			{ "Arm Wrist", -70, 80, "Bent to the palm." },
			{ "Arm Curl", 0, 100, "Fingers: 0 flat, 90 a fist." },
			{ "Arm Shrug", -15, 40, "The shoulder up." },
			{ "Leg Swing", -80, 140, "Forward." },
			{ "Leg Spread", -30, 90, "Out to the side." },
			{ "Leg Twist", -45, 60, "The toes outward." },
			{ "Leg Knee", 0, 150, "Bent." },
			{ "Leg Point", -35, 60, "The toes down." },
			{ "Leg Toe", -20, 60, "The toes bent up." },
			{ "Leg Stand", 0, 1, "1: this foot stays on the ground, and the leg goes where that takes it." },
			{ "Mouth", 0, 1, "Open." },
			{ "Lids", 0, 1, "Shut." },
			{ "Brow", -1, 1, "-1 worried, 1 furious." },
			{ "Wings", 0, 3, "0 folded, 1 spread, more beats them." },
		};
		ChannelRig rig;
		const Figure rest;
		int number = 0;

		for (const std::string_view name : ChannelNames())
		{
			RigChannel one;
			one.Name = name;
			const auto space = name.rfind(' ');
			one.Group = space == std::string_view::npos ? "Face" : std::string(name.substr(0, space));
			one.Label = space == std::string_view::npos ? std::string(name) : std::string(name.substr(space + 1));
			one.Rest = Channels(rest)[number++];

			if (const Known* known = std::find_if(std::begin(all), std::end(all), [name](const Known& each) { return name.ends_with(each.End); }); known != std::end(all))
			{
				one.Least = known->Least;
				one.Most = known->Most;
				one.Tooltip = known->Means;
				one.Flips = known->Flips;
			}

			one.Step = one.Most - one.Least > 10.0f ? 1.0f : 0.01f;

			if (one.Group == "Turn" || one.Group == "Shift")
			{
				one.Label = one.Group + " " + one.Label;
				one.Group = "Body";
			}

			for (const auto& [side, other] : { std::pair{ "Left ", "Right " }, std::pair{ "Right ", "Left " } })
			{
				if (name.starts_with(side))
				{
					one.Mirror = other + std::string(name.substr(std::string_view(side).size()));
				}
			}

			rig.Channels.push_back(std::move(one));
		}

		std::vector<std::string> meets;

		for (int i = 0; i < static_cast<int>(Meets::Count); ++i)
		{
			meets.emplace_back(ToString(static_cast<Meets>(i)));
		}

		const Clip usual;
		rig.Settings = {
			{ "With", std::string(ToString(usual.With)), meets, "What of the body goes to the ball around the contact." },
			{ "Window", usual.Window, {}, "Beats before the contact over which it goes there." },
			{ "Gaze", usual.Gaze, {}, "How much the head follows the ball." },
			{ "Quick", usual.Quick, {}, "The first beat takes this many seconds at most (falls)." },
			{ "Lies", usual.Lies, {}, "Some of it is on the ground that is not a foot." },
		};
		rig.Marks = { { 0.0f, "Start" }, { 1.0f, "Contact" }, { 2.0f, "End" } };
		rig.Length = 2.0f;
		return rig;
	}

	glm::vec3 PlaceOf(const glm::mat4& joint) { return glm::vec3(joint[3]); }

	// As the match shows it, without what the ball and running add: feet that stand are on the ground.
	Joints Stand(const Skeleton& bones, const ChannelClip& file, float at)
	{
		Figure figure;
		Swim::Animation::ChannelBinding(file, ChannelNames()).Sample(file, at, { Channels(figure), static_cast<std::size_t>(FigureChannels) });
		const Build& b = bones.Body;
		Pose pose = ToPose(bones, figure);
		Joints joints{};
		ComputeJoints(bones, pose, joints);
		std::array<glm::vec3, 2> ankles{};
		std::array<glm::quat, 2> soles{};
		const std::array<float, 2> stands{ std::clamp(figure.LeftLeg.Stand, 0.0f, 1.0f), std::clamp(figure.RightLeg.Stand, 0.0f, 1.0f) };
		float drop = 0.0f;

		for (std::size_t side = 0; side < 2; ++side)
		{
			const glm::vec3 ahead = glm::vec3(joints[Pelvis] * glm::vec4(0, 0, -1, 0));
			const glm::quat sole = AboutY(glm::length(glm::vec2(ahead.x, ahead.z)) > 0.5f ? glm::degrees(std::atan2(-ahead.x, -ahead.z)) : 0.0f) * AboutY(side == 1 ? -7.0f : 7.0f);
			glm::vec3 toe = PlaceOf(joints[side == 1 ? ToeR : ToeL]);
			toe.y = 0.0f;
			soles[side] = sole;
			ankles[side] = toe + sole * glm::vec3(0.0f, b.Ankle, b.Instep);
			const glm::vec3 hip = PlaceOf(joints[side == 1 ? ThighR : ThighL]);
			const float reach = b.Leg() * 0.992f;
			const glm::vec2 flat(hip.x - ankles[side].x, hip.z - ankles[side].z);
			const float most = ankles[side].y + std::sqrt(std::max(reach * reach - glm::dot(flat, flat), 0.09f * reach * reach));
			drop = std::max(drop, (hip.y - most) * stands[side]);
		}

		pose.Hips.y -= std::min(drop, 0.3f * b.Leg());
		ComputeJoints(bones, pose, joints);

		for (std::size_t side = 0; side < 2; ++side)
		{
			ReachLeg(bones, pose, joints, side == 1, ankles[side], soles[side], stands[side]);
		}

		ComputeJoints(bones, pose, joints);
		return joints;
	}

	std::vector<SwimEditor::PluginJoint> NameJoints(const Joints& joints)
	{
		struct Named
		{
			Joint Which;
			const char* Name;
			int Parent; // In this list.
			std::vector<std::string> Channels;
		};

		static const std::vector<Named> all = []
		{
			std::vector<Named> list{
				{ Pelvis, "Body", -1, { "Turn Yaw", "Turn Pitch", "Turn Roll", "Shift Right", "Shift Up", "Shift Forward" } },
				{ Spine, "Spine", 0, { "Spine Bend", "Spine Twist", "Spine Side" } },
				{ Chest, "Chest", 1, { "Chest Bend", "Chest Twist", "Chest Side" } },
				{ Head, "Head", 2, { "Head Nod", "Head Turn", "Head Side" } },
			};

			for (const bool right : { false, true })
			{
				const std::string side = right ? "Right " : "Left ";
				const auto joint = [right](Joint left) { return right ? Opposite(left) : left; };
				const auto of = [&](const char* limb, std::initializer_list<const char*> names)
				{
					std::vector<std::string> channels;

					for (const char* name : names)
					{
						channels.push_back(side + limb + name);
					}

					return channels;
				};
				const int first = static_cast<int>(list.size());
				static constexpr const char* names[2][7]{ { "Left Arm", "Left Elbow", "Left Hand", "Left Leg", "Left Knee", "Left Foot", "Left Toes" },
					{ "Right Arm", "Right Elbow", "Right Hand", "Right Leg", "Right Knee", "Right Foot", "Right Toes" } };
				const auto& called = names[right ? 1 : 0];
				list.push_back({ joint(ArmL), called[0], 2, of("Arm ", { "Swing", "Raise", "Twist" }) });
				list.push_back({ joint(ForearmL), called[1], first, of("Arm ", { "Elbow", "Twist" }) });
				list.push_back({ joint(HandL), called[2], first + 1, of("Arm ", { "Wrist", "Roll" }) });
				list.push_back({ joint(ThighL), called[3], 0, of("Leg ", { "Swing", "Spread", "Twist" }) });
				list.push_back({ joint(ShinL), called[4], first + 3, of("Leg ", { "Knee" }) });
				list.push_back({ joint(FootL), called[5], first + 4, of("Leg ", { "Point" }) });
				list.push_back({ joint(ToeL), called[6], first + 5, of("Leg ", { "Toe" }) });
			}

			return list;
		}();
		std::vector<SwimEditor::PluginJoint> found;

		for (const Named& one : all)
		{
			found.push_back({ one.Name, one.Parent, joints[one.Which], one.Channels });
		}

		return found;
	}

	struct Shown
	{
		std::vector<Character> Characters;
		SwimEditor::AnimationFigure Figure;

		const Model& GetModel(int character) const
		{
			const Character& who = Characters.at(static_cast<std::size_t>(character));
			return ModelOf(who.Team, PartOf(who.Slot), false);
		}

		bool Show(Engine::Scene& scene, int character, const ChannelClip& clip, float at)
		{
			Engine::SceneContent* content = scene.GetContent();

			if (!content)
			{
				return false;
			}

			const Model& model = GetModel(character);
			const Joints joints = Stand(model.Bones, clip, at);
			return Figure.Show(
				scene, character,
				[&]
				{
					std::vector<SwimEditor::AnimationFigure::Layer> layers;

					for (const Layer& layer : LayersOf(*content, model, Characters.at(static_cast<std::size_t>(character)).Slot))
					{
						layers.push_back({ layer.Mesh, content->GetMaterial(layer.Material) });
					}

					return layers;
				},
				[&](std::uint32_t, SwimEditor::AnimationFigure::Palette& palette) { ComputePalette(model.Bones, joints, palette); });
		}
	};

} // namespace

SWIM_PLUGIN(CastAnimation)
{
	SetGameFiles(Engine::ProjectFiles::FromFolder(editor.GetProject().GetFolder()));
	auto shown = std::make_shared<Shown>();
	std::vector<std::string> names;

	for (const int slot : { 1, 0, 3 })
	{
		for (int team = 0; team < TeamCount; ++team)
		{
			const TeamInfo& club = GetTeam(team);
			shown->Characters.push_back({ team, slot });
			names.push_back(slot == 1 ? std::string(club.Captain) : slot == 0 ? "Keeper of " + std::string(club.Name) : std::string(club.Minion) + " of " + club.Name);
		}
	}

	editor.AddAnimationStage({
		.Folder = "Animations",
		.Rig = MakeRig(),
		.UnitSeconds = 0.5f,
		.Characters = std::move(names),
		.Show = [shown](Engine::Scene& scene, int character, const ChannelClip& clip, float at) { return shown->Show(scene, character, clip, at); },
		.Clear = [shown](Engine::Scene* scene) { shown->Figure.Clear(scene); },
		.GetJoints = [shown](int character, const ChannelClip& clip, float at) { return NameJoints(Stand(shown->GetModel(character).Bones, clip, at)); },
	});
}
