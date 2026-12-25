#pragma once

#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

namespace Engine
{

	class Scene;
	class UiRuntime;

	// A game's own loading screen, over the scene that is loading or a scene that plays behind it: a
	// bar and tips that change. This is what all of them have in common: when there is one, how
	// much of it is seen, a new one when the interface it was made with is gone (another renderer),
	// and time that does not leap in the long frame of a switch. The game draws it.
	//
	// The engine's LoadingScreen says how much of it there is while scenes switch (Cover, see
	// LoadingScreen::AddCoveredScene); a scene can hold it up in between (Hold, Update). Keep it for the
	// whole program and never destroy it: at the end the interface goes first.
	class LoadingCard
	{

	  public:

		virtual ~LoadingCard() = default;

		// Whether there is one on the screen, of any game's kind.
		static bool IsAnyUp() { return up > 0; }

		// LoadingScreen::Cover for the game's scenes: 0 not there, 1 all of it.
		void Cover(UiRuntime& ui, const std::string& scene, float shown);

		// Up (true) until let go of, whatever the engine says.
		void Hold(UiRuntime& ui, bool held, const std::string& scene);

		// Once a frame while held. The bar follows `progress` softly; `opacity` is the whole card's.
		void Update(Scene& scene, float dt, float progress, float opacity = 1.0f);

	  protected:

		// barRate: how fast the bar follows, per second.
		LoadingCard(int tipCount, float tipSeconds, float barRate) : tipCount(tipCount), tipSeconds(tipSeconds), barRate(barRate) {}

		// What a card is made for: another answer makes another card.
		virtual std::string GetKey(const std::string& scene) { return {}; }

		// Everything under GetRoot, a page as large as the screen.
		virtual void Build(UiRuntime& ui, const std::string& scene) = 0;

		// For Build, when the tips come from a file.
		void SetTipCount(int count) { tipCount = count; }

		// Not called without tips.
		virtual void ShowTip(UiRuntime& ui, int tip) = 0;

		// Every frame it is there: GetBar, GetTime. `opacity`: what the page has.
		virtual void Animate(UiRuntime& ui, float dt, float opacity) = 0;

		// The interface it was made with is gone, and all that belonged to it.
		virtual void Forget() {}

		// It went down. The next one starts afresh.
		virtual void Removed() {}

		// In Build: shows this prefab on the page. Its movements run by themselves.
		UiView& UsePrefab(UiRuntime& ui, std::string path);

		// The one that is shown; null when there is no card or it has none.
		UiView* GetView() const { return view.get(); }

		bool HasDocument() const { return document != nullptr; }

		Swim::UI::UiDocument& GetDocument() const { return *document; }

		Swim::UI::UiNodeId GetRoot() const { return root; }

		float GetBar() const { return bar; } // 0 to 1.

		float GetTime() const { return time; } // Seconds it has been up.

		void SetOpacity(Swim::UI::UiNodeId node, float opacity);

		// Before anything else: it may have been made with an interface that is gone.
		void Check(const UiRuntime& ui);

	  private:

		int RandomTip();

		void Drop(UiRuntime& ui);

		void Ensure(UiRuntime& ui, const std::string& scene);

		void Step(UiRuntime& ui);

		static inline int up = 0;

		int tipCount;
		const float tipSeconds;
		const float barRate;
		std::shared_ptr<Swim::UI::UiDocument> document;
		std::unique_ptr<UiView> view;
		std::uint32_t overlay = 0;
		std::uint64_t serial = 0;
		std::string key;
		Swim::UI::UiNodeId root{};
		int tip = 0;
		float tipTime = 0.0f;
		float time = 0.0f;
		float bar = 0.0f;
		float shown = 0.0f; // The engine's cover.
		float heldOpacity = 1.0f;
		bool held = false;
		std::chrono::steady_clock::time_point last;

	};

} // namespace Engine
