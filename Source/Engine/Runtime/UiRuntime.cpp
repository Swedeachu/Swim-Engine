#include "Engine/Runtime/UiRuntime.h"

#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Platform/WindowSystem.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Text/FontCollection.h"
#include "Engine/Systems/Text/FontFace.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace Engine
{

	namespace
	{

		std::shared_ptr<const Swim::Text::FontFace> LoadFace(const std::filesystem::path& path)
		{
			std::ifstream stream(path, std::ios::binary);

			if (!stream)
			{
				return nullptr;
			}

			std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
			return std::make_shared<Swim::Text::FontFace>(std::as_bytes(std::span(bytes)));
		}

		// A darker, higher-contrast take on the default palette for 3D overlays.
		std::shared_ptr<Swim::UI::UiTheme> MakeTheme(std::shared_ptr<const Swim::Text::FontCollection> fonts)
		{
			auto theme = std::make_shared<Swim::UI::UiTheme>();
			theme->Fonts = std::move(fonts);
			theme->Metrics.TransitionSeconds = 0.08f;
			return theme;
		}

		float CanvasScale(const Swim::UI::UiPoint& size, float referenceHeight, float referenceWidth, float display)
		{
			if (referenceHeight <= 0.0f)
			{
				return display;
			}

			const float fit = referenceWidth > 0.0f ? std::min(size.Y / referenceHeight, size.X / referenceWidth) : size.Y / referenceHeight;
			return std::max(fit, 0.25f);
		}

	} // namespace

	UiRuntime::UiRuntime(const std::filesystem::path& resourceRoot)
	{
		const auto directory = resourceRoot / "Fonts";
		auto regular = LoadFace(directory / "DejaVuSans.ttf");

		if (!regular)
		{
			throw std::runtime_error("UiRuntime: missing font " + (directory / "DejaVuSans.ttf").string());
		}

		auto bold = LoadFace(directory / "DejaVuSans-Bold.ttf");
		auto mono = LoadFace(directory / "DejaVuSansMono.ttf");
		fonts = Swim::Text::FontCollection::Single(regular);
		boldFonts = bold
			? std::make_shared<const Swim::Text::FontCollection>(std::vector<std::shared_ptr<const Swim::Text::FontFace>>{ bold, regular })
			: fonts;
		monoFonts = mono
			? std::make_shared<const Swim::Text::FontCollection>(std::vector<std::shared_ptr<const Swim::Text::FontFace>>{ mono, regular })
			: fonts;
		theme = MakeTheme(fonts);
	}

	UiRuntime::~UiRuntime()
	{
		RemoveAll();

		for (auto& [id, overlay] : overlays)
		{
			(void)id;

			if (overlay.Routed)
			{
				router.Remove(overlay.Canvas.Handle);
			}
		}

		overlays.clear();
	}

	std::shared_ptr<Swim::UI::UiDocument> UiRuntime::CreateDocument() const
	{
		auto document = std::make_shared<Swim::UI::UiDocument>();
		document->SetTheme(theme);
		document->SetClipboard({ &Swim::Platform::WindowSystem::GetClipboardText, &Swim::Platform::WindowSystem::SetClipboardText });
		return document;
	}

	void UiRuntime::RemoveAll()
	{
		for (auto& [entity, state] : canvases)
		{
			(void)entity;
			router.Remove(state.Handle);
		}

		canvases.clear();
	}

	void UiRuntime::Sync(Scene* sceneValue, const ViewDesc& viewValue)
	{
		namespace UI = Swim::UI;

		if (sceneValue != scene)
		{
			RemoveAll();
			scene = sceneValue;
		}

		view = viewValue;
		router.SetCamera(view.Camera);

		if (!scene)
		{
			SyncOverlays();
			return;
		}

		auto& registry = scene->GetRegistry();
		// Drop canvases whose entity, component or document went away (or were hidden).
		for (auto it = canvases.begin(); it != canvases.end();)
		{
			const auto* component = registry.valid(it->first) ? registry.try_get<UiCanvas>(it->first) : nullptr;
			const bool keep =
				component && component->Visible && component->Document == it->second.Document && component->Mode == it->second.Mode;

			if (keep)
			{
				++it;
				continue;
			}

			router.Remove(it->second.Handle);
			it = canvases.erase(it);
		}

		const bool area = HasSceneArea();
		const UI::UiPoint areaOffset = area ? sceneAreaOffset : UI::UiPoint{};
		const float viewportWidth = std::max(area ? sceneAreaSize.X : view.Camera.ViewportWidth, 1.0f);
		const float viewportHeight = std::max(area ? sceneAreaSize.Y : view.Camera.ViewportHeight, 1.0f);
		auto canvasView = registry.view<UiCanvas>();

		for (const entt::entity entity : canvasView)
		{
			const auto& component = canvasView.get<UiCanvas>(entity);

			if (!component.Visible || !component.Document)
			{
				continue;
			}

			const bool world = component.Mode == UI::UiCanvasMode::WorldPanel || component.Mode == UI::UiCanvasMode::Billboard;

			if (!world && component.Mode != UI::UiCanvasMode::Screen)
			{
				continue; // Render surfaces are not mirrored by the runtime (yet).
			}

			auto found = canvases.find(entity);

			if (found == canvases.end())
			{
				UI::UiCanvasDesc desc;
				desc.Document = component.Document.get();
				desc.Mode = component.Mode;
				desc.Interactive = component.Interactive;
				desc.BlocksPointer = component.BlocksPointer;
				desc.Order = component.Order;
				CanvasState state;
				state.Handle = router.Add(desc);
				state.Document = component.Document;
				state.Mode = component.Mode;
				state.Sequence = ++sequence;
				found = canvases.emplace(entity, std::move(state)).first;
			}

			auto& state = found->second;
			state.Culled = false;
			state.Order = component.Order;
			state.DepthTest = component.DepthTest;

			if (!world)
			{
				const UI::UiPoint size{ component.Size.X > 0.0f ? component.Size.X : viewportWidth - component.Offset.X,
					component.Size.Y > 0.0f ? component.Size.Y : viewportHeight - component.Offset.Y };
				state.LayoutSize = { std::max(size.X, 1.0f), std::max(size.Y, 1.0f) };
				state.DpiScale = CanvasScale(state.LayoutSize, component.ReferenceHeight, component.ReferenceWidth, view.DpiScale);
				state.Offset = { component.Offset.X + areaOffset.X, component.Offset.Y + areaOffset.Y };
				router.SetScreenPlacement(state.Handle, state.Offset, area || component.Size.X > 0.0f ? state.LayoutSize : UI::UiPoint{});
			}
			else
			{
				state.LayoutSize = { std::max(component.Size.X, 1.0f), std::max(component.Size.Y, 1.0f) };
				state.DpiScale = 1.0f;
				UI::UiWorldPlacement placement;

				if (const auto* transform = registry.try_get<Transform>(entity))
				{
					const glm::mat4& m = transform->GetWorldMatrix(registry);
					// Row-major 3x4 of the column-major world matrix.
					for (int r = 0; r < 3; ++r)
					{
						for (int c = 0; c < 4; ++c)
						{
							placement.Transform[static_cast<std::size_t>(r * 4 + c)] = m[c][r];
						}
					}
				}

				placement.Pivot = component.Pivot;
				placement.UnitsPerPixel = component.UnitsPerPixel > 0.0f ? component.UnitsPerPixel : 0.0025f;
				placement.Billboard = component.Billboard;
				placement.ConstantScreenSize = component.ConstantScreenSize;
				placement.ScreenPixelsPerCanvasPixel = component.ScreenPixelsPerCanvasPixel;
				placement.FadeStart = component.FadeStart;
				placement.FadeEnd = component.FadeEnd;
				state.Placement = placement;

				try
				{
					state.CanvasToWorld = UI::CanvasToWorld(component.Mode, placement, state.LayoutSize, &view.Camera);
					router.SetWorldPlacement(state.Handle, state.CanvasToWorld, state.LayoutSize, true);
				}
				catch (const std::invalid_argument&)
				{
					// A constant-screen-size billboard whose anchor is behind the camera (or a
					// degenerate projection) has no placement this frame: skip it.
					state.Culled = true;
				}
			}

			router.SetInteractive(state.Handle, component.Interactive && !state.Culled);
			state.Document->Layout(state.LayoutSize, state.DpiScale);
		}

		SyncOverlays();
	}

	std::uint32_t UiRuntime::AddOverlay(std::shared_ptr<Swim::UI::UiDocument> document, std::int32_t order, float referenceHeight,
		float referenceWidth)
	{
		OverlayState overlay;
		overlay.Canvas.Document = std::move(document);
		overlay.Canvas.Mode = Swim::UI::UiCanvasMode::Screen;
		overlay.Canvas.Order = order;
		overlay.Canvas.ReferenceHeight = referenceHeight;
		overlay.Canvas.ReferenceWidth = referenceWidth;
		const std::uint32_t id = nextOverlay++;
		overlays.emplace(id, std::move(overlay));
		return id;
	}

	void UiRuntime::SetOverlayVisible(std::uint32_t overlay, bool visible)
	{
		if (const auto found = overlays.find(overlay); found != overlays.end())
		{
			found->second.Visible = visible;
			SyncOverlays();
		}
	}

	void UiRuntime::RemoveOverlay(std::uint32_t overlay)
	{
		const auto found = overlays.find(overlay);

		if (found == overlays.end())
		{
			return;
		}

		if (found->second.Routed)
		{
			router.Remove(found->second.Canvas.Handle);
		}

		overlays.erase(found);
	}

	void UiRuntime::SyncOverlays()
	{
		namespace UI = Swim::UI;
		const bool area = HasSceneArea();
		const float viewportWidth = std::max(area ? sceneAreaSize.X : view.Camera.ViewportWidth, 1.0f);
		const float viewportHeight = std::max(area ? sceneAreaSize.Y : view.Camera.ViewportHeight, 1.0f);

		for (auto& [id, overlay] : overlays)
		{
			(void)id;
			auto& state = overlay.Canvas;

			if (!overlay.Visible || !state.Document)
			{
				if (overlay.Routed)
				{
					router.Remove(state.Handle);
					overlay.Routed = false;
				}

				continue;
			}

			if (!overlay.Routed)
			{
				UI::UiCanvasDesc desc;
				desc.Document = state.Document.get();
				desc.Mode = UI::UiCanvasMode::Screen;
				desc.Interactive = true;
				desc.BlocksPointer = false;			// Only its visible nodes (HitTest) take the pointer.
				desc.Order = state.Order + 1000000; // Above every scene canvas.
				state.Handle = router.Add(desc);
				state.Sequence = ++sequence;
				overlay.Routed = true;
			}

			state.LayoutSize = { viewportWidth, viewportHeight };
			state.DpiScale = CanvasScale(state.LayoutSize, state.ReferenceHeight, state.ReferenceWidth, view.DpiScale);
			state.Offset = area ? sceneAreaOffset : UI::UiPoint{};
			router.SetScreenPlacement(state.Handle, state.Offset, area ? state.LayoutSize : UI::UiPoint{});
			router.SetInteractive(state.Handle, true);
			state.Document->Layout(state.LayoutSize, state.DpiScale);
		}
	}

	const Swim::UI::UiInputFrame& UiRuntime::ApplyInput(const Swim::Input::InputSystem* input, float deltaSeconds)
	{
		namespace UI = Swim::UI;
		inputFrame = {};
		const bool overlayShown = std::any_of(overlays.begin(), overlays.end(),
			[](const auto& entry)
			{
				return entry.second.Routed;
			});

		router.AdoptDocumentFocus();

		if (input && (!canvases.empty() || overlayShown))
		{
			inputFrame = bridge.Apply(*input, router, &view.Camera, {}, deltaSeconds);

			if (inputFrame.KeysConsumed > 0 || (inputFrame.KeyboardCaptured && !input->GetTextEditEvents().empty()))
			{
				caretSeconds = 0.0;
			}
		}

		// Keep documents alive and finish routing before gameplay callbacks mutate UI/scene
		// state. A document shared by multiple canvases is dispatched only once. The list is
		// a reused member (no per-frame allocation once warm), emptied after dispatch.
		auto& documents = dispatchScratch;
		documents.clear();
		const auto collect = [&](const std::shared_ptr<UI::UiDocument>& document)
		{
			if (std::find(documents.begin(), documents.end(), document) == documents.end())
			{
				documents.push_back(document);
			}
		};

		for (const auto& [entity, state] : canvases)
		{
			(void)entity;
			collect(state.Document);
		}

		for (const auto& [id, overlay] : overlays)
		{
			(void)id;

			if (overlay.Routed)
			{
				collect(overlay.Canvas.Document);
			}
		}

		for (std::size_t i = 0; i < documents.size(); ++i)
		{
			documents[i]->DispatchCallbacks();
			documents[i]->DiscardEvents(); // Managed documents use callbacks; do not retain polling history.
		}

		documents.clear();
		return inputFrame;
	}

	std::span<const UiDrawItem> UiRuntime::Finish(float deltaSeconds)
	{
		namespace UI = Swim::UI;
		drawList.clear();
		auto& ordered = orderedScratch;
		ordered.clear();
		// A screen that focused its field during the update owns the keyboard (and starts
		// platform text input) this frame, not after the next input pass.
		router.AdoptDocumentFocus();
		inputFrame.WantsTextInput = router.WantsTextInput() || paintLayerWantsText;
		UpdateCaretBlink(deltaSeconds);

		for (auto& [entity, state] : canvases)
		{
			(void)entity;
			state.Document->SetCaretVisible(caretVisible);
			state.Document->Update(std::max(deltaSeconds, 0.0f));
			state.Document->Layout(state.LayoutSize, state.DpiScale);
			ordered.push_back(&state);
		}

		auto& overlayStates = overlayScratch;
		overlayStates.clear();

		for (auto& [id, overlay] : overlays)
		{
			(void)id;

			if (overlay.Routed)
			{
				overlay.Canvas.Document->SetCaretVisible(caretVisible);
				overlay.Canvas.Document->Update(std::max(deltaSeconds, 0.0f));
				overlay.Canvas.Document->Layout(overlay.Canvas.LayoutSize, overlay.Canvas.DpiScale);
				overlayStates.push_back(&overlay.Canvas);
			}
		}

		std::stable_sort(overlayStates.begin(), overlayStates.end(),
			[](const CanvasState* a, const CanvasState* b)
			{
				return a->Order < b->Order;
			});
		std::sort(ordered.begin(), ordered.end(),
			[](const CanvasState* a, const CanvasState* b)
			{
				const bool aWorld = a->Mode != UI::UiCanvasMode::Screen;
				const bool bWorld = b->Mode != UI::UiCanvasMode::Screen;

				if (aWorld != bWorld)
				{
					return aWorld; // World canvases first (under the overlays).
				}

				if (a->Order != b->Order)
				{
					return a->Order < b->Order;
				}

				return a->Sequence < b->Sequence;
			});

		for (const CanvasState* state : ordered)
		{
			if (state->Culled || (sceneOpacity <= 0.0f && state->Mode == UI::UiCanvasMode::Screen))
			{
				continue;
			}

			UiDrawItem item;
			item.Document = state->Document.get();
			item.DpiScale = state->DpiScale;

			if (state->Mode == UI::UiCanvasMode::Screen)
			{
				item.OffsetX = state->Offset.X;
				item.OffsetY = state->Offset.Y;
				item.Opacity = std::min(sceneOpacity, 1.0f);
			}
			else
			{
				const auto clip = UI::ClipFromCanvas(state->CanvasToWorld, view.Camera);
				item.ClipFromCanvas = clip;
				item.DepthTest = state->DepthTest;
				const float distance =
					UI::CanvasDistance(state->CanvasToWorld, state->LayoutSize, state->Placement.Pivot, view.Camera.View);
				item.Opacity = UI::CanvasFade(state->Placement, distance);
			}

			drawList.push_back(item);
		}

		for (const CanvasState* state : overlayStates)
		{
			UiDrawItem item;
			item.Document = state->Document.get();
			item.DpiScale = state->DpiScale;
			item.OffsetX = state->Offset.X; // Of the scene's part of the window.
			item.OffsetY = state->Offset.Y;
			drawList.push_back(item);
		}

		if (!paintLayer.empty())
		{
			UiDrawItem item;
			item.Painted = paintLayer;
			item.DpiScale = paintLayerScale;
			drawList.push_back(item);
		}

		return drawList;
	}

	void UiRuntime::UpdateCaretBlink(float deltaSeconds)
	{
		// The common desktop blink: 530 ms on, 530 ms off.
		constexpr double Phase = 0.53;
		const auto focused = router.GetFocused();
		const auto* document = router.GetDocument(focused);
		const std::uint64_t revision = document ? document->GetFocusRevision() : 0;

		if (focused != caretCanvas || revision != caretFocusRevision)
		{
			caretCanvas = focused;
			caretFocusRevision = revision;
			caretSeconds = 0.0;
		}

		caretSeconds += std::max(deltaSeconds, 0.0f);
		caretVisible = std::fmod(caretSeconds, Phase * 2.0) < Phase;
	}

} // namespace Engine
