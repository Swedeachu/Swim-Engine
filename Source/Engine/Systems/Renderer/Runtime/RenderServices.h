#pragma once

#include <functional>

namespace Engine
{

	class FrameProfiler;
	class FrameRenderer;
	class MaterialLibrary;
	class MeshLibrary;
	class RenderToggles;
	class SceneRenderBridge;
	class UiRuntime;
	struct FramePacingStats;
	struct RenderSettings;
	struct RenderStats;

	// What scenes and behaviours reach of the renderer (Scene::GetRenderServices()).
	// Every pointer is null in headless tests without a GPU; check before use.
	struct RenderServices
	{
		FrameRenderer* Renderer = nullptr;
		MeshLibrary* Meshes = nullptr;		  // Procedural/cooked meshes and textures.
		MaterialLibrary* Materials = nullptr; // Material sets for MeshRenderer parts.
		RenderSettings* Settings = nullptr;	  // Live render switches (a panel or the console edits them).
		const RenderStats* Stats = nullptr;	  // Last frame's diagnostics.
		SceneRenderBridge* Bridge = nullptr;  // Skinned meshes, extraction stats.
		UiRuntime* Ui = nullptr;			  // Theme, fonts, the UI input frame.
		RenderToggles* Toggles = nullptr;	  // Profiling switches (every pass, feature and scene part).
		FrameProfiler* Profiler = nullptr;	  // Per-frame CPU zones and GPU passes (the `profile` command).
		const FramePacingStats* Pacing = nullptr; // Present mode, frame cap and latency (FramePacing).

		// Runs a change to the renderer (meshes, materials, features, settings) where it is
		// safe: at once, or with EngineConfig::PipelinedRendering while a frame renders on
		// its thread, after that frame (still before the next one is extracted).
		std::function<void(std::function<void()>)> Defer;

		void DeferRender(std::function<void()> change) const
		{
			if (Defer)
			{
				Defer(std::move(change));
			}
			else
			{
				change();
			}
		}

		bool HasRenderer() const { return Renderer && Meshes && Materials && Settings; }
	};

} // namespace Engine
