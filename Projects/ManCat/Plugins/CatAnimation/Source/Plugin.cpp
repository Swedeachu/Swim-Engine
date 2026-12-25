#include "Editor/Plugin/AnimationFigure.h"
#include "Editor/Plugin/EditorPlugin.h"

#include "Cast/ManCatMoves.h"
#include "Cast/ManCatRig.h"
#include "City/ManCatArt.h"

#include "Engine/Systems/Animation/ChannelClip.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

// Man Cat and the thugs in the Animation panel.
namespace
{

	using namespace ManCat;
	using Swim::Animation::ChannelClip;

	// As a fight plays it (ManCatMoves.cpp makes its clips the same way): whole poses, that carry on through
	// their keys and whip into the impact.
	Pose Strike(const ChannelClip& file, float at)
	{
		Clip clip;

		for (const float time : file.GetTimes())
		{
			clip.Keys.emplace_back(time, PoseOf(file, time));
		}

		for (const auto& event : file.Events)
		{
			clip.Impact = event.Name == "Impact" ? event.At : clip.Impact;
		}

		return Sample(clip, at);
	}

	JointMatrices Stand(const ChannelClip& clip, float at, bool strikes) { return ComputeJoints(strikes && clip.Loop <= 0.0f ? Strike(clip, at) : PoseOf(clip, at)); }

	std::vector<SwimEditor::PluginJoint> NameJoints(const JointMatrices& joints)
	{
		std::vector<SwimEditor::PluginJoint> found;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			// Three channels each: "Left Arm X", Y and Z. The last three move the body.
			const auto& names = GetChannelNames();
			const std::string_view first = names[i * 3];
			SwimEditor::PluginJoint joint{ std::string(first.substr(0, first.size() - 2)), Parents()[i], joints[i], { names.begin() + static_cast<std::ptrdiff_t>(i) * 3, names.begin() + static_cast<std::ptrdiff_t>(i) * 3 + 3 } };

			if (i == Pelvis)
			{
				joint.Channels.insert(joint.Channels.end(), names.end() - 3, names.end());
			}

			found.push_back(std::move(joint));
		}

		return found;
	}

	struct Shown
	{
		SwimEditor::AnimationFigure Figure;

		bool Show(Engine::Scene& scene, Look look, const JointMatrices& joints)
		{
			return Figure.Show(
				scene, static_cast<int>(look),
				[&]
				{
					std::vector<SwimEditor::AnimationFigure::Layer> layers;

					for (const char* part : { "Body", "Fur", "Eyes" })
					{
						if (const auto* skin = GetSkin(scene, GetModelName(look), part))
						{
							layers.push_back({ skin->Mesh, skin->MaterialSet });
						}
					}

					return layers;
				},
				[&](std::uint32_t, SwimEditor::AnimationFigure::Palette& palette) { ComputePalette(joints, palette); });
		}
	};

} // namespace

SWIM_PLUGIN(CatAnimation)
{
	const auto shown = std::make_shared<Shown>();
	const auto add = [&](const char* folder, bool strikes)
	{
		editor.AddAnimationStage({
			.Folder = folder,
			.Rig = DescribeChannels(),
			.Characters = { "Man Cat", "Thug", "Thug with a Bat", "Ninja" }, // As Look has them.
			.Show = [shown, strikes](Engine::Scene& scene, int character, const ChannelClip& clip, float at) { return shown->Show(scene, static_cast<Look>(character), Stand(clip, at, strikes)); },
			.Clear = [shown](Engine::Scene* scene) { shown->Figure.Clear(scene); },
			.GetJoints = [strikes](int, const ChannelClip& clip, float at) { return NameJoints(Stand(clip, at, strikes)); },
		});
	};
	add("Animations", false);

	for (const char* folder : { "Animations/Fights", "Animations/Hurt", "Animations/Thugs" })
	{
		add(folder, true);
	}
}
