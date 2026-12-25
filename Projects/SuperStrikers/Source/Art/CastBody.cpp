#include "Art/CastBody.h"

#include "GameFiles.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Sim/Teams.h"

#include <algorithm>
#include <cmath>
#include <iostream>

namespace SuperStrikers::Art
{

	namespace
	{

		constexpr const char* PartNames[] = { "Captain", "Minion", "Keeper" };
		constexpr const char* CoatNames[] = { "", " Away", " Evil" };

		std::vector<std::string> JointNames()
		{
			return { "Pelvis", "Spine", "Chest", "Neck", "Head", "Jaw", "Lids", "EyeL", "EyeR", "BrowL", "BrowR", "ShoulderL", "ArmL", "ForearmL", "HandL", "FingersL", "ThumbL", "ShoulderR", "ArmR", "ForearmR",
				"HandR", "FingersR", "ThumbR", "ThighL", "ShinL", "FootL", "ToeL", "ThighR", "ShinR", "FootR", "ToeR" };
		}

		// A list that is too short goes on with what is usual.
		template <typename T> T At(const std::vector<T>& list, std::size_t i, T otherwise) { return i < list.size() ? list[i] : otherwise; }

	} // namespace

	Coat CoatOf(int team, bool away) { return IsEvil(team) ? Coat::Evil : (away ? Coat::Away : Coat::Home); }

	std::string GetCastModel(int team, Part part) { return "Models/Cast/" + std::to_string(ClubOf(team)) + "/" + PartNames[static_cast<int>(part)]; }

	std::string GetCastMaterial(int team, Part part, Coat coat, int number)
	{
		return "Materials/Cast/" + std::to_string(ClubOf(team)) + "/" + PartNames[static_cast<int>(part)] + CoatNames[static_cast<int>(coat)] + (number > 0 ? " Back " + std::to_string(number) : "") + ".swimmat";
	}

	std::string GetBallMaterial(int team) { return "Materials/Cast/" + std::to_string(ClubOf(team)) + "/Ball.swimmat"; }

	BodyAsset MakeBodyAsset(const Skeleton& skeleton, const Manner& manner)
	{
		BodyAsset out;
		out.Shape = skeleton.Body;
		out.Style = manner;
		// MakeSkeleton takes the head and what hangs on it at its size before HeadSize.
		const float head = out.Shape.HeadSize;
		out.Shape.Eye /= head;
		out.Shape.HeadUp /= head;
		out.Shape.HeadRadius /= head;

		for (const Chain& chain : skeleton.Chains)
		{
			const bool scaled = chain.Root >= Head && chain.Root <= BrowR;
			out.Roots.push_back(chain.Root);
			out.Lengths.push_back(static_cast<int>(chain.Points.size()));

			for (const glm::vec3& point : chain.Points)
			{
				out.Points.push_back(scaled ? point / head : point);
			}

			out.Stiff.push_back(chain.Stiff);
			out.Damp.push_back(chain.Damp);
			out.Weight.push_back(chain.Weight);
			out.Most.push_back(chain.Most);
			out.Alive.push_back(chain.Alive);
			out.OffBody.push_back(chain.Body);
			out.OffLegs.push_back(chain.Legs);
		}

		return out;
	}

	Skeleton MakeSkeleton(const BodyAsset& body)
	{
		std::vector<Chain> chains;
		std::size_t point = 0;

		for (std::size_t i = 0; i < body.Roots.size(); ++i)
		{
			Chain chain;
			const auto length = static_cast<std::size_t>(std::max(At(body.Lengths, i, 0), 0));

			if (length < 2 || point + length > body.Points.size())
			{
				break;
			}

			chain.Root = body.Roots[i];
			chain.Points.assign(body.Points.begin() + static_cast<std::ptrdiff_t>(point), body.Points.begin() + static_cast<std::ptrdiff_t>(point + length));
			point += length;
			chain.Stiff = At(body.Stiff, i, chain.Stiff);
			chain.Damp = At(body.Damp, i, chain.Damp);
			chain.Weight = At(body.Weight, i, chain.Weight);
			chain.Most = At(body.Most, i, chain.Most);
			chain.Alive = At(body.Alive, i, chain.Alive);
			chain.Body = At(body.OffBody, i, chain.Body);
			chain.Legs = At(body.OffLegs, i, chain.Legs);
			chains.push_back(std::move(chain));
		}

		return MakeSkeleton(body.Shape, std::move(chains));
	}

