#pragma once

#include "Cast/ManCatRig.h"

#include "Engine/Systems/SceneFile/SceneContent.h"

#include <cstdint>
#include <string_view>

namespace Engine
{
	class Scene;
	class SceneDocument;
} // namespace Engine

// What the game shows by name out of its Assets folder: the cast, the props, plain materials. The
// files are made by ManCatBaker (Tools/Bake) or by anybody with a modelling program: the names of
// the nodes and the joints of the cast are what counts. Main thread.
namespace ManCat
{

	// The file of a character: Models/Cast/<name>.glb.
	const char* GetModelName(Look look);

	// A part of a character ("Body", "Fur", "Eyes") or the cape. Null until its file is read.
	const Engine::ModelPiece::Skinned* GetSkin(Engine::Scene& scene, std::string_view model, std::string_view part);

	// A model of the folder Models/Props, by its name. Null until the file is read, and without a renderer.
	const Engine::MeshRendererPart* GetProp(Engine::Scene& scene, std::string_view name);

	// Materials/<name>.swimmat. 0 without a renderer.
	std::uint32_t GetMaterial(Engine::Scene& scene, std::string_view name);

	// --- Loading behind the loading screen ---------------------------------------------------

	// Starts reading everything: the cast, the props, the sky and the models of the city's scene.
	void StartContent(Engine::Scene& scene, const Engine::SceneDocument* city);

	// Man Cat himself and the sky are there: enough for the reel.
	bool AreCharactersThere(Engine::Scene& scene);

	// All of it is there, on the graphics card too.
	bool UpdateContent(Engine::Scene& scene);

	float GetContentProgress(Engine::Scene& scene); // 0..1 of that.

	// StartContent, and waits: for a scene that was entered without a loading screen.
	void FinishContent(Engine::Scene& scene, const Engine::SceneDocument* city);

} // namespace ManCat
