#pragma once

#include "Engine/Systems/UI/UiDocument.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Engine
{

	class SceneSystem;
	class UiRuntime;

	// Covers the screen while a scene loads: an engine overlay (UiRuntime::AddOverlay), so it
	// stays up from one scene to the next. With Go it fades in over the current scene first,
	// switches once nothing else can be seen, and fades out when the new one's SceneLoader is
	// done and its frames have become steady. It also comes up by itself, at once, whenever
	// the active scene still has something to load. It shows the title, what is being done
	// and how far along that is, below two comets on a ring. Until it fades out it has the
	// pointer and the keyboard.
	//
	// The command "load <scene> [title]" calls Go. Call Update once per frame, before
	// SceneSystem::BeginFrame.
	class LoadingScreen
	{

	  public:

		LoadingScreen(UiRuntime& ui, SceneSystem& scenes);

		~LoadingScreen();

		LoadingScreen(const LoadingScreen&) = delete;

		LoadingScreen& operator=(const LoadingScreen&) = delete;

		// To a scene, or the current one from its start. Without a title its name is shown.
		void Go(std::string scene, std::string title = {});

		void Update(double realDelta);

		bool IsUp() const { return state != State::Hidden; }

		// The next time it comes up, a plain fade to black: no ring, title or bar (a scene
		// that shows its own loading screen first asks for this before it moves on).
		static void PlainNext() { plainNext = true; }

		// Scenes that always get the plain fade, coming or going (a game with its own loading
		// screens never shows this one's ring and title).
		static void AddPlainScene(std::string scene) { PlainScenes().push_back(std::move(scene)); }

		// A game's own loading screen, for the scenes it is added for, coming or going: the
		// game draws it (an overlay of its own, below this one), this one shows nothing and
		// only says how much of it there is, every frame until it is gone (0): 1 covers
		// everything while the scenes switch. `scene` is the one being loaded. Owner thread.
		using Cover = std::function<void(UiRuntime& ui, const std::string& scene, float shown)>;

		static void AddCoveredScene(std::string scene, Cover cover);

		// Before the code of the cover goes away. Not while it is up.
		static void RemoveCoveredScene(const std::string& scene);

		// Gone at once, and no scene is switched to any more.
		void Cancel();

		// The next load does not fade in over the scene: a game has hidden it already.
		static void CoverAtOnce() { atOnce = true; }

	  private:

		enum class State
		{
			Hidden,
			Covering,
			Loading,
			Revealing,
		};

		void Begin(State value, const std::string& title);

		// Off what is behind it, or Enter would still press that.
		void TakeFocus();

		void Draw();

		void SetText(Swim::UI::UiNodeId label, const std::string& text, float size, bool bold);

		UiRuntime& ui;
		SceneSystem& scenes;
		std::shared_ptr<Swim::UI::UiDocument> document;
		std::uint32_t overlay = 0;
		Swim::UI::UiNodeId page;
		Swim::UI::UiNodeId content;
		Swim::UI::UiNodeId titleLabel;
		Swim::UI::UiNodeId textLabel;
		Swim::UI::UiNodeId bar;
		Swim::UI::UiNodeId sheen;
		std::vector<Swim::UI::UiNodeId> dots;
		State state = State::Hidden;
		std::string target;
		float shown = 0.0f;	   // 0 .. 1, how much of it there is.
		float time = 0.0f;	   // Since it came up.
		float loading = 0.0f;  // Seconds it has covered everything.
		float settling = 0.0f; // Seconds since the scene was done.
		float progress = 0.0f; // As shown: it never goes back.
		int steady = 0;		   // Frames in a row that took no longer than they should.
		bool plain = false;
		static inline bool plainNext = false;
		static inline bool atOnce = false;

		static std::vector<std::string>& PlainScenes()
		{
			static std::vector<std::string> names;
			return names;
		}

		static bool IsPlainScene(const std::string& scene);

		static std::vector<std::pair<std::string, Cover>>& Covers();

		static const Cover* FindCover(const std::string& scene);

		const Cover* cover = nullptr; // Drawn instead of this one's own page.
		std::string covering;		  // What is being loaded, for the cover.

	};

} // namespace Engine