	void RegisterBodyType(Engine::TypeRegistry& types)
	{
		using Engine::FieldFlags;
		auto body = types.Data<BodyAsset>("Body", { .Category = "Strikers", .Tooltip = "One of the cast: proportions in metres, how they move, and what hangs loose on them. The mesh beside it is made for these proportions.", .Tint = 0x5fb3f2 });
		const auto manner = [&](const char* name, float Manner::*what, const char* tip)
		{ body.Field(name, [what](BodyAsset& b) -> float& { return b.Style.*what; }, { .Tooltip = tip, .Min = 0.0, .Max = 3.0, .Flags = FieldFlags::Slider }); };
		manner("Bounce", &Manner::Bounce, "Up and down in the run. 1 is usual.");
		manner("ArmSwing", &Manner::ArmSwing, "1 is usual.");
		manner("Stride", &Manner::Stride, "Length of the step.");
		manner("Lean", &Manner::Lean, "Into the run.");
		manner("Sway", &Manner::Sway, "Of hips and shoulders.");
		manner("Knees", &Manner::Knees, "How high they come.");
		manner("Wide", &Manner::Wide, "How far apart the feet land.");
		body.Field("Idle", [](BodyAsset& b) -> int& { return b.Style.Idle; }, { .Tooltip = "Which habits when standing about." });
		body.Field("Party", [](BodyAsset& b) -> int& { return b.Style.Party; }, { .Tooltip = "A captain's own celebration." });
		const auto size = [&](const char* name, float Build::*what) { body.Field(name, [what](BodyAsset& b) -> float& { return b.Shape.*what; }); };
		size("Thigh", &Build::Thigh);
		size("Shin", &Build::Shin);
		size("Ankle", &Build::Ankle);
		size("HipWide", &Build::HipWide);
		size("Waist", &Build::Waist);
		size("Belly", &Build::Belly);
		size("Bust", &Build::Bust);
		size("Neck", &Build::Neck);
		size("ShoulderWide", &Build::ShoulderWide);
		size("ShoulderUp", &Build::ShoulderUp);
		size("UpperArm", &Build::UpperArm);
		size("Forearm", &Build::Forearm);
		size("Palm", &Build::Palm);
		size("Instep", &Build::Instep);
		size("Toes", &Build::Toes);
		size("Heel", &Build::Heel);
		body.Field("Eye", [](BodyAsset& b) -> glm::vec3& { return b.Shape.Eye; }, { .Tooltip = "The right one, from the head joint." });
		size("HeadUp", &Build::HeadUp);
		size("HeadRadius", &Build::HeadRadius);
		size("BodyRadius", &Build::BodyRadius);
		size("HandRadius", &Build::HandRadius);
		size("HeadSize", &Build::HeadSize);
		size("Hunch", &Build::Hunch);
		size("Stoop", &Build::Stoop);
		size("ArmsOut", &Build::ArmsOut);
		size("LegsOut", &Build::LegsOut);
		body.Field("LooseRoots", &BodyAsset::Roots, { .Tooltip = "For each tail, ear or coat tip: the joint it hangs on.", .Choices = JointNames() })
			.Field("LooseLengths", &BodyAsset::Lengths, { .Tooltip = "How many of the points are its own." })
			.Field("LoosePoints", &BodyAsset::Points)
			.Field("LooseStiff", &BodyAsset::Stiff)
			.Field("LooseDamp", &BodyAsset::Damp)
			.Field("LooseWeight", &BodyAsset::Weight)
			.Field("LooseMost", &BodyAsset::Most, { .Tooltip = "Radians a joint may bend." })
			.Field("LooseAlive", &BodyAsset::Alive, { .Choices = { "None", "Wave", "Wing", "Ear", "Writhe" } })
			.Field("LooseOffBody", &BodyAsset::OffBody, { .Tooltip = "Metres that cloth stays from the middle of the trunk." })
			.Field("LooseOffLegs", &BodyAsset::OffLegs, { .Tooltip = "Metres that it stays from the middle of a thigh." });
	}

	BodyAsset ReadBody(int team, Part part)
	{
		struct Known : Engine::TypeRegistry
		{
			Known() { RegisterBodyType(*this); }
		};

		static const Known types;
		BodyAsset body;
		const std::string path = "Assets/" + GetCastModel(team, part) + ".swimdata";
		std::string error = "there are no files";

		if (const auto files = GetGameFiles(); !files || !files->ReadAsset(path, types, "Body", &body, &error))
		{
			std::cerr << "[Strikers] " << path << ": " << error << '\n';
		}

		return body;
	}

	bool KitsClash(int home, int away)
	{
		const auto light = [](const glm::vec3& c) { return glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f)); };
		const glm::vec3 a = GetTeam(home).Primary;
		const glm::vec3 b = GetTeam(away).Primary;
		// By hue more than by light: a dim ground takes the light away.
		const glm::vec3 d = a - b;
		return home == away || glm::length(d) < 0.36f || (glm::length(d) < 0.55f && std::abs(light(a) - light(b)) < 0.1f && glm::dot(glm::normalize(a), glm::normalize(b)) > 0.93f);
	}

} // namespace SuperStrikers::Art
