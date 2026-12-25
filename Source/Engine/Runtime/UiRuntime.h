#pragma once

#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Text/GlyphAtlas.h"
#include "Engine/Systems/UI/UiCanvas.h"
#include "Engine/Systems/UI/UiCanvasRouter.h"
#include "Engine/Systems/UI/UiTheme.h"
#include "Engine/Systems/UiInput/UiInputBridge.h"

#include <entt/entt.hpp>

#include <filesystem>
#include <memory>
#include <span>
#include <map>
#include <unordered_map>
#include <vector>

namespace Swim::Input
{

	class InputSystem;

}

namespace Swim::Text
{

	class FontCollection;

}

namespace Engine
{

	class Scene;
	class UiLibrary;

	// The runtime side of retained UI (Phase 23): the fonts (Assets/Fonts), the theme
	// every document shares, one glyph atlas, the canvas router and the input bridge.
	// Each frame it mirrors the active scene's UiCanvas components into router canvases
	// (screen overlays, world panels, billboards placed by their Transforms), lays their
	// documents out, routes this frame's input to them (reporting whether the UI took the
	// pointer or keyboard so gameplay and the fly camera can stand back), advances their
	// animations and builds the frame renderer's UI draw list. Owner thread only.
	class UiRuntime
	{

	  public:

		// Loads DejaVuSans(-Bold/Mono).ttf from <assetRoot>/Fonts; throws
		// std::runtime_error when the regular face is missing.
		explicit UiRuntime(const std::filesystem::path& assetRoot);

		~UiRuntime();

		// Another one for every UiRuntime there has been. The renderer and all it held are made anew
		// with it (a lost device, one rebuilt for an upscaler): what outlives a scene and keeps
		// overlays, meshes or textures compares this and starts over.
		std::uint64_t GetSerial() const { return serial; }

		const std::shared_ptr<const Swim::Text::FontCollection>& GetFonts() const { return fonts; }

		const std::shared_ptr<const Swim::Text::FontCollection>& GetBoldFonts() const { return boldFonts; }

		const std::shared_ptr<const Swim::Text::FontCollection>& GetMonoFonts() const { return monoFonts; }

		const std::shared_ptr<const Swim::UI::UiTheme>& GetTheme() const { return theme; }

		// The open project's interfaces, fonts and pictures. Null in a program without them (tests).
		UiLibrary* GetLibrary() const { return library; }

		void SetLibrary(UiLibrary* value) { library = value; }

		Swim::UI::UiCanvasRouter& GetRouter() { return router; }

		Swim::Text::GlyphAtlas& GetAtlas() { return atlas; }

		// A new document using the shared theme.
		std::shared_ptr<Swim::UI::UiDocument> CreateDocument() const;

		struct ViewDesc
		{
			Swim::UI::UiCameraView Camera; // Viewport size included.
			float DpiScale = 1.0f;
		};

		// 1. Mirror the scene's canvases and lay them out (null scene: remove every canvas).
		void Sync(Scene* scene, const ViewDesc& view);

		// 2. Route one accepted input frame (after InputSystem::AdvanceFrame).
		const Swim::UI::UiInputFrame& ApplyInput(const Swim::Input::InputSystem* input, float deltaSeconds);

		// 3. After the scene updated: re-layout changed documents, animate, and build the
		//    draw list (world canvases first, then screen overlays by order).
		std::span<const UiDrawItem> Finish(float deltaSeconds);

		const Swim::UI::UiInputFrame& GetInputFrame() const { return inputFrame; }

		// The UI owns the pointer or keyboard this frame.
		bool IsCapturingInput() const { return inputFrame.PointerOverUi || inputFrame.KeyboardCaptured; }

		std::uint32_t GetCanvasCount() const { return static_cast<std::uint32_t>(canvases.size()); }

		// Engine-owned overlays (the runtime console, debug tools): full-viewport screen
		// canvases that are not part of any scene, persist across scene switches and draw
		// above the scene's screen canvases (then by order). Hidden overlays neither draw nor
		// take input. referenceHeight and referenceWidth: as UiCanvas has them.
		std::uint32_t AddOverlay(std::shared_ptr<Swim::UI::UiDocument> document, std::int32_t order, float referenceHeight = 0.0f,
			float referenceWidth = 0.0f);

		void SetOverlayVisible(std::uint32_t overlay, bool visible);

