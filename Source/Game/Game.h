#pragma once

namespace Engine
{

	class SceneSystem;

}

namespace Game
{

	// Registers the demo scenes and behaviour types and makes the main menu the
	// startup scene (unless --scene chose another).
	void Register(Engine::SceneSystem& scenes);

} // namespace Game
