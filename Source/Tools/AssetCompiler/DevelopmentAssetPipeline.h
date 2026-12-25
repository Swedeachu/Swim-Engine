#pragma once

#include "Engine/Assets/AssetId.h"
#include "Engine/Assets/TextureAsset.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace Swim::Assets
{

	class AssetSystem;

}

namespace Swim::AssetCompiler
{

	enum class DevelopmentAssetErrorStage : unsigned char
	{
		Inspect,
		Import,
		Optimize,
		Compile,
		Publish,
		Load
	};

	struct DevelopmentAssetError
	{
		DevelopmentAssetErrorStage Stage = DevelopmentAssetErrorStage::Inspect;
		std::filesystem::path SourcePath;
		std::string Message;
	};

	struct DevelopmentAssetBootstrapStats
	{
		std::size_t SourcesDiscovered = 0;
		std::size_t SourcesCurrent = 0;
		std::size_t SourcesCooked = 0;
		std::size_t SourcesSkippedUnsupported = 0;
		std::size_t RootModelsLoaded = 0;
		std::size_t SassetsLoaded = 0;
		std::size_t MeshLodLevels = 0; // Coarser mesh levels made by this run's cooks.
	};

	struct DevelopmentAssetBootstrapResult
	{
		DevelopmentAssetBootstrapStats Stats;
		std::vector<DevelopmentAssetError> Errors;
		std::vector<Swim::Assets::AssetId> RootModels;

		bool Succeeded() const { return Errors.empty(); }
	};

	DevelopmentAssetBootstrapResult RunDevelopmentAssetBootstrap(
		const std::filesystem::path& assetRoot,
		Swim::Assets::AssetSystem& assets);

	// One source, cooked: .sasset files in the order to load them (LoadSasset), the model or
	// texture itself last. Any thread; the same source only once at a time.
	struct CookedSource
	{
		std::vector<std::vector<std::byte>> Files;
		std::string Error; // Why there are none.
	};

	// What was cooked before and is current is taken from cookedRoot. The prefix keeps ids apart
	// from those of other asset roots.
	CookedSource CookModelSource(const std::filesystem::path& source, const std::filesystem::path& assetRoot,
		const std::filesystem::path& cookedRoot, const std::string& logicalPrefix);

	struct TextureCooking
	{
		Swim::Assets::TextureColorSpace ColorSpace = Swim::Assets::TextureColorSpace::SRgb;
		Swim::Assets::TextureSemantic Semantic = Swim::Assets::TextureSemantic::Color;
		float AlphaCoverageCutoff = 0.0f; // CompileSourceImageTexture.
		bool Plain = false;				  // RGBA8 at full size alone, for what reads the pixels.
	};

	CookedSource CookTextureSource(const std::filesystem::path& source, const std::filesystem::path& cookedFile, const std::string& logicalPath,
		const TextureCooking& cooking);

}
