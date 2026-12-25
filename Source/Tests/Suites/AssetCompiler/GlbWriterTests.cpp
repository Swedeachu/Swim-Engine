#include "Tests/Fixtures/SkinnedGltfFixture.h"
#include "Tests/Framework/Test.h"
#include "Tools/AssetCompiler/GlbWriter.h"
#include "Tools/AssetCompiler/GltfImporter.h"
#include "Tools/AssetCompiler/StaticModelCompiler.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace
{

	using namespace Swim::AssetCompiler;

	struct ScratchFile
	{
		explicit ScratchFile(std::string_view name) : Path(std::filesystem::temp_directory_path() / name) { Remove(); }

		~ScratchFile() { Remove(); }

		void Remove() const
		{
			std::error_code ignored;
			std::filesystem::remove(Path, ignored);
		}

		std::filesystem::path Path;
	};

	IntermediateModel WriteAndRead(const IntermediateModel& model, std::string_view name)
	{
		const ScratchFile file(name);
		std::string error;
		SWIM_REQUIRE_MESSAGE(SaveGlb(model, file.Path, error), error);
		GltfImportResult read = GltfImporter{}.Import(file.Path);
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(read), read.Error.Message);
		return std::move(read.Model);
	}

	IntermediateModel MakeTriangle()
	{
		IntermediateModel model;
		SourcePrimitive part;

		for (int i = 0; i < 3; ++i)
		{
			SourceVertex vertex;
			vertex.Position = { static_cast<float>(i), i == 1 ? 0.1f : -2.5f, 1.0f / 3.0f };
			vertex.Normal = { 0.0f, 0.0f, 1.0f };
			vertex.Tangent = { 1.0f, 0.0f, 0.0f, -1.0f };
			vertex.TexCoord0 = { 0.25f * static_cast<float>(i), 0.7f };
			vertex.HasNormal = vertex.HasTangent = vertex.HasTexCoord0 = true;
			part.Vertices.push_back(vertex);
		}

		part.Indices = { 0, 1, 2 };
		part.MaterialIndex = 0;
		model.Meshes.push_back({ "A \"quoted\"\n name", { part }, {} });
		SourceNode node;
		node.Name = "Triangle";
		node.MeshIndex = 0;
		node.LocalTransform.Translation = { 1.0f, 2.0f, 3.0f };
		model.Nodes.push_back(node);
		return model;
	}

	SWIM_TEST("GlbWriter", "A skinned, morphing, animated model is read back the same")
	{
		const Swim::Testing::SkinnedGltfFixture fixture("swim_glb_writer_source.gltf");
		const GltfImportResult source = GltfImporter{}.Import(fixture.Path());
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(source), source.Error.Message);
		const IntermediateModel& before = source.Model;
		const IntermediateModel after = WriteAndRead(before, "swim_glb_writer_skinned.glb");

		SWIM_REQUIRE(after.Nodes.size() == before.Nodes.size());

		for (std::size_t i = 0; i < before.Nodes.size(); ++i)
		{
			SWIM_CHECK(after.Nodes[i].Name == before.Nodes[i].Name);
			SWIM_CHECK(after.Nodes[i].Parent == before.Nodes[i].Parent);
			SWIM_CHECK(after.Nodes[i].MeshIndex == before.Nodes[i].MeshIndex);
			SWIM_CHECK(after.Nodes[i].SkinIndex == before.Nodes[i].SkinIndex);
			SWIM_CHECK(after.Nodes[i].LocalTransform.Translation == before.Nodes[i].LocalTransform.Translation);
			SWIM_CHECK(after.Nodes[i].LocalTransform.Rotation == before.Nodes[i].LocalTransform.Rotation);
		}

		SWIM_CHECK(after.Roots == before.Roots);
		SWIM_REQUIRE(after.Skins.size() == before.Skins.size() && after.Skins.size() == 1);
		SWIM_CHECK(after.Skins[0].Joints == before.Skins[0].Joints);
		SWIM_CHECK(after.Skins[0].InverseBindMatrices == before.Skins[0].InverseBindMatrices);

		SWIM_REQUIRE(after.Meshes.size() == 1 && after.Meshes[0].Primitives.size() == before.Meshes[0].Primitives.size());
		const SourcePrimitive& was = before.Meshes[0].Primitives[0];
		const SourcePrimitive& is = after.Meshes[0].Primitives[0];
		SWIM_CHECK(after.Meshes[0].DefaultWeights == before.Meshes[0].DefaultWeights);
		SWIM_CHECK(is.Indices == was.Indices);
		SWIM_REQUIRE(is.Vertices.size() == was.Vertices.size() && is.Targets.size() == was.Targets.size() && !is.Targets.empty());
		SWIM_CHECK(is.Targets[0].Position == was.Targets[0].Position);

		for (std::size_t i = 0; i < was.Vertices.size(); ++i)
		{
			SWIM_CHECK(is.Vertices[i].Position == was.Vertices[i].Position);
			SWIM_CHECK(is.Vertices[i].HasSkin);
			SWIM_CHECK(is.Vertices[i].Joints == was.Vertices[i].Joints);
			SWIM_CHECK(is.Vertices[i].Weights == was.Vertices[i].Weights);
		}

		SWIM_REQUIRE(after.Animations.size() == 1 && after.Animations[0].Channels.size() == before.Animations[0].Channels.size());

		for (std::size_t i = 0; i < before.Animations[0].Channels.size(); ++i)
		{
			const SourceAnimationChannel& one = before.Animations[0].Channels[i];
			const SourceAnimationChannel& other = after.Animations[0].Channels[i];
			SWIM_CHECK(other.Node == one.Node && other.Path == one.Path && other.Interpolation == one.Interpolation);
			SWIM_CHECK(other.Times == one.Times);
			SWIM_CHECK(other.Values == one.Values);
		}
	}

	SWIM_TEST("GlbWriter", "Materials and pictures go in whole")
	{
		IntermediateModel model = MakeTriangle();
		SourceImage image;
		image.Name = "Paint";
		image.MimeType = SourceImageMimeType::Png;

		for (int i = 0; i < 13; ++i)
		{
			image.EncodedBytes.push_back(static_cast<std::byte>(i * 7));
		}

		model.Images.push_back(image);
		model.Samplers.push_back({ "Edge", SourceFilter::Linear, SourceFilter::LinearMipmapLinear, SourceWrap::ClampToEdge, SourceWrap::MirroredRepeat });
		model.Textures.push_back({ "Paint", 0, 0 });
		SourceMaterial material;
		material.Name = "Glass";
		material.BaseColorFactor = { 0.1f, 0.2f, 0.3f, 0.4f };
		material.EmissiveFactor = { 0.5f, 0.6f, 0.7f };
		material.MetallicFactor = 0.8f;
		material.RoughnessFactor = 0.9f;
		material.AlphaMode = SourceAlphaMode::Mask;
		material.AlphaCutoff = 0.35f;
		material.DoubleSided = true;
		material.BaseColorTexture = 0;
		material.NormalTexture = 0;
		model.Materials.push_back(material);

		const IntermediateModel after = WriteAndRead(model, "swim_glb_writer_material.glb");
		SWIM_REQUIRE(after.Materials.size() == 1 && after.Images.size() == 1 && after.Textures.size() == 1 && after.Samplers.size() == 1);
		const SourceMaterial& read = after.Materials[0];
		SWIM_CHECK(read.Name == "Glass" && read.DoubleSided && read.AlphaMode == SourceAlphaMode::Mask);
		SWIM_CHECK(read.BaseColorFactor == material.BaseColorFactor);
		SWIM_CHECK(read.EmissiveFactor == material.EmissiveFactor);
		SWIM_CHECK(read.MetallicFactor == 0.8f && read.RoughnessFactor == 0.9f && read.AlphaCutoff == 0.35f);
		SWIM_CHECK(read.BaseColorTexture == 0u && read.NormalTexture == 0u && !read.EmissiveTexture);
		SWIM_CHECK(after.Images[0].EncodedBytes == image.EncodedBytes);
		SWIM_CHECK(after.Images[0].MimeType == SourceImageMimeType::Png);
		SWIM_CHECK(after.Samplers[0].WrapU == SourceWrap::ClampToEdge && after.Samplers[0].WrapV == SourceWrap::MirroredRepeat);
		SWIM_CHECK(after.Meshes[0].Name == model.Meshes[0].Name);
		const SourceVertex& vertex = after.Meshes[0].Primitives[0].Vertices[1];
		const SourceVertex& written = model.Meshes[0].Primitives[0].Vertices[1];
		SWIM_CHECK(vertex.Position == written.Position && vertex.Normal == written.Normal && vertex.Tangent == written.Tangent);
		SWIM_CHECK(vertex.TexCoord0 == written.TexCoord0);
	}

	SWIM_TEST("GlbWriter", "The cooker takes what it writes")
	{
		IntermediateModel model = MakeTriangle();
		model.Materials.push_back({});
		const IntermediateModel after = WriteAndRead(model, "swim_glb_writer_cook.glb");
		const auto cooked = StaticModelCompiler{}.Compile(after, "Test/Triangle.glb", {});
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(cooked), cooked.Error.Message);
		SWIM_CHECK(!cooked.Assets.empty());
	}

	SWIM_TEST("GlbWriter", "A file that would stay the same is left alone")
	{
		const ScratchFile file("swim_glb_writer_same.glb");
		IntermediateModel model = MakeTriangle();
		model.Materials.push_back({});
		std::string error;
		bool changed = false;
		SWIM_REQUIRE(SaveGlb(model, file.Path, error, &changed));
		SWIM_CHECK(changed);
		SWIM_REQUIRE(SaveGlb(model, file.Path, error, &changed));
		SWIM_CHECK(!changed);
		model.Meshes[0].Primitives[0].Vertices[0].Position[0] = 9.0f;
		SWIM_REQUIRE(SaveGlb(model, file.Path, error, &changed));
		SWIM_CHECK(changed);
	}

	SWIM_TEST("GlbWriter", "Compressed meshes are smaller, and neighbours still meet")
	{
		// Two stretches of rolling ground beside each other, flat shaded, and a small thing.
		constexpr int Side = 80;
		IntermediateModel model = MakeTriangle();
		model.Materials.push_back({});
		const auto height = [](int x, int z) { return std::sin(static_cast<float>(x) * 0.37f) * 3.1f + std::cos(static_cast<float>(z) * 0.21f) * 2.3f; };

		for (int stretch = 0; stretch < 2; ++stretch)
		{
			SourcePrimitive part;
			part.MaterialIndex = 0;

			for (int z = 0; z < Side; ++z)
			{
				for (int x = stretch * Side; x < (stretch + 1) * Side; ++x)
				{
					const auto first = static_cast<std::uint32_t>(part.Vertices.size());

					for (const auto& [dx, dz] : { std::pair(0, 0), std::pair(0, 1), std::pair(1, 1), std::pair(1, 0) })
					{
						SourceVertex vertex;
						vertex.Position = { static_cast<float>(x + dx) * 1.137f, height(x + dx, z + dz), static_cast<float>(z + dz) * 1.319f };
						vertex.Normal = { 0.0f, 1.0f, 0.0f };
						vertex.TexCoord0 = { static_cast<float>(x + dx) * 0.31f, static_cast<float>(z + dz) * 0.31f };
						vertex.HasNormal = vertex.HasTexCoord0 = true;
						part.Vertices.push_back(vertex);
					}

					part.Indices.insert(part.Indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
				}
			}

			model.Meshes.push_back({ "Ground", { part }, {} });
		}

		const GlbWriteResult plain = WriteGlb(model);
		const GlbWriteResult small = WriteGlb(model, { .Compress = true });
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(small), small.Error);
		SWIM_CHECK(small.Bytes == WriteGlb(model, { .Compress = true }).Bytes);
		SWIM_CHECK(small.Bytes.size() * 5 < plain.Bytes.size());
		const ScratchFile file("swim_glb_writer_draco.glb");
		std::ofstream(file.Path, std::ios::binary).write(reinterpret_cast<const char*>(small.Bytes.data()), static_cast<std::streamsize>(small.Bytes.size()));
		GltfImportResult read = GltfImporter{}.Import(file.Path);
		SWIM_REQUIRE_MESSAGE(static_cast<bool>(read), read.Error.Message);
		SWIM_REQUIRE(read.Model.Meshes.size() == 3);
		SWIM_CHECK(read.Model.Meshes[0].Primitives[0].Vertices[2].Position == model.Meshes[0].Primitives[0].Vertices[2].Position);
		std::array<std::set<std::array<float, 3>>, 2> seam;

		for (std::size_t m = 0; m < 2; ++m)
		{
			const auto& after = read.Model.Meshes[m + 1].Primitives[0];
			SWIM_CHECK(after.Indices.size() == model.Meshes[m + 1].Primitives[0].Indices.size());
			SWIM_CHECK(after.MaterialIndex == 0);
			std::set<std::pair<int, int>> places;

			for (const SourceVertex& vertex : after.Vertices)
			{
				const int x = static_cast<int>(std::lround(vertex.Position[0] / 1.137f));
				const int z = static_cast<int>(std::lround(vertex.Position[2] / 1.319f));
				places.emplace(x, z);
				SWIM_CHECK(std::abs(vertex.Position[0] - static_cast<float>(x) * 1.137f) < 0.0011f);
				SWIM_CHECK(std::abs(vertex.Position[1] - height(x, z)) < 0.0011f);
				SWIM_CHECK(std::abs(vertex.TexCoord0[0] - static_cast<float>(x) * 0.31f) < 0.0002f);
				SWIM_CHECK(vertex.Normal[1] > 0.999f);

				if (x == Side)
				{
					seam[m].insert(vertex.Position);
				}
			}

			SWIM_CHECK(places.size() == static_cast<std::size_t>((Side + 1) * (Side + 1)));
		}

		SWIM_CHECK(seam[0].size() == static_cast<std::size_t>(Side + 1) && seam[0] == seam[1]);
	}

	SWIM_TEST("GlbWriter", "What is wrong with a model is said and nothing is written")
	{
		const ScratchFile file("swim_glb_writer_wrong.glb");
		std::string error;
		IntermediateModel model = MakeTriangle();
		model.Meshes[0].Primitives[0].Indices[2] = 3;
		SWIM_CHECK(!SaveGlb(model, file.Path, error));
		SWIM_CHECK(!error.empty());
		model = MakeTriangle();
		model.Meshes[0].Primitives[0].Vertices[0].Position[1] = std::numeric_limits<float>::quiet_NaN();
		SWIM_CHECK(!SaveGlb(model, file.Path, error));
		SWIM_CHECK(!error.empty());
		SWIM_CHECK(!std::filesystem::exists(file.Path));
	}

} // namespace