		// How much shows of the scene's own screen canvases (not the overlays): a loading screen
		// that can be seen through takes them away with it. It holds until set again.
		void SetSceneOpacity(float opacity) { sceneOpacity = opacity; }

		void RemoveOverlay(std::uint32_t overlay);

		// Finished quads drawn above everything else each frame, for tools that paint their own
		// interface instead of keeping a document. They are read when the frame renders: keep them
		// unchanged until then. Text input is on while `wantsText`.
		void SetPaintLayer(std::span<const Swim::UI::UiPaintQuad> quads, float dpiScale, bool wantsText)
		{
			paintLayer = quads;
			paintLayerScale = dpiScale;
			paintLayerWantsText = wantsText;
		}

		// The part of the window (pixels) the scene's own screen canvases and the overlays fill,
		// for a game shown inside a tool's window. Empty size: all of it.
		void SetSceneArea(Swim::UI::UiPoint offset, Swim::UI::UiPoint size)
		{
			sceneAreaOffset = offset;
			sceneAreaSize = size;
		}

		// The game has only a part of the window: what works on the whole picture must keep to it,
		// or it takes the tool's interface with it.
		bool HasSceneArea() const { return sceneAreaSize.X > 0.0f && sceneAreaSize.Y > 0.0f; }

		Swim::UI::UiPoint GetSceneAreaOffset() const { return sceneAreaOffset; }

		Swim::UI::UiPoint GetSceneAreaSize() const { return sceneAreaSize; }

	  private:

		struct CanvasState
		{
			Swim::UI::UiCanvasHandle Handle;
			std::shared_ptr<Swim::UI::UiDocument> Document;
			Swim::UI::UiCanvasMode Mode = Swim::UI::UiCanvasMode::Screen;
			Swim::UI::UiPoint LayoutSize;
			float DpiScale = 1.0f;
			float ReferenceHeight = 0.0f; // Overlays; UiCanvas has its own.
			float ReferenceWidth = 0.0f;
			Swim::UI::UiPoint Offset;
			Swim::UI::UiMatrix3x4 CanvasToWorld = Swim::UI::UiIdentity3x4;
			Swim::UI::UiWorldPlacement Placement;
			bool DepthTest = true;
			std::int32_t Order = 0;
			std::uint64_t Sequence = 0;
			bool Culled = false; // No valid placement this frame (billboard anchor behind the camera).
		};

		void RemoveAll();

		void SyncOverlays();

		// Restarts the caret blink (solid) when the keyboard owner changed or typed.
		void UpdateCaretBlink(float deltaSeconds);

		struct OverlayState
		{
			CanvasState Canvas;
			bool Visible = false;
			bool Routed = false;
		};

		std::map<std::uint32_t, OverlayState> overlays;
		std::uint32_t nextOverlay = 1;
		std::shared_ptr<const Swim::Text::FontCollection> fonts;
		std::shared_ptr<const Swim::Text::FontCollection> boldFonts;
		std::shared_ptr<const Swim::Text::FontCollection> monoFonts;
		std::shared_ptr<const Swim::UI::UiTheme> theme;
		Swim::Text::GlyphAtlas atlas;
		Swim::UI::UiCanvasRouter router;
		Swim::UI::UiInputBridge bridge;
		Swim::UI::UiInputFrame inputFrame;
		double caretSeconds = 0.0;
		bool caretVisible = true;
		Swim::UI::UiCanvasHandle caretCanvas;
		std::uint64_t caretFocusRevision = 0;
		Scene* scene = nullptr;
		UiLibrary* library = nullptr;
		ViewDesc view;
		std::unordered_map<entt::entity, CanvasState> canvases;
		float sceneOpacity = 1.0f;
		std::span<const Swim::UI::UiPaintQuad> paintLayer;
		float paintLayerScale = 1.0f;
		bool paintLayerWantsText = false;
		Swim::UI::UiPoint sceneAreaOffset;
		Swim::UI::UiPoint sceneAreaSize;
		static inline std::uint64_t made = 0;
		std::uint64_t serial = ++made;
		std::uint64_t sequence = 0;
		std::vector<UiDrawItem> drawList;
		// Per-frame scratch lists, reused (cleared, never shrunk).
		std::vector<std::shared_ptr<Swim::UI::UiDocument>> dispatchScratch;
		std::vector<const CanvasState*> orderedScratch;
		std::vector<CanvasState*> overlayScratch;

	};

} // namespace Engine
