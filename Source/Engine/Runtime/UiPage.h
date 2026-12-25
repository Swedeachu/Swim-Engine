#pragma once

#include "Engine/Runtime/UiView.h"

#include <entt/entt.hpp>

#include <memory>
#include <string>

namespace Engine
{

	class Scene;

	// A UI prefab on a canvas of its own, for as long as this lives (not longer than the scene):
	//
	//   UiPage hud(scene, "Assets/Ui/Hud.swimprefab");
	//   hud->SetText("Lap", "2 / 3");
	//   hud.Update(dt);  // Every frame.
	//
	// Without a renderer it is there all the same and shows nothing.
	class UiPage
	{

	  public:

		// `order`: beside the prefab's own; higher ones on top.
		UiPage(Scene& scene, std::string path, int order = 0);

		~UiPage();

		UiPage(const UiPage&) = delete;

		UiPage& operator=(const UiPage&) = delete;

		UiView& GetView() { return *view; }

		UiView* operator->() { return view.get(); }

		// The prefab was read.
		bool IsThere() const { return there; }

		void SetVisible(bool value);

		// Takes the pointer, keys and controller, if the prefab does.
		void SetInteractive(bool value);

		// For what the prefab cannot say, such as where the focus starts.
		const std::shared_ptr<Swim::UI::UiDocument>& GetDocument() const { return document; }

		void Update(float seconds);

	  private:

		void Place();

		Scene& scene;
		entt::entity entity = entt::null;
		std::shared_ptr<Swim::UI::UiDocument> document;
		std::unique_ptr<UiLibrary> none; // Without a renderer.
		std::unique_ptr<UiView> view;
		int order = 0;
		bool visible = true;
		bool interactive = true;
		bool there = false;

	};

} // namespace Engine
