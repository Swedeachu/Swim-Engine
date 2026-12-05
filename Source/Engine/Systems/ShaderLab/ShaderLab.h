#pragma once

#include "Engine/Runtime/ShaderCompile.h"
#include "Engine/Systems/Replay/EditShaders.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	class FrameRenderer;

	struct ShaderLabDesc
	{
		ShaderCompileSettings Compiler; // slangc and the artifact cache (FindShaderCompiler); DXC is used only on D3D12.
		std::filesystem::path Folder;	// The project's shaders/ folder.
		// Draws the shaders (two render features) and swaps compiled programs in. Null:
		// compile and reflect only (tools, tests).
		FrameRenderer* Renderer = nullptr;
		// Image parameters: decodes a file to tightly packed sRGB RGBA8. Unset or failing: a
		// built-in noise image.
		std::function<bool(const std::filesystem::path& path, std::vector<std::uint8_t>& rgba, std::uint32_t& width, std::uint32_t& height)>
			DecodeImage;
		// A shader whose pass takes longer than this on the GPU is disabled until it compiles
		// again (a runaway loop, a step budget too high for the frame).
		double DisableMilliseconds = 200.0;
		double PollSeconds = 0.25; // How often the folder is checked for edits.
	};

	// One shader instance to draw this frame (Swim::Replay::EditShaderView, placed).
	struct ShaderLabInstance
	{
		std::string Shader;
		float Local = 0.0f; // Seconds since the clip's start.
		float Progress = 0.0f;
		float Opacity = 1.0f;
		std::map<std::string, float> Values; // By channel ("id" or "id.N"); the rest use defaults.
		std::map<std::string, std::filesystem::path> Images;
		Swim::Replay::ShaderShape Shape = Swim::Replay::ShaderShape::Box;
		glm::mat4 Transform{ 1.0f }; // The unit shape to world (volumes, objects).
		std::uint32_t Steps = 64;
		std::uint32_t Mask = 0;
	};

	// The live shader lab: user Slang shaders in a project's shaders/ folder (one folder per
	// shader: shader.slang and effect.json), compiled on a worker thread with the build's slangc
	// line whenever a file changes, their parameters reflected from annotations
	// (ShaderLab.slang), and swapped into the renderer once compiled. A failed compile keeps
	// the last good version drawing and reports its errors with line and column. Three kinds:
	// screen effects (after tone mapping), volumes and object looks (HDR, before post
	// processing). Owner thread for everything but the worker.
	class ShaderLab final : public Swim::Replay::ShaderLabHost
	{

	  public:
		explicit ShaderLab(ShaderLabDesc desc);

		~ShaderLab() override;

		ShaderLab(const ShaderLab&) = delete;

		ShaderLab& operator=(const ShaderLab&) = delete;

		// False without a compiler (nothing compiles; existing statuses say why).
		bool IsActive() const;

		// Delivers finished compiles (swapping programs in, answering WhenCompiled), and
		// disables shaders whose pass ran over budget last frame. Once a frame, before Render.
		void Update();

		// What to draw this frame, bottom first.
		void SetInstances(std::vector<ShaderLabInstance> instances);

		// An edit view's shader clips as instances (placement: position, rotation in degrees,
		// half extents; images resolved against root).
		static ShaderLabInstance FromView(const Swim::Replay::EditShaderView& view, const std::filesystem::path& root = {});

		// The parameter buffer for a shader's current version from channel values (defaults
		// for the rest; image parameters take their slot). Empty for an unknown shader.
		std::vector<std::byte> PackParams(std::string_view shader, const std::map<std::string, float>& values) const;

		// The program name a shader draws with ("Lab_<id>").
		static std::string ProgramName(std::string_view shader);

		// ShaderLabHost.
		std::vector<std::string> List() const override;

		std::optional<Swim::Replay::ShaderStatus> Status(std::string_view id) const override;

		std::vector<Swim::Replay::ShaderTemplate> Templates() const override;

		Swim::Replay::ShaderStatus Create(const Swim::Replay::ShaderCreateDesc& desc) override;

		std::string Read(std::string_view id) const override;

		void Write(std::string_view id, std::string_view source) override;

		void WhenCompiled(std::string_view id, std::function<void(const Swim::Replay::ShaderStatus&)> done) override;

		// Rescans the folder now (shaders added or removed outside the lab).
		void Rescan();

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};

} // namespace Engine
