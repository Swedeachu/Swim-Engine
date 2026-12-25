#pragma once

#include "Editor/App/Editor.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

namespace SwimEditor
{

	// The one scene of the editor's engine. What is in it comes from the open scene file: the
	// editor fills it each time it is entered.
	class EditorScene : public Engine::Scene
	{

	  public:

		EditorScene(const std::string& name, Editor& editor) : Scene(name), editor(editor) {}

		int Init() override
		{
			editor.EnterScene(*this);
			return 0;
		}

		void Update(double dt) override { Engine::UpdateSceneWorld(*this, dt); }

		int Exit() override
		{
			editor.LeaveScene();
			return 0;
		}

	  private:

		Editor& editor;

	};

} // namespace SwimEditor
