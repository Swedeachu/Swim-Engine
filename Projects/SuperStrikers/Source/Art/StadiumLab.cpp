#include "Art/StadiumLab.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Art/Crowd.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>

namespace SuperStrikers
{

	namespace
	{

		std::vector<std::string> Split(const std::string& text, char at)
		{
			std::vector<std::string> out;
			std::istringstream in(text);

			for (std::string part; std::getline(in, part, at);)
			{
				out.push_back(part);
			}

			return out;
		}

	} // namespace

	void StadiumLab::Read()
	{
		std::map<std::string, std::string> words;

		if (const char* text = std::getenv("STRIKERS_LAB"))
		{
			std::istringstream in(text);

			for (std::string word; in >> word;)
			{
				if (const auto at = word.find('='); at != std::string::npos)
				{
					words[word.substr(0, at)] = word.substr(at + 1);
				}
			}
		}

		const auto number = [&](const char* name, float otherwise) { return words.contains(name) ? static_cast<float>(std::atof(words[name].c_str())) : otherwise; };
		stadium = static_cast<int>(number("stadium", 0));
		home = static_cast<int>(number("home", 0));
		away = static_cast<int>(number("away", 2));
		rules = MatchRules{};
		rules.TeamSize = static_cast<int>(number("size", 5));
		rules.PitchSize = static_cast<int>(number("pitch", 100));
		rules.Walls = number("walls", rules.TeamSize < 11 ? 1.0f : 0.0f) > 0.5f;
		pitch = MakePitch(rules);
		weather = Weather{};
		weather.Rain = number("rain", 0.0f);
		weather.Snow = number("snow", 0.0f);
		weather.Fog = number("fog", 0.0f);
		weather.Clouds = number("clouds", 0.4f);
		weather.Storm = number("storm", 0.0f);
		weather.Wind = number("wind", 2.0f);
		excite = number("excite", 0.35f);
		cheer = static_cast<int>(number("cheer", -1));
		settle = static_cast<int>(number("settle", 70));
		quit = number("quit", 0.0f) > 0.5f;
		folder = words.contains("folder") ? words["folder"] : "";
		hide = words.contains("hide") ? words["hide"] : "";
		clock = words.contains("clock") ? words["clock"] : "";
		tag = words.contains("tag") ? words["tag"] : "s" + std::to_string(stadium);
		std::vector<float> hours;

		for (const std::string& hour : Split(words.contains("hour") ? words["hour"] : "20.5", ','))
		{
			hours.push_back(static_cast<float>(std::atof(hour.c_str())));
		}

		weather.Hour = hours.front();
		shots.clear();
		AddShots(words.contains("view") ? words["view"] : "broadcast", hours);
	}

	void StadiumLab::AddShots(const std::string& views, const std::vector<float>& hours)
	{
		const float x = pitch.HalfLength;
		const float z = pitch.HalfWidth;

		for (const float hour : hours)
		{
			for (const std::string& view : Split(views == "all" ? "broadcast,wide,corner,end,close,fans,near,low" : views, ','))
			{
				Shot shot;
				shot.Name = view + "_" + std::to_string(static_cast<int>(hour));
				shot.Hour = hour;

				if (view == "broadcast")
				{
					shot.Eye = { 0, 14.0f, z + 21.0f };
					shot.Target = { 0, 0, -1.5f };
					shot.Fov = 42.0f;
				}
				else if (view == "wide")
				{
					shot.Eye = { -x * 0.35f, 20.0f, z + 40.0f };
					shot.Target = { x * 0.1f, 4.0f, -z };
					shot.Fov = 52.0f;
				}
				else if (view == "corner")
				{
					shot.Eye = { -x - 4.0f, 11.0f, z + 8.0f };
					shot.Target = { x * 0.35f, 2.5f, -z * 0.8f };
					shot.Fov = 60.0f;
				}
				else if (view == "end")
				{
					shot.Eye = { -x + 1.0f, 5.0f, 0.5f };
					shot.Target = { x, 3.0f, 0.0f };
					shot.Fov = 62.0f;
				}
				else if (view == "close")
				{
					shot.Eye = { 3.5f, 1.7f, 5.0f };
					shot.Target = { x * 0.8f, 1.4f, -z * 0.55f };
					shot.Fov = 55.0f;
				}
				else if (view == "fans")
				{
					shot.Eye = { x * 0.3f, 2.4f, -z + 1.5f };
					shot.Target = { x * 0.45f, 3.0f, -z - 9.0f };
					shot.Fov = 48.0f;
				}
				else if (view == "near")
				{
					shot.Eye = { x * 0.4f, 4.2f, -z * 0.6f };
					shot.Target = { -x * 0.1f, 3.0f, z + 20.0f };
					shot.Fov = 65.0f;
				}
				else if (view == "low")
				{
					shot.Eye = { -2.5f, 0.6f, z - 2.5f };
					shot.Target = { 2.0f, 2.6f, -z };
					shot.Fov = 62.0f;
				}
				else
				{
					const auto parts = Split(view, ':');
					const auto at = [&](std::size_t k, float otherwise) { return parts.size() > k ? static_cast<float>(std::atof(parts[k].c_str())) : otherwise; };
					shot.Name = "at" + std::to_string(shots.size());
					shot.Eye = { at(1, 0), at(2, 10), at(3, 30) };
					shot.Target = { at(4, 0), at(5, 0), at(6, 0) };
					shot.Fov = at(7, 45);
				}

				shots.push_back(shot);
			}
		}
	}

