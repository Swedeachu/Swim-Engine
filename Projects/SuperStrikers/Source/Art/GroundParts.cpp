#include "Art/GroundParts.h"

#include "Sim/Teams.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace SuperStrikers
{

	using Engine::FieldFlags;

	std::string_view GetGroundFolder(int stadium)
	{
		constexpr std::array<std::string_view, StadiumCount> names{ "Crusher", "Docks", "Rooftop", "Foundry", "Colosseum" };
		return names[static_cast<std::size_t>(std::clamp(stadium, 0, StadiumCount - 1))];
	}

	std::string_view GetSizeName(GroundSize size)
	{
		constexpr std::array<std::string_view, 3> names{ "Small", "Medium", "Large" };
		return names[static_cast<std::size_t>(size)];
	}

	bool HasCourt(int stadium) { return static_cast<StadiumId>(stadium) == StadiumId::Rooftop; }

	bool HasBanners(int stadium) { return static_cast<StadiumId>(stadium) == StadiumId::Colosseum; }

	std::vector<std::string> GetFloorWords(int stadium, int home)
	{
		constexpr std::array<std::array<const char*, 2>, StadiumCount> names{ { { "THE", "CRUSHER" }, { "PIER", "NINE" }, { "SKYLINE", "CAGE" }, { "NUMBER", "FIVE" }, { nullptr, nullptr } } };
		std::vector<std::string> words{ "Clubs/" + std::to_string(ClubOf(home)) + "/Word " + std::string(GetGroundFolder(stadium)) };

		for (const char* name : names[static_cast<std::size_t>(stadium)])
		{
			if (name)
			{
				words.push_back("Grounds/" + std::string(GetGroundFolder(stadium)) + "/Word " + name);
			}
		}

		return words;
	}

	std::string GetSheetFile(int stadium, GroundSize size) { return "Models/Grounds/" + std::string(GetGroundFolder(stadium)) + "/" + std::string(GetSizeName(size)) + "/Sheets.glb"; }

	std::string GetGroundPrefab(int stadium, GroundSize size) { return "Assets/Prefabs/Grounds/" + std::string(GetGroundFolder(stadium)) + " " + std::string(GetSizeName(size)) + ".swimprefab"; }

	std::string GetGroundMaterial(int stadium, std::string_view key)
	{
		constexpr std::array<std::string_view, 10> shared{ "Netting", "Goal", "SnowPitch Small", "SnowPitch Medium", "SnowPitch Large", "SnowTops", "GridLed", "GridTube", "Glows", "Flood" };
		const bool same = std::find(shared.begin(), shared.end(), key) != shared.end();
		return "Materials/Grounds/" + std::string(same ? "Shared" : GetGroundFolder(stadium)) + "/" + std::string(key) + ".swimmat";
	}

	std::string GetClubPicture(int team, std::string_view what, bool swapped)
	{
		return "Textures/Clubs/" + std::to_string(ClubOf(team)) + "/" + (IsEvil(team) ? "Evil " : "") + std::string(what) + (swapped ? " Swapped" : "") + (what == "Fans" ? ".png" : ".jpg");
	}

	namespace
	{

		const glm::vec3 Up(0.0f, 1.0f, 0.0f);
		const glm::vec3 Right(1.0f, 0.0f, 0.0f);
		const glm::vec3 Back(0.0f, 0.0f, 1.0f);

		// Turning over the yard behind the terraces, never over the pitch.
		float CraneSwing(float t) { return 0.36f * std::sin(t * 0.11f) + 0.1f; }

		float CraneDrop(float t) { return 6.0f + 2.6f * std::sin(t * 0.23f); }

		// From the crane's pivot to its hook, which lags behind the jib.
		glm::vec3 CraneHook(float reach, float t)
		{
			const float yaw = CraneSwing(t - 0.35f);
			const float trolley = reach * (0.62f + 0.24f * std::sin(t * 0.17f + 1.0f));
			return { std::cos(yaw) * trolley, 0.6f - CraneDrop(t), -std::sin(yaw) * trolley };
		}

		// Round the far side and the ends; it passes behind the camera's back high up.
		float FlightAngle(float t) { return 0.13f * t + 0.8f; }

		glm::vec3 Flight(float radius, float t) { return { std::cos(FlightAngle(t)) * radius, 3.0f * std::sin(t * 0.21f), std::sin(FlightAngle(t)) * radius }; }

		glm::quat Banked(float t) { return glm::angleAxis(-FlightAngle(t), Up) * glm::angleAxis(-0.16f, Right); }

	} // namespace

	GroundPose MovePart(const GroundMover& mover, const GroundPose& rest, const GroundMoment& now)
	{
		GroundPose pose = rest;
		const float t = now.Time;

		switch (mover.Motion)
		{
		case GroundMotion::CraneJib: pose.Turn = glm::angleAxis(CraneSwing(t), Up) * rest.Turn; break;
		case GroundMotion::CraneCable:
			pose.At += CraneHook(mover.Reach, t) + glm::vec3(0.0f, 0.9f, 0.0f);
			pose.Scale.y *= CraneDrop(t) - 0.9f;
			break;
		case GroundMotion::CraneHook:
			pose.At += CraneHook(mover.Reach, t);
			pose.Turn = glm::angleAxis(0.05f * std::sin(t * 0.9f), Back) * glm::angleAxis(t * 0.08f, Up) * rest.Turn;
			break;
		case GroundMotion::Press:
		{
			const float share = glm::fract(t / 9.0f);
			const float down = glm::smoothstep(0.1f, 0.42f, share) * (1.0f - glm::smoothstep(0.62f, 0.95f, share));
			pose.At.y -= mover.Reach * down;
			break;
		}
		case GroundMotion::Container:
			pose.At.z -= mover.Reach * (0.48f + 0.36f * std::sin(t * 0.09f + mover.Phase));
			pose.Turn = glm::angleAxis(0.012f * std::sin(t * 0.8f), Right) * rest.Turn;
			break;
		// It may not stick out: what slides past the end hides in the block and the pit behind.
		case GroundMotion::MoltenSteel: pose.At += glm::vec3(0.19f * std::sin(t * mover.Speed), 0.012f * std::sin(t * 1.3f), 0.0f); break;
		case GroundMotion::Ladle: pose.Turn = glm::angleAxis(0.03f * std::sin(t * 0.35f), Back) * rest.Turn; break;
		case GroundMotion::Melt: pose.At.y += 0.02f * std::sin(t * 2.1f); break;
		case GroundMotion::Hanging: pose.Turn = rest.Turn * glm::angleAxis(0.035f * std::sin(t * 0.7f + mover.Phase), Right); break;
		case GroundMotion::Sweeper:
		{
			const float s = t * (0.55f + 0.5f * now.Excitement) + mover.Phase;
			const glm::vec3 target(std::sin(s * 0.83f) * mover.Reach, 0.0f, -4.0f + std::sin(s * 0.57f + 1.0f) * mover.Reach * 0.7f);
			pose.Turn = glm::quatLookAt(glm::normalize(target - rest.At), Up);
			break;
		}
		case GroundMotion::Helicopter:
		case GroundMotion::Rotor:
			pose.At += Flight(mover.Reach, t);
			pose.Turn = Banked(t) * (mover.Motion == GroundMotion::Rotor ? glm::angleAxis(t * 27.0f, Up) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
			break;
		case GroundMotion::Searchlight:
			pose.At += Flight(mover.Reach, t);
			pose.Turn = glm::quatLookAt(glm::normalize(glm::vec3(now.Ball.x, 0.0f, now.Ball.z) - pose.At), Up); // It follows the ball.
			break;
		// The row of cars repeats every Reach metres.
		case GroundMotion::Traffic: pose.At += rest.Turn * glm::vec3(std::fmod(t * mover.Speed, mover.Reach) - mover.Reach * 0.5f, 0.0f, 0.0f); break;
		case GroundMotion::CornerFlag:
		{
			const float sx = rest.At.x < 0.0f ? -1.0f : 1.0f;
			const float sz = rest.At.z < 0.0f ? -1.0f : 1.0f;
			pose.Turn = glm::angleAxis(0.5f + 0.35f * std::sin(t * 1.7f + sx) + 0.12f * std::sin(t * 6.1f + sz), Up) * glm::angleAxis(0.03f * std::sin(t * 2.3f + sx * sz), Back) * rest.Turn;
			break;
		}
		case GroundMotion::Count: break;
		}

		return pose;
	}

	void RegisterGroundParts(Engine::TypeRegistry& types)
	{
		constexpr const char* Category = "Strikers";
		types.Component<GroundPiece>("Ground Piece", { .Category = Category, .Tooltip = "How a part of the ground makes room for a pitch of another size than the scene's." })
			.Field("X", &GroundPiece::X, { .Tooltip = "-1 past the left end, 1 past the right, 0 between.", .Min = -1, .Max = 1 })
			.Field("Z", &GroundPiece::Z, { .Tooltip = "-1 on the far side, 1 on the camera's, 0 between.", .Min = -1, .Max = 1 })
			.Field("Caged", &GroundPiece::Caged, { .Tooltip = "Only in matches with walls." });
		types.Component<GroundFrame>("Ground Frame", { .Category = Category, .Tooltip = "The pitch that everything under this was built round." })
			.Field("HalfLength", &GroundFrame::HalfLength, { .Tooltip = "Metres.", .Min = 5.0 })
			.Field("HalfWidth", &GroundFrame::HalfWidth, { .Tooltip = "Metres.", .Min = 5.0 });
		types.Component<GroundLamp>("Ground Lamp", { .Category = Category, .Tooltip = "Beside a Light: when it burns." })
			.Field("Flicker", &GroundLamp::Flicker, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Screen", &GroundLamp::Screen, { .Tooltip = "The glow of a screen." })
			.Field("NightOnly", &GroundLamp::NightOnly)
			.Field("Club", &GroundLamp::Club, { .Tooltip = "In a club's colour: 0 home, 1 away; -1: the light's own.", .Min = -1, .Max = 1 })
			.Field("Caged", &GroundLamp::Caged, { .Tooltip = "Only in matches with walls." });
		types.Component<GroundMover>("Ground Mover", { .Category = Category, .Tooltip = "Moves about where it stands." })
			.Field("Motion", &GroundMover::Motion, { .Choices = { "CraneJib", "CraneCable", "CraneHook", "Press", "Container", "MoltenSteel", "Ladle", "Melt", "Hanging", "Sweeper", "Helicopter", "Rotor", "Searchlight", "Traffic", "CornerFlag" } })
			.Field("Phase", &GroundMover::Phase)
			.Field("Reach", &GroundMover::Reach, { .Tooltip = "Metres." })
			.Field("Speed", &GroundMover::Speed);
		types.Component<GroundFume>("Ground Fume", { .Category = Category, .Tooltip = "Smoke, steam, sparks and fire." })
			.Field("Kind", &GroundFume::Kind, { .Choices = { "Sparks", "Shower", "Smoke", "Steam", "Flames", "Embers", "Flare", "Confetti" } })
			.Field("Direction", &GroundFume::Direction)
			.Field("Scale", &GroundFume::Scale, { .Min = 0.01 })
			.Field("Color", &GroundFume::Color, { .Min = 0.0, .Flags = FieldFlags::Color })
			.Field("Every", &GroundFume::Every, { .Tooltip = "Seconds between bursts; 0: all the time.", .Min = 0.0 })
			.Field("Side", &GroundFume::Side, { .Tooltip = "Only while this side celebrates; -1: always.", .Min = -1, .Max = 1 });
		types.Component<GroundRow>("Fan Row", { .Category = Category, .Tooltip = "People side by side, looking along its +Z." })
			.Field("Length", &GroundRow::Length, { .Tooltip = "Metres.", .Min = 0.5 })
			.Field("Fill", &GroundRow::Fill, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Side", &GroundRow::Side, { .Tooltip = "0 home, 1 away, -1 mixed.", .Min = -1, .Max = 1 });
		types.Component<GroundFlag>("Fan Flag", { .Category = Category, .Tooltip = "Somebody who waves a flag." }).Field("Phase", &GroundFlag::Phase);
		types.Component<GroundScreen>("Ground Screen", { .Category = Category, .Tooltip = "Where a screen hangs and how far it reaches." })
			.Field("View", &GroundScreen::View, { .Tooltip = "Which of the three cameras it shows.", .Min = 0, .Max = 2 })
			.Field("Radius", &GroundScreen::Radius, { .Min = 0.1 });
	}

} // namespace SuperStrikers
