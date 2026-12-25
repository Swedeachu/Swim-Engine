#include "Player/PlayerScene.h"

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <cstdint>
#include <iostream>

namespace SwimPlayer
{

	std::optional<std::vector<std::byte>> Game::ReadScene(const std::string& path) const
	{
		if (Files->GetPack())
		{
			return Files->Read(path);
		}

		auto document = Files->ReadScene(path);

		if (!document)
		{
			return std::nullopt;
		}

		// An export leaves out what is switched off (Editor/Core/GameExport.cpp).
		std::vector<std::uint64_t> off;

		for (const Engine::EntityRecord& record : document->GetEntities())
		{
			if (!document->IsEnabled(record.Id))
			{
				off.push_back(record.Id);
			}
		}

		for (const std::uint64_t id : off)
		{
			document->Remove(id);
		}

		return Engine::WriteSceneFile(*document);
	}

	int PlayerScene::Init()
	{
		look.Enter(*this);
		std::string error = "it is missing or damaged";
		auto bytes = game.ReadScene(path);
		game.Content.SetServices(GetRenderServices(), &GetAssetSystem(), &GetJobSystem());

		if (auto* audio = GetAudio())
		{
			audio->SetProjectFiles(game.Content.GetFiles());
		}

		builders = game.Types.MakeBuilders({ *this, &game.Content, true, path }, true);

		if (!builders.empty() && bytes)
		{
			document = Engine::ReadSceneFile(*bytes);
		}

		const auto file = bytes ? Engine::SceneFileCells::Open(std::move(*bytes), &error) : nullptr;

		if (!file)
		{
			std::cerr << "[Player] " << path << " cannot be opened: " << error << '\n';
			return -1;
		}

		UpdateBuilders(0.0);
		spawner = std::make_unique<Engine::SceneSpawner>(*this, game.Types, &game.Content, true);
		streamer = std::make_unique<Engine::SceneStreamer>(file, *spawner, &GetJobSystem());
		auto& loader = GetLoader();

		// Not here: the first scene is made before the engine has the game's commands, and its
		// settings may hand over to a scene that is C++ with one.
		loader.AddCall("Loading",
			[this, settings = file->GetSettings()]
			{
				spawner->ApplySettings(settings);
			});
		loader.AddCall("Loading",
			[this]
			{
				streamer->Finish(focus);
			});

		// Models and pictures are being read by then; the scene starts once they are there.
		loader.AddStep("Loading",
			[this, most = std::size_t{ 1 }]() mutable
			{
				game.Content.Update(*this);
				const std::size_t left = game.Content.GetPendingCount();
				most = std::max(most, left);
				return left == 0 ? 1.0f : 1.0f - static_cast<float>(left) / static_cast<float>(most + 1);
			});
		return 0;
	}

	void PlayerScene::UpdateBuilders(double dt)
	{
		for (const auto& builder : builders)
		{
			if (document)
			{
				builder->Update(*document, 0, dt);
			}
		}
	}

	void PlayerScene::Update(double dt)
	{
		UpdateBuilders(dt);
		Engine::UpdateSceneWorld(*this, dt);
		game.Content.Update(*this);

		if (const Engine::CameraSystem* cameras = GetCameraSystem())
		{
			focus = cameras->GetCamera().GetPosition();
		}

		streamer->Update(focus);

		if (streamer->GetError() != reported)
		{
			reported = streamer->GetError();
			std::cerr << "[Player] A part of " << path << " cannot be read: " << reported << '\n';
		}
	}

	int PlayerScene::Exit()
	{
		for (const auto& builder : builders)
		{
			builder->Leave();
		}

		builders.clear();
		document.reset();
		streamer.reset();
		spawner.reset();
		// Behaviours change the settings back in their Exit; the look goes last.
		GetCommandBuffer().Clear();
		DestroyAllEntities(true);
		look.Leave(*this);
		return 0;
	}

} // namespace SwimPlayer