	int StadiumLab::Init()
	{
		look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this);
		Read();
		ground.Start(*this, stadium, pitch, home, away);
		sky.Apply(*this, stadium, pitch, weather);
		nets.Spawn(*this, pitch);
		standing = false;
		shown = 0;
		settled = 0;
		time = 0.0f;
		return 0;
	}

	void StadiumLab::Update(double delta)
	{
		const Engine::GameGraphics::FrameScope graphics(*this);
		const float dt = static_cast<float>(delta);
		auto* render = GetRenderServices();
		auto* cameras = GetCameraSystem();

		if (!render || !cameras || shots.empty())
		{
			return;
		}

		const Shot& shot = shots[std::min(shown, shots.size() - 1)];
		cameras->GetCamera().SetFieldOfView(shot.Fov);
		cameras->GetCamera().LookAt(shot.Eye, shot.Target);
		weather.Hour = shot.Hour;
		sky.Set(*this, weather);
		sky.Update(*this, dt, shot.Eye, shot.Target);

		if (!standing)
		{
			standing = ground.Load(*this, 0.02);

			if (!standing)
			{
				return;
			}

			// Somebody on the pitch, to see how they read against it.
			const Engine::ModelKit* fans = GetContent()->GetKit("Models/Crowd/Fans.glb");

			for (int k = 0; k < 6; ++k)
			{
				const Engine::ModelPiece* piece = fans ? fans->Find(Grounds::FanMeshName(k % 5, k % 2, k % 2 ? Grounds::FanPose::Fist : Grounds::FanPose::Idle, 2)) : nullptr;

				if (!piece)
				{
					continue;
				}

				const entt::entity e = CreateEntity("Extra");
				AddComponent<Engine::Transform>(e, Engine::Transform({ (static_cast<float>(k % 3) - 1.0f) * pitch.HalfLength * 0.5f + 1.5f, 0.0f, (k < 3 ? -0.3f : 0.35f) * pitch.HalfWidth }, glm::vec3(1.0f), glm::angleAxis(static_cast<float>(k) * 1.3f, glm::vec3(0, 1, 0))));
				Engine::MeshRenderer renderer;
				renderer.Parts = piece->Parts;
				AddComponent<Engine::MeshRenderer>(e, std::move(renderer));
			}

			for (const entt::entity e : GetRegistry().view<Engine::MeshRenderer>())
			{
				const auto& renderer = GetRegistry().get<Engine::MeshRenderer>(e);
				const auto* material = hide.empty() || renderer.Parts.empty() ? nullptr : render->Materials->Find(renderer.Parts.front().MaterialSet);

				if (material && material->Name.find(hide) != std::string::npos)
				{
					GetRegistry().patch<Engine::MeshRenderer>(e, [](Engine::MeshRenderer& r) { r.Parts.clear(); });
				}
			}

			cameras->RequestCameraCut();
		}

		time += dt;
		snapshot.Ball.Position = { pitch.HalfLength * 0.6f * std::sin(time * 0.5f), 0.11f, pitch.HalfWidth * 0.5f * std::sin(time * 0.8f) };
		const auto before = std::chrono::steady_clock::now();
		ground.Update(*this, snapshot, dt, excite, cheer);
		const float took = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - before).count();

		// "clock=<file>": what the ground's update costs, the mean of every three hundred frames.
		if (!clock.empty())
		{
			clocked += took;
			slowest = std::max(slowest, took);

			if (++ticks == 300)
			{
				std::ofstream(clock, std::ios::app) << clocked / 300.0f << " ms, slowest " << slowest << "\n";
				ticks = 0;
				clocked = 0.0f;
				slowest = 0.0f;
			}
		}

		nets.Update(*this, snapshot, dt, false);

		if (folder.empty() || shown >= shots.size())
		{
			return;
		}

		if (settled == 0)
		{
			cameras->RequestCameraCut();
		}

		++settled;

		if (settled == settle)
		{
			DispatchCommand("capture " + folder + "/" + tag + "_" + shot.Name + ".ppm");
		}
		else if (settled > settle + 2)
		{
			settled = 0;

			if (++shown >= shots.size() && quit)
			{
				DispatchCommand("quit");
			}
		}
	}

	int StadiumLab::Exit()
	{
		nets.Destroy(*this);
		sky.Remove(*this);
		ground.Destroy(*this);
		look.Leave(*this);
		return 0;
	}

} // namespace SuperStrikers
