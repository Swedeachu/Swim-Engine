#include "Engine/Systems/Scene/ModelImporter/ModelImport.h"

#include "Engine/Assets/AssetSystem.h"
#include "Engine/Assets/MaterialAsset.h"
#include "Engine/Assets/MeshAsset.h"
#include "Engine/Assets/SassetFormat.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Animation/AnimationClip.h"
#include "Engine/Systems/Animation/SkeletonInstance.h"
#include "Engine/Systems/Renderer/Residency/AssetResidencyService.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshDetail.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/Scene/Scene.h"

#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
#include "Tools/AssetCompiler/DevelopmentAssetPipeline.h"
#endif

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Engine
{

	namespace
	{

		namespace Assets = Swim::Assets;

		// MaterialTemplateAsset::FeatureMask bits written by the static model compiler.
		constexpr std::uint64_t FeatureDoubleSided = 1ull << 1;
		constexpr std::uint64_t FeatureAlphaMask = 1ull << 2;
		constexpr std::uint64_t FeatureAlphaBlend = 1ull << 3;

		std::string Lower(std::string_view text)
		{
			std::string result(text);
			std::transform(result.begin(), result.end(), result.begin(),
				[](unsigned char c)
				{
					return static_cast<char>(std::tolower(c));
				});
			return result;
		}

		bool EndsWith(std::string_view text, std::string_view suffix)
		{
			return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
		}

		glm::mat4 ToMatrix(const Assets::AssetTransform& transform)
		{
			const glm::quat rotation(transform.Rotation[3], transform.Rotation[0], transform.Rotation[1], transform.Rotation[2]);
			return glm::translate(
					   glm::mat4(1.0f), glm::vec3(transform.Translation[0], transform.Translation[1], transform.Translation[2])) *
				glm::mat4_cast(glm::normalize(rotation)) *
				glm::scale(glm::mat4(1.0f), glm::vec3(transform.Scale[0], transform.Scale[1], transform.Scale[2]));
		}

		// Byte offsets of the float attributes this importer reads (stream 0).
		struct VertexLayout
		{
			std::uint32_t Stride = 0;
			std::optional<std::uint32_t> Position;
			std::optional<std::uint32_t> Normal;
			std::optional<std::uint32_t> Tangent;
			std::optional<std::uint32_t> TexCoord;
		};

		std::optional<VertexLayout> ReadLayout(const Assets::MeshAsset& mesh)
		{
			if (mesh.VertexStreams.empty() || mesh.VertexStreams.front().StrideBytes == 0)
			{
				return std::nullopt;
			}

			VertexLayout layout;
			layout.Stride = mesh.VertexStreams.front().StrideBytes;

			for (const auto& attribute : mesh.VertexAttributes)
			{
				if (attribute.StreamIndex != 0)
				{
					continue;
				}

				switch (attribute.Semantic)
				{
				case Assets::VertexSemantic::Position:

					if (attribute.Format == Assets::VertexElementFormat::Float32x3)
					{
						layout.Position = attribute.OffsetBytes;
					}

					break;
				case Assets::VertexSemantic::Normal:

					if (attribute.Format == Assets::VertexElementFormat::Float32x3)
					{
						layout.Normal = attribute.OffsetBytes;
					}

					break;
				case Assets::VertexSemantic::Tangent:

					if (attribute.Format == Assets::VertexElementFormat::Float32x4)
					{
						layout.Tangent = attribute.OffsetBytes;
					}

					break;
				case Assets::VertexSemantic::TexCoord0:

					if (attribute.Format == Assets::VertexElementFormat::Float32x2)
					{
						layout.TexCoord = attribute.OffsetBytes;
					}

					break;
				default:
					break;
				}
			}

			if (!layout.Position)
			{
				return std::nullopt;
			}

			return layout;
		}

		// Where a skinned mesh keeps its joint indices and weights (their own stream).
		struct SkinLayout
		{
			std::uint32_t Stream = 0;
			std::uint32_t Joints = 0;
			std::uint32_t Weights = 0;
		};

		std::optional<SkinLayout> ReadSkinLayout(const Assets::MeshAsset& mesh)
		{
			std::optional<std::uint32_t> joints;
			std::optional<std::uint32_t> weights;
			std::uint32_t stream = 0;

			for (const auto& attribute : mesh.VertexAttributes)
			{
				if (attribute.Semantic == Assets::VertexSemantic::Joints0 && attribute.Format == Assets::VertexElementFormat::UInt16x4)
				{
					joints = attribute.OffsetBytes;
					stream = attribute.StreamIndex;
				}
			}

			for (const auto& attribute : mesh.VertexAttributes)
			{
				if (attribute.Semantic == Assets::VertexSemantic::Weights0 && attribute.Format == Assets::VertexElementFormat::Float32x4 &&
					attribute.StreamIndex == stream)
				{
					weights = attribute.OffsetBytes;
				}
			}

			if (!joints || !weights || stream >= mesh.VertexStreams.size() || mesh.VertexStreams[stream].StrideBytes == 0)
			{
				return std::nullopt;
			}

			return SkinLayout{ stream, *joints, *weights };
		}

		template <std::size_t N>
		std::array<float, N> ReadFloats(const std::byte* vertex, std::optional<std::uint32_t> offset, std::array<float, N> fallback)
		{
			if (!offset)
			{
				return fallback;
			}

			std::array<float, N> value{};
			std::memcpy(value.data(), vertex + *offset, sizeof(float) * N);
			return value;
		}

		std::uint32_t ReadIndex(const Assets::MeshAsset& mesh, std::size_t index)
		{
			if (mesh.IndexFormat == Assets::IndexElementFormat::UInt16)
			{
				std::uint16_t value = 0;
				std::memcpy(&value, mesh.IndexBytes.data() + index * sizeof(std::uint16_t), sizeof(value));
				return value;
			}

			std::uint32_t value = 0;
			std::memcpy(&value, mesh.IndexBytes.data() + index * sizeof(std::uint32_t), sizeof(value));
			return value;
		}

		const Assets::MaterialParameterValue* FindParameter(const Assets::MaterialInstanceAsset& material, std::string_view name)
		{
			for (const auto& parameter : material.Parameters)
			{
				if (parameter.Name == name)
				{
					return &parameter;
				}
			}

			return nullptr;
		}

		Assets::AssetHandle<Assets::TextureAsset> FindTexture(const Assets::MaterialInstanceAsset& material, std::string_view name)
		{
			for (const auto& binding : material.Textures)
			{
				if (binding.Name == name)
				{
					return binding.Texture;
				}
			}

			return {};
		}

		// One material's worth of geometry, in model space (node transforms applied).
		struct Group
		{
			Assets::AssetHandle<Assets::MaterialInstanceAsset> Material;
			Engine::ProceduralMeshes::MeshData Mesh;
			std::vector<Swim::Render::SkinInfluence> Influences; // Skinned groups: one per vertex.
			bool HasTangents = true;

			// Coarser detail levels: triangles over the same vertices.
			struct Level
			{
				std::vector<std::uint32_t> Indices;
				float Error = 0.0f; // MeshLod::ScreenCoverage.
			};

			std::vector<Level> Levels;
		};

		// One cooked vertex in world space (hasTangent is cleared when its tangent is degenerate).
		Swim::Render::StandardVertex TransformVertex(const std::byte* vertex, const VertexLayout& layout, const glm::mat4& nodeWorld,
			const glm::mat3& normalMatrix, bool mirrored, bool& hasTangent)
		{
			const auto position = ReadFloats<3>(vertex, layout.Position, { 0, 0, 0 });
			const auto normal = ReadFloats<3>(vertex, layout.Normal, { 0, 1, 0 });
			const auto tangent = ReadFloats<4>(vertex, layout.Tangent, { 0, 0, 0, 1 });
			const auto uv = ReadFloats<2>(vertex, layout.TexCoord, { 0, 0 });

			const glm::vec3 p3 = glm::vec3(nodeWorld * glm::vec4(position[0], position[1], position[2], 1.0f));
			glm::vec3 n3 = normalMatrix * glm::vec3(normal[0], normal[1], normal[2]);
			n3 = glm::dot(n3, n3) > 1e-20f ? glm::normalize(n3) : glm::vec3(0, 1, 0);
			glm::vec3 t3 = glm::mat3(nodeWorld) * glm::vec3(tangent[0], tangent[1], tangent[2]);

			if (glm::dot(t3, t3) > 1e-20f)
			{
				t3 = glm::normalize(t3);
			}
			else
			{
				hasTangent = false;
			}

			Swim::Render::StandardVertex v;
			v.Position = { p3.x, p3.y, p3.z };
			v.Normal = { n3.x, n3.y, n3.z };
			v.Tangent = { t3.x, t3.y, t3.z, (tangent[3] < 0.0f) != mirrored ? -1.0f : 1.0f };
			v.TexCoord0 = uv;
			return v;
		}

		// One primitive of a node's mesh, in model space, appended to its material group: its
		// vertices deduplicated, triangles with an out-of-range index dropped.
		// `remap`: which of the group's vertices the mesh's became, for the levels of one mesh.
		void AppendPrimitive(Group& group, std::vector<std::uint32_t>& indices, std::unordered_map<std::uint32_t, std::uint32_t>& remap,
			const Assets::MeshAsset& mesh, const VertexLayout& layout, const Assets::MeshPrimitive& primitive, std::size_t vertexCount,
			const glm::mat4& nodeWorld, glm::vec3& boundsMin, glm::vec3& boundsMax, const SkinLayout* skin = nullptr,
			std::uint32_t jointCount = 0)
		{
			const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(nodeWorld)));
			const bool mirrored = glm::determinant(glm::mat3(nodeWorld)) < 0.0f;
			const auto& stream = mesh.VertexStreams.front();
			auto& out = group.Mesh;
			std::vector<std::uint32_t> triangle;
			triangle.reserve(3);

			for (std::uint32_t i = 0; i < primitive.IndexCount; ++i)
			{
				const std::int64_t source = static_cast<std::int64_t>(ReadIndex(mesh, primitive.FirstIndex + i)) + primitive.VertexOffset;

				if (source < 0 || static_cast<std::size_t>(source) >= vertexCount)
				{
					triangle.clear();
					i += 2 - (i % 3); // Skip the rest of this triangle.
					continue;
				}

				const auto vertexIndex = static_cast<std::uint32_t>(source);
				auto found = remap.find(vertexIndex);

				if (found == remap.end())
				{
					const std::byte* vertex = mesh.VertexBytes.data() + stream.DataOffsetBytes + std::size_t(vertexIndex) * layout.Stride;
					bool hasTangent = true;
					const auto v = TransformVertex(vertex, layout, nodeWorld, normalMatrix, mirrored, hasTangent);
					group.HasTangents = group.HasTangents && hasTangent;
					boundsMin = glm::min(boundsMin, glm::vec3(v.Position[0], v.Position[1], v.Position[2]));
					boundsMax = glm::max(boundsMax, glm::vec3(v.Position[0], v.Position[1], v.Position[2]));
					out.Vertices.push_back(v);

					if (skin)
					{
						const auto& skinStream = mesh.VertexStreams[skin->Stream];
						const std::size_t at = skinStream.DataOffsetBytes + std::size_t(vertexIndex) * skinStream.StrideBytes;
						Swim::Render::SkinInfluence influence;

						if (at + std::max(skin->Joints + 8u, skin->Weights + 16u) <= mesh.VertexBytes.size())
						{
							std::memcpy(influence.Joints.data(), mesh.VertexBytes.data() + at + skin->Joints, sizeof(influence.Joints));
							std::memcpy(influence.Weights.data(), mesh.VertexBytes.data() + at + skin->Weights, sizeof(influence.Weights));
						}

						for (std::size_t j = 0; j < 4; ++j)
						{
							if (influence.Joints[j] >= jointCount || !std::isfinite(influence.Weights[j]))
							{
								influence.Joints[j] = 0;
								influence.Weights[j] = 0.0f;
							}
						}

						if (influence.Weights[0] + influence.Weights[1] + influence.Weights[2] + influence.Weights[3] <= 0.0f)
						{
							influence.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
						}

						group.Influences.push_back(influence);
					}

					found = remap.emplace(vertexIndex, static_cast<std::uint32_t>(out.Vertices.size() - 1)).first;
				}

				triangle.push_back(found->second);

				if (triangle.size() == 3)
				{
					if (mirrored)
					{
						std::swap(triangle[1], triangle[2]);
					}

					indices.insert(indices.end(), triangle.begin(), triangle.end());
					triangle.clear();
				}
			}
		}

		// A cooked material instance's factors, blend mode and textures, over the given defaults.
		void ReadCookedMaterial(
			const Assets::AssetSystem& assets, const Assets::MaterialInstanceAsset& material, Engine::MaterialDesc& desc)
		{
			if (const auto* p = FindParameter(material, "BaseColorFactor"))
			{
				desc.BaseColor = p->Value;
			}

			if (const auto* p = FindParameter(material, "EmissiveFactor"))
			{
				desc.Emissive = { p->Value[0], p->Value[1], p->Value[2] };
			}

			if (const auto* p = FindParameter(material, "MetallicFactor"))
			{
				desc.Metallic = p->Value[0];
			}

			if (const auto* p = FindParameter(material, "RoughnessFactor"))
			{
				desc.Roughness = p->Value[0];
			}

			if (const auto* p = FindParameter(material, "AlphaCutoff"))
			{
				desc.AlphaCutoff = p->Value[0];
			}

			if (const auto* materialTemplate = material.Template.IsValid() ? assets.Resolve(material.Template) : nullptr)
			{
				desc.DoubleSided = (materialTemplate->FeatureMask & FeatureDoubleSided) != 0;
				desc.Blend = (materialTemplate->FeatureMask & FeatureAlphaBlend) != 0 ? Engine::MaterialBlend::Transparent
					: (materialTemplate->FeatureMask & FeatureAlphaMask) != 0		  ? Engine::MaterialBlend::Masked
																					  : Engine::MaterialBlend::Opaque;
			}

			desc.BaseColorTexture = FindTexture(material, "BaseColorTexture");
			desc.MetallicRoughnessTexture = FindTexture(material, "MetallicRoughnessTexture");
			desc.NormalTexture = FindTexture(material, "NormalTexture");
			desc.OcclusionTexture = FindTexture(material, "OcclusionTexture");
			desc.EmissiveTexture = FindTexture(material, "EmissiveTexture");
		}

		// A matrix as a Transform's position, per-axis scale and rotation (no shear).
		void SetTransform(Engine::Transform& transform, const glm::mat4& m)
		{
			glm::vec3 scale(glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])), glm::length(glm::vec3(m[2])));

			if (glm::determinant(glm::mat3(m)) < 0.0f)
			{
				scale.x = -scale.x;
			}

			const glm::vec3 safe = glm::max(glm::abs(scale), glm::vec3(1e-12f)) * glm::sign(scale + glm::vec3(1e-30f));
			const glm::mat3 rotation(glm::vec3(m[0]) / safe.x, glm::vec3(m[1]) / safe.y, glm::vec3(m[2]) / safe.z);
			transform.SetPosition(glm::vec3(m[3]));
			transform.SetScale(scale);
			transform.SetRotation(glm::normalize(glm::quat_cast(rotation)));
		}

	} // namespace

	struct ModelRig
	{
		struct Clip
		{
			std::shared_ptr<const Swim::Animation::AnimationClip> Data;
			std::vector<std::uint32_t> Nodes;				 // Per track: the node it moves (None: a joint or morph track).
			std::vector<Swim::Animation::ClipBinding> Skins; // Per skin.
		};

		struct Skin
		{
			std::shared_ptr<const Swim::Animation::Skeleton> Skeleton; // Null: unusable.
			std::unique_ptr<Swim::Animation::SkeletonInstance> Instance;
		};

		std::vector<std::uint32_t> Parents;
		std::vector<Assets::AssetTransform> Rest;
		std::vector<Clip> Clips;
		std::vector<Skin> Skins;
		std::uint64_t Revision = 0;

		const Clip* Find(std::string_view name) const
		{
			if (name.empty())
			{
				return Clips.empty() ? nullptr : &Clips.front();
			}

			for (const Clip& clip : Clips)
			{
				if (clip.Data->GetName() == name)
				{
					return &clip;
				}
			}

			return nullptr;
		}
	};

	bool CanLoadModelSources()
	{
		return SWIM_ENABLE_DEV_ASSET_AUTOCOOK != 0;
	}

	ModelSourceResult LoadModelSource(Assets::AssetSystem& assets, const std::filesystem::path& file)
	{
		ModelSourceResult result;
#if SWIM_ENABLE_DEV_ASSET_AUTOCOOK
		std::error_code error;

		if (!std::filesystem::is_regular_file(file, error))
		{
			result.Error = "no file " + file.string();
			return result;
		}

		const auto bootstrap = Swim::AssetCompiler::RunDevelopmentAssetBootstrap(file.parent_path(), assets);
		const std::string stem = Lower(file.stem().string());

		for (const auto& id : bootstrap.RootModels)
		{
			const auto path = assets.GetDatabase().FindPath(id);

			if (!path)
			{
				continue;
			}

			const auto handle = assets.Find<Assets::ModelAsset>(*path);

			if (handle.IsValid() && assets.Resolve(handle) && (!result.Model.IsValid() || Lower(*path).find(stem) != std::string::npos))
			{
				result.Model = handle;
			}
		}

		if (!result.Model.IsValid())
		{
			result.Error = "no model was cooked from " + file.string();

			for (const auto& failure : bootstrap.Errors)
			{
				result.Error += "; " + failure.SourcePath.filename().string() + ": " + failure.Message;
			}
		}
#else
		(void)assets;
		result.Error = "this build cannot cook models at runtime (no development asset pipeline): " + file.string();
#endif
		return result;
	}

	Assets::AssetHandle<Assets::ModelAsset> FindCookedModel(const Assets::AssetSystem& assets, const std::vector<std::string>& keywords,
		const std::vector<std::string>& prefer, const std::vector<std::string>& avoid)
	{
		Assets::AssetHandle<Assets::ModelAsset> best;
		int bestScore = std::numeric_limits<int>::min();
		std::string bestPath;

		for (const auto& entry : assets.GetDatabase().Snapshot())
		{
			const std::string path = Lower(entry.LogicalPath);

			if (!EndsWith(path, ".model"))
			{
				continue;
			}

			bool matches = true;

			for (const auto& keyword : keywords)
			{
				matches = matches && path.find(Lower(keyword)) != std::string::npos;
			}

			if (!matches)
			{
				continue;
			}

			const auto handle = assets.Find<Assets::ModelAsset>(entry.LogicalPath);

			if (!handle.IsValid() || !assets.Resolve(handle))
			{
				continue;
			}

			int score = 0;

			for (std::size_t i = 0; i < prefer.size(); ++i)
			{
				score += path.find(Lower(prefer[i])) != std::string::npos ? static_cast<int>(100 * (prefer.size() - i)) : 0;
			}

			for (const auto& keyword : avoid)
			{
				score -= path.find(Lower(keyword)) != std::string::npos ? 1000 : 0;
			}

			// Deterministic among equals: the shortest, then alphabetically first path.
			if (score > bestScore ||
				(score == bestScore && (path.size() < bestPath.size() || (path.size() == bestPath.size() && path < bestPath))))
			{
				best = handle;
				bestScore = score;
				bestPath = path;
			}
		}

		return best;
	}

	struct PreparedModel
	{
		struct Part
		{
			std::string Name; // Behind the model's name.
			std::string NodeName;
			Assets::MeshAsset Mesh;
			Engine::ProceduralMeshes::SkinnedMeshData Skinned;
			std::shared_ptr<const Engine::ProceduralMeshes::MeshData> Geometry;
			std::uint32_t Triangles = 0;
			std::uint32_t Node = ImportedPart::None;
			std::uint32_t Skin = ImportedPart::None;
			glm::mat4 Rest{ 1.0f };
			glm::vec3 BoundsMin{ 0.0f };
			glm::vec3 BoundsMax{ 0.0f };
			std::size_t Material = 0;
		};

		struct Material
		{
			MaterialDesc Desc;
			std::string File; // A .swimmat of the project; nothing else counts then.
			bool FromModel = false;
			std::array<std::size_t, 5> Pictures{}; // One past the index into Pictures: 0 for none.
		};

		std::vector<Part> Parts;
		std::vector<Material> Materials;
		std::vector<Assets::TextureAsset> Pictures; // Of a model with an asset system of its own.
		std::vector<std::string> Animations;
		std::shared_ptr<ModelRig> Rig;
		glm::vec3 BoundsMin{ 0.0f };
		glm::vec3 BoundsMax{ 0.0f };
	};

	namespace
	{

		// "<model>#material/3/Materials/City/Brick.swimmat": the part that names a project's file.
		std::string GetMaterialFile(std::string_view logicalPath)
		{
			constexpr std::string_view kind = "#material/";
			const std::size_t at = logicalPath.rfind(kind);

			if (at == std::string_view::npos || !logicalPath.ends_with(".swimmat"))
			{
				return {};
			}

			const std::size_t slash = logicalPath.find('/', at + kind.size());
			return slash == std::string_view::npos ? std::string() : std::string(logicalPath.substr(slash + 1));
		}

		std::array<Assets::AssetHandle<Assets::TextureAsset>*, 5> TexturesOf(MaterialDesc& desc)
		{
			return { &desc.BaseColorTexture, &desc.MetallicRoughnessTexture, &desc.NormalTexture, &desc.OcclusionTexture,
				&desc.EmissiveTexture };
		}

		// The group's mesh with its detail levels. Levels that leave nothing out are dropped.
		Assets::MeshAsset MakeMesh(const Group& group)
		{
			Assets::MeshAsset mesh = Engine::ProceduralMeshes::ToMeshAsset(group.Mesh);
			std::size_t last = group.Mesh.Indices.size();
			const Assets::MeshPrimitive whole = mesh.Primitives.front();

			for (const auto& level : group.Levels)
			{
				// Next to nothing gained, or gone altogether: the material may not vanish.
				if (level.Indices.size() < 3 || level.Indices.size() * 20 > last * 19)
				{
					continue;
				}

				Assets::MeshPrimitive primitive = whole;
				primitive.FirstIndex = static_cast<std::uint32_t>(mesh.IndexBytes.size() / sizeof(std::uint32_t));
				primitive.IndexCount = static_cast<std::uint32_t>(level.Indices.size());
				const auto* bytes = reinterpret_cast<const std::byte*>(level.Indices.data());
				mesh.IndexBytes.insert(mesh.IndexBytes.end(), bytes, bytes + level.Indices.size() * sizeof(std::uint32_t));
				mesh.Lods.push_back({ static_cast<std::uint32_t>(mesh.Primitives.size()), 1, level.Error });
				mesh.Primitives.push_back(primitive);
				last = level.Indices.size();
			}

			if (mesh.Lods.size() == 1)
			{
				AddDetailLevels(mesh);
			}

			return mesh;
		}

	} // namespace

	std::shared_ptr<PreparedModel> PrepareModel(const Assets::AssetSystem& assets, Assets::AssetHandle<Assets::ModelAsset> modelHandle,
		std::string_view name, const ModelPreparation& preparation)
	{
		const Assets::ModelAsset* model = modelHandle.IsValid() ? assets.Resolve(modelHandle) : nullptr;

		if (!model)
		{
			return nullptr;
		}

		auto result = std::make_shared<PreparedModel>();

		// Node world matrices (parents may follow their children in the node array).
		std::vector<std::optional<glm::mat4>> world(model->Nodes.size());
		const auto worldOf = [&](std::uint32_t node, auto&& self) -> glm::mat4
		{
			if (world[node])
			{
				return *world[node];
			}

			glm::mat4 matrix = ToMatrix(model->Nodes[node].LocalTransform);
			const std::uint32_t parent = model->Nodes[node].Parent;

			if (parent != Assets::ModelNode::InvalidNode && parent < model->Nodes.size() && parent != node)
			{
				matrix = self(parent, self) * matrix;
			}

			world[node] = matrix;
			return matrix;
		};

		// Animation: clips, the nodes they move (and everything under those), and skins.
		auto rig = std::make_shared<ModelRig>();
		std::vector<bool> moving(model->Nodes.size(), false);
		std::unordered_map<std::string, std::uint32_t> nodeByName;

		for (std::uint32_t n = 0; n < model->Nodes.size(); ++n)
		{
			nodeByName.emplace(model->Nodes[n].Name, n);
			rig->Parents.push_back(model->Nodes[n].Parent);
			rig->Rest.push_back(model->Nodes[n].LocalTransform);
		}

		for (const auto& handle : model->Skeletons)
		{
			ModelRig::Skin skin;

			if (const auto* asset = handle.IsValid() ? assets.Resolve(handle) : nullptr)
			{
				try
				{
					skin.Skeleton = std::make_shared<const Swim::Animation::Skeleton>(*asset);
					skin.Instance = std::make_unique<Swim::Animation::SkeletonInstance>(skin.Skeleton);
				}
				catch (const std::exception& error)
				{
					std::cerr << "[Model] " << name << ": skipping a skin: " << error.what() << '\n';
					skin = {};
				}
			}

			rig->Skins.push_back(std::move(skin));
		}

		for (const auto& handle : model->Animations)
		{
			const auto* asset = handle.IsValid() ? assets.Resolve(handle) : nullptr;

			if (!asset)
			{
				continue;
			}

			ModelRig::Clip clip;

			try
			{
				clip.Data = std::make_shared<const Swim::Animation::AnimationClip>(*asset);
			}
			catch (const std::exception& error)
			{
				std::cerr << "[Model] " << name << ": skipping animation '" << asset->Name << "': " << error.what() << '\n';
				continue;
			}

			for (const auto& track : clip.Data->GetTracks())
			{
				const auto found = nodeByName.find(track.Target);
				const bool rigid = found != nodeByName.end() && track.Path != Assets::AnimationPath::MorphWeights;
				clip.Nodes.push_back(rigid ? found->second : ImportedPart::None);

				if (rigid)
				{
					moving[found->second] = true;
				}
			}

			for (const auto& skin : rig->Skins)
			{
				clip.Skins.push_back(
					skin.Skeleton ? Swim::Animation::BindClip(*clip.Data, *skin.Skeleton) : Swim::Animation::ClipBinding{});
			}

			result->Animations.push_back(clip.Data->GetName());
			rig->Clips.push_back(std::move(clip));
		}

		// A node moves when it or an ancestor is animated.
		const auto movesOf = [&](std::uint32_t node, auto&& self) -> bool
		{
			const std::uint32_t parent = model->Nodes[node].Parent;
			return moving[node] ||
				(parent != Assets::ModelNode::InvalidNode && parent < model->Nodes.size() && parent != node && self(parent, self));
		};

		// What moves by itself stays apart, or everything when that was asked for.
		std::vector<bool> still(model->Nodes.size(), false);

		for (std::uint32_t n = 0; n < model->Nodes.size() && !preparation.KeepNodes; ++n)
		{
			still[n] = !movesOf(n, movesOf);
		}

		const auto skinOf = [&](const Assets::ModelNode& node) -> std::uint32_t
		{
			for (std::uint32_t s = 0; node.Skin.IsValid() && s < model->Skeletons.size(); ++s)
			{
				if (model->Skeletons[s].GetId() == node.Skin.GetId() && rig->Skins[s].Skeleton)
				{
					return s;
				}
			}

			return ImportedPart::None;
		};

		// Regroup every primitive by material (static), or by node and material (moving, skinned).
		// Every group gets as many detail levels as the mesh with the most: one with fewer stays
		// at its coarsest.
		std::size_t levelCount = 1;

		for (const auto& node : model->Nodes)
		{
			if (const auto* mesh = node.Mesh.IsValid() ? assets.Resolve(node.Mesh) : nullptr)
			{
				levelCount = std::max(levelCount, mesh->Lods.size());
			}
		}

		std::map<std::uint64_t, Group> groups; // By material asset id (0: no material).
		std::map<std::pair<std::uint32_t, std::uint64_t>, Group> nodeGroups;
		std::map<std::pair<std::uint32_t, std::uint64_t>, Group> skinGroups;
		glm::vec3 boundsMin(std::numeric_limits<float>::max());
		glm::vec3 boundsMax(std::numeric_limits<float>::lowest());

		for (std::uint32_t nodeIndex = 0; nodeIndex < model->Nodes.size(); ++nodeIndex)
		{
			const auto& node = model->Nodes[nodeIndex];
			const Assets::MeshAsset* mesh = node.Mesh.IsValid() ? assets.Resolve(node.Mesh) : nullptr;

			if (!mesh)
			{
				continue;
			}

			const auto layout = ReadLayout(*mesh);

			if (!layout || mesh->VertexBytes.empty() || mesh->IndexBytes.empty())
			{
				continue;
			}

			const glm::mat4 nodeWorld = worldOf(nodeIndex, worldOf);
			const std::uint32_t skin = preparation.Skins ? skinOf(node) : ImportedPart::None;
			const auto skinLayout = skin != ImportedPart::None ? ReadSkinLayout(*mesh) : std::nullopt;
			const std::uint32_t jointCount = skinLayout ? static_cast<std::uint32_t>(rig->Skins[skin].Skeleton->GetJointCount()) : 0u;
			const std::size_t vertexCount = static_cast<std::size_t>(mesh->VertexStreams.front().DataSizeBytes / layout->Stride);
			const std::size_t indexSize = mesh->IndexFormat == Assets::IndexElementFormat::UInt16 ? 2 : 4;
			const std::size_t indexCount = mesh->IndexBytes.size() / indexSize;

			std::map<std::uint64_t, std::unordered_map<std::uint32_t, std::uint32_t>> remaps; // By material.
			const float worldScale = std::cbrt(std::abs(glm::determinant(glm::mat3(nodeWorld))));
			glm::vec3 localMin(std::numeric_limits<float>::max());
			glm::vec3 localMax(std::numeric_limits<float>::lowest());

			for (std::size_t level = 0; level < (skinLayout ? 1 : levelCount); ++level)
			{
				// All primitives when the mesh has no LOD table.
				std::uint32_t first = 0;
				std::uint32_t count = static_cast<std::uint32_t>(mesh->Primitives.size());
				float error = 0.0f;

				if (!mesh->Lods.empty())
				{
					const auto& lod = mesh->Lods[std::min(level, mesh->Lods.size() - 1)];
					first = std::min<std::uint32_t>(lod.FirstPrimitive, count);
					count = std::min<std::uint32_t>(lod.PrimitiveCount, count - first);
					error = lod.ScreenCoverage;
				}

				for (std::uint32_t p = first; p < first + count; ++p)
				{
					const auto& primitive = mesh->Primitives[p];

					if (primitive.IndexCount < 3 || static_cast<std::size_t>(primitive.FirstIndex) + primitive.IndexCount > indexCount)
					{
						continue;
					}

					Assets::AssetHandle<Assets::MaterialInstanceAsset> material;

					if (primitive.MaterialSlot < node.Materials.size())
					{
						material = node.Materials[primitive.MaterialSlot];
					}

					const std::uint64_t key = material.IsValid() ? material.GetId().Value : 0;
					Group& group = skinLayout ? skinGroups[{ nodeIndex, key }] : still[nodeIndex] ? groups[key] : nodeGroups[{ nodeIndex, key }];
					group.Material = material;

					if (level > 0 && group.Levels.size() < level)
					{
						group.Levels.resize(level);
					}

					std::vector<std::uint32_t>& indices = level == 0 ? group.Mesh.Indices : group.Levels[level - 1].Indices;

					if (level > 0)
					{
						group.Levels[level - 1].Error = std::max(group.Levels[level - 1].Error, error * (still[nodeIndex] ? worldScale : 1.0f));
					}

					auto& remap = remaps[key];

					if (skinLayout)
					{
						// Skinned vertices stay in bind (model) space; the joints place them.
						AppendPrimitive(group, indices, remap, *mesh, *layout, primitive, vertexCount, glm::mat4(1.0f), boundsMin, boundsMax,
							&*skinLayout, jointCount);
					}
					else if (still[nodeIndex])
					{
						AppendPrimitive(group, indices, remap, *mesh, *layout, primitive, vertexCount, nodeWorld, boundsMin, boundsMax);
					}
					else
					{
						AppendPrimitive(group, indices, remap, *mesh, *layout, primitive, vertexCount, glm::mat4(1.0f), localMin, localMax);
					}
				}
			}

			// Node space: the rest pose's corners count toward the bounds.
			for (int corner = 0; localMin.x <= localMax.x && corner < 8; ++corner)
			{
				const glm::vec3 local((corner & 1) ? localMax.x : localMin.x, (corner & 2) ? localMax.y : localMin.y,
					(corner & 4) ? localMax.z : localMin.z);
				const glm::vec3 placed = glm::vec3(nodeWorld * glm::vec4(local, 1.0f));
				boundsMin = glm::min(boundsMin, placed);
				boundsMax = glm::max(boundsMax, placed);
			}
		}

		if ((groups.empty() && nodeGroups.empty() && skinGroups.empty()) || boundsMin.x > boundsMax.x)
		{
			return nullptr;
		}

		result->BoundsMin = boundsMin;
		result->BoundsMax = boundsMax;
		std::map<std::uint64_t, std::size_t> materialIndices;
		std::uint32_t groupIndex = 0;

		const auto materialOf = [&](const Group& group)
		{
			const std::uint64_t key = group.Material.IsValid() ? group.Material.GetId().Value : 0;
			const auto [known, added] = materialIndices.try_emplace(key, result->Materials.size());

			if (!added)
			{
				return known->second;
			}

			PreparedModel::Material& made = result->Materials.emplace_back();
			made.Desc.Roughness = 1.0f;
			made.Desc.Metallic = 1.0f;

			if (const auto* material = group.Material.IsValid() ? assets.Resolve(group.Material) : nullptr)
			{
				made.File = GetMaterialFile(assets.GetDatabase().FindPath(group.Material.GetId()).value_or(std::string()));
				made.FromModel = true;
				ReadCookedMaterial(assets, *material, made.Desc);
			}

			if (made.Desc.Blend == Engine::MaterialBlend::Masked)
			{
				made.Desc.DoubleSided = true; // Foliage and fabric cards are seen from both sides.
			}

			return known->second;
		};

		const auto partOf = [&](Group& group, std::string partName)
		{
			PreparedModel::Part part;
			part.Name = std::move(partName);
			part.Triangles = static_cast<std::uint32_t>(group.Mesh.Indices.size() / 3);
			part.Material = materialOf(group);

			if (!group.HasTangents)
			{
				Engine::ProceduralMeshes::GenerateTangents(group.Mesh);
			}

			const auto low = group.Mesh.BoundsMin();
			const auto high = group.Mesh.BoundsMax();
			part.BoundsMin = { low[0], low[1], low[2] };
			part.BoundsMax = { high[0], high[1], high[2] };
			return part;
		};

		const auto keep = [&](PreparedModel::Part& part, Group& group)
		{
			part.Mesh = MakeMesh(group);

			if (preparation.KeepGeometry)
			{
				part.Geometry = std::make_shared<const Engine::ProceduralMeshes::MeshData>(std::move(group.Mesh));
			}
		};

		for (auto& [key, group] : groups)
		{
			auto partName = "/" + std::to_string(groupIndex++);

			if (group.Mesh.Indices.size() < 3)
			{
				continue;
			}

			auto part = partOf(group, std::move(partName));
			keep(part, group);
			result->Parts.push_back(std::move(part));
		}

		for (auto& [key, group] : nodeGroups)
		{
			auto partName = "/node" + std::to_string(key.first) + "/" + std::to_string(groupIndex++);

			if (group.Mesh.Indices.size() < 3)
			{
				continue;
			}

			auto part = partOf(group, std::move(partName));
			keep(part, group);
			part.Node = key.first;
			part.NodeName = model->Nodes[key.first].Name;
			part.Rest = worldOf(key.first, worldOf);
			result->Parts.push_back(std::move(part));
		}

		for (auto& [key, group] : skinGroups)
		{
			auto partName = "/skin" + std::to_string(key.first) + "/" + std::to_string(groupIndex++);

			if (group.Mesh.Indices.size() < 3 || group.Influences.size() != group.Mesh.Vertices.size())
			{
				continue;
			}

			auto part = partOf(group, std::move(partName));
			part.Skin = skinOf(model->Nodes[key.first]);
			part.NodeName = model->Nodes[key.first].Name;
			part.Skinned.Mesh = std::move(group.Mesh);
			part.Skinned.Influences = std::move(group.Influences);
			part.Skinned.JointCount = static_cast<std::uint32_t>(rig->Skins[part.Skin].Skeleton->GetJointCount());
			result->Parts.push_back(std::move(part));
		}

		if (!rig->Clips.empty() || !skinGroups.empty())
		{
			result->Rig = std::move(rig);
		}

		return result;
	}

	std::shared_ptr<PreparedModel> PrepareModel(
		std::span<const std::vector<std::byte>> cooked, const ModelPreparation& preparation, std::string& error)
	{
		const std::vector<std::span<const std::byte>> files(cooked.begin(), cooked.end());
		return PrepareModel(files, preparation, error);
	}

	std::shared_ptr<PreparedModel> PrepareModel(
		std::span<const std::span<const std::byte>> cooked, const ModelPreparation& preparation, std::string& error)
	{
		// An asset system of its own, on this thread. What outlives it is moved out below.
		Assets::AssetSystem assets;
		assets.Initialize();
		Assets::AssetId id;

		for (const auto& file : cooked)
		{
			const auto loaded = Assets::LoadSasset(assets, file, false);

			if (!loaded)
			{
				error = loaded.Error.Message;
				return nullptr;
			}

			id = loaded.Id;
		}

		auto model = id.IsValid() ? PrepareModel(assets, assets.Declare<Assets::ModelAsset>(id), "a model", preparation) : nullptr;

		if (!model)
		{
			error = "it has nothing to show";
			return nullptr;
		}

		std::map<std::uint64_t, std::size_t> pictures;

		for (auto& material : model->Materials)
		{
			const auto textures = TexturesOf(material.Desc);

			for (std::size_t i = 0; i < textures.size(); ++i)
			{
				const auto handle = std::exchange(*textures[i], {});
				Assets::TextureAsset* asset = handle.IsValid() && material.File.empty() ? assets.Resolve(handle) : nullptr;

				if (!asset)
				{
					continue;
				}

				const auto [known, added] = pictures.try_emplace(handle.GetId().Value, model->Pictures.size() + 1);

				if (added)
				{
					model->Pictures.push_back(std::move(*asset));
				}

				material.Pictures[i] = known->second;
			}
		}

		return model;
	}

	std::vector<std::string> GetModelMaterialFiles(std::span<const std::vector<std::byte>> cooked)
	{
		std::vector<std::string> files;

		for (const auto& file : cooked)
		{
			const auto parsed = Assets::ParseSasset(file, false);

			if (parsed && parsed.Metadata.Type == Assets::SassetAssetType::MaterialInstance)
			{
				if (auto name = GetMaterialFile(parsed.Metadata.LogicalPath); !name.empty())
				{
					files.push_back(std::move(name));
				}
			}
		}

		return files;
	}

	ImportedModel RegisterModel(Engine::RenderServices& render, PreparedModel& model, std::string_view name, const ModelPlacement& placement,
		const ModelMaterialSource& materialSource)
	{
		ImportedModel result;

		if (!render.HasRenderer())
		{
			return result;
		}

		const glm::vec3 boundsMin = model.BoundsMin;
		const glm::vec3 boundsMax = model.BoundsMax;

		// Placement: bottom center on Position, optional uniform scale to a target length.
		const glm::vec3 extent = boundsMax - boundsMin;
		const float longest = std::max(extent.x, extent.z);
		const float scale = placement.TargetLength > 0.0f && longest > 1e-6f ? placement.TargetLength / longest : 1.0f;
		const glm::vec3 pivot((boundsMin.x + boundsMax.x) * 0.5f, boundsMin.y, (boundsMin.z + boundsMax.z) * 0.5f);
		const glm::quat rotation = glm::angleAxis(glm::radians(placement.YawDegrees), glm::vec3(0, 1, 0));
		const glm::mat4 placeMatrix = glm::translate(glm::mat4(1.0f), placement.Position) * glm::mat4_cast(rotation) *
			glm::scale(glm::mat4(1.0f), glm::vec3(scale)) * glm::translate(glm::mat4(1.0f), -pivot);
		result.BoundsMin = glm::vec3(std::numeric_limits<float>::max());
		result.BoundsMax = glm::vec3(std::numeric_limits<float>::lowest());

		for (int corner = 0; corner < 8; ++corner)
		{
			const glm::vec3 local((corner & 1) ? boundsMax.x : boundsMin.x, (corner & 2) ? boundsMax.y : boundsMin.y,
				(corner & 4) ? boundsMax.z : boundsMin.z);
			const glm::vec3 placed = glm::vec3(placeMatrix * glm::vec4(local, 1.0f));
			result.BoundsMin = glm::min(result.BoundsMin, placed);
			result.BoundsMax = glm::max(result.BoundsMax, placed);
		}

		auto& meshes = *render.Meshes;
		auto& materials = *render.Materials;
		auto& residency = render.Renderer->GetResidency();
		std::unordered_set<std::uint64_t> requestedTextures;
		std::vector<MeshLibrary::TextureHandle> pictures;

		for (std::size_t i = 0; i < model.Pictures.size(); ++i)
		{
			const std::string pictureName = std::string(name) + "/picture" + std::to_string(i);
			auto handle = meshes.FindTexture(pictureName);
			pictures.push_back(handle.IsValid() ? handle : meshes.RegisterTexture(pictureName, std::move(model.Pictures[i])));
			requestedTextures.insert(pictures.back().GetId().Value);
		}

		std::vector<std::uint32_t> sets;

		for (auto& material : model.Materials)
		{
			if (!material.File.empty() && materialSource)
			{
				sets.push_back(materialSource(material.File));
				++result.Materials;
				continue;
			}

			const auto textures = TexturesOf(material.Desc);

			for (std::size_t i = 0; i < textures.size(); ++i)
			{
				if (material.Pictures[i] != 0)
				{
					*textures[i] = pictures[material.Pictures[i] - 1];
				}
				else if (textures[i]->IsValid() && requestedTextures.insert(textures[i]->GetId().Value).second)
				{
					residency.RequestTexture(*textures[i]);
				}
			}

			material.Desc.Name = std::string(name) + "/material" + std::to_string(sets.size());
			result.Materials += material.FromModel ? 1 : 0;
			sets.push_back(materials.GetOrCreate(material.Desc));
		}

		for (auto& source : model.Parts)
		{
			ImportedPart part;
			part.Name = std::string(name) + source.Name;
			part.NodeName = std::move(source.NodeName);
			part.MaterialSet = sets[source.Material];
			part.Rest = source.Rest;
			part.BoundsMin = source.BoundsMin;
			part.BoundsMax = source.BoundsMax;
			part.Geometry = std::move(source.Geometry);
			result.Triangles += source.Triangles;

			if (source.Skin != ImportedPart::None)
			{
				if (!render.Bridge || !render.Bridge->RegisterSkinnedMesh(part.Name, source.Skinned))
				{
					continue;
				}

				part.Skin = source.Skin;
				part.SkinnedMesh = part.Name;
				part.JointCount = static_cast<std::uint32_t>(source.Skinned.JointCount);
			}
			else
			{
				// Registered once; a scene reload reuses it.
				part.Mesh = meshes.Find(part.Name);
				part.Mesh = part.Mesh.IsValid() ? part.Mesh : meshes.Register(part.Name, std::move(source.Mesh));
				part.Node = source.Node;
			}

			result.Parts.push_back(std::move(part));
		}

		result.Textures = static_cast<std::uint32_t>(requestedTextures.size());
		result.Position = glm::vec3(placeMatrix[3]);
		result.Rotation = rotation;
		result.Scale = scale;
		result.Animations = std::move(model.Animations);
		result.Rig = std::move(model.Rig);
		return result;
	}

	ImportedModel SpawnCookedModel(Engine::Scene& scene, Engine::RenderServices& render, Assets::AssetSystem& assets,
		Assets::AssetHandle<Assets::ModelAsset> model, std::string_view name, const ModelPlacement& placement)
	{
		const auto prepared =
			render.HasRenderer() ? PrepareModel(assets, model, name, { .Skins = render.Bridge != nullptr }) : nullptr;

		if (!prepared)
		{
			return {};
		}

		ImportedModel result = RegisterModel(render, *prepared, name, placement);
		result.Entities = RespawnModel(scene, result, placement.Tags);
		return result;
	}

	std::vector<entt::entity> RespawnModel(Engine::Scene& scene, const ImportedModel& model, const std::vector<Engine::TagId>& tags)
	{
		std::vector<entt::entity> entities;
		entities.reserve(model.Parts.size());

		const glm::mat4 place = glm::translate(glm::mat4(1.0f), model.Position) * glm::mat4_cast(model.Rotation) *
			glm::scale(glm::mat4(1.0f), glm::vec3(model.Scale));

		for (const auto& part : model.Parts)
		{
			const entt::entity entity = scene.CreateEntity(part.Name);
			auto& transform =
				scene.AddComponent<Engine::Transform>(entity, Engine::Transform(model.Position, glm::vec3(model.Scale), model.Rotation));

			if (part.Skin != ImportedPart::None)
			{
				Engine::SkinnedMeshRenderer renderer;
				renderer.Mesh = part.SkinnedMesh;
				renderer.MaterialSet = part.MaterialSet;
				renderer.Palette.assign(part.JointCount, Swim::Animation::IdentityAffine);
				renderer.PoseRevision = 1;
				scene.AddComponent<Engine::SkinnedMeshRenderer>(entity, std::move(renderer));
			}
			else
			{
				Engine::MeshRenderer renderer;
				renderer.Parts.push_back({ part.Mesh, part.MaterialSet });
				renderer.Flags = Swim::Render::RenderObjectFlags::Default;

				if (part.Node == ImportedPart::None)
				{
					renderer.Flags = renderer.Flags | Swim::Render::RenderObjectFlags::Static;
				}
				else
				{
					SetTransform(transform, place * part.Rest);
				}

				scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
			}

			for (const auto tag : tags)
			{
				scene.AddTag(entity, tag);
			}

			entities.push_back(entity);
		}

		return entities;
	}

	bool PoseModel(Engine::Scene& scene, const ImportedModel& model, std::string_view animation, float time, bool loop)
	{
		ModelRig* rig = model.Rig.get();
		const ModelRig::Clip* clip = rig ? rig->Find(animation) : nullptr;

		if (!clip)
		{
			return false;
		}

		const float duration = clip->Data->GetDuration();
		float t = std::isfinite(time) ? time : 0.0f;

		if (duration <= 0.0f)
		{
			t = 0.0f;
		}
		else if (loop)
		{
			t = std::fmod(t, duration);
			t = t < 0.0f ? t + duration : t;
		}
		else
		{
			t = std::clamp(t, 0.0f, duration);
		}

		// Node parts: their nodes' local transforms sampled over the rest pose.
		std::vector<Assets::AssetTransform> local = rig->Rest;
		const auto& tracks = clip->Data->GetTracks();
		std::array<float, 4> value{};

		for (std::size_t i = 0; i < tracks.size(); ++i)
		{
			const std::uint32_t node = clip->Nodes[i];

			if (node == ImportedPart::None || node >= local.size())
			{
				continue;
			}

			const auto& track = tracks[i];
			const std::size_t count = track.Path == Assets::AnimationPath::Rotation ? 4 : 3;

			if (track.Components != count)
			{
				continue;
			}

			Swim::Animation::SampleTrack(track, t, std::span(value.data(), count));

			switch (track.Path)
			{
			case Assets::AnimationPath::Translation:
				std::copy_n(value.begin(), 3, local[node].Translation.begin());
				break;
			case Assets::AnimationPath::Rotation:
				local[node].Rotation = value;
				break;
			case Assets::AnimationPath::Scale:
				std::copy_n(value.begin(), 3, local[node].Scale.begin());
				break;
			default:
				break;
			}
		}

		std::vector<std::optional<glm::mat4>> world(local.size());
		const auto worldOf = [&](std::uint32_t node, auto&& self) -> glm::mat4
		{
			if (world[node])
			{
				return *world[node];
			}

			glm::mat4 matrix = ToMatrix(local[node]);
			const std::uint32_t parent = rig->Parents[node];

			if (parent != Assets::ModelNode::InvalidNode && parent < local.size() && parent != node)
			{
				matrix = self(parent, self) * matrix;
			}

			world[node] = matrix;
			return matrix;
		};

		// The model's current placement (hosts may move it between calls).
		const glm::mat4 place = glm::translate(glm::mat4(1.0f), model.Position) * glm::mat4_cast(model.Rotation) *
			glm::scale(glm::mat4(1.0f), glm::vec3(model.Scale));

		// Skins: each skeleton posed by the clip's joint tracks.
		std::vector<bool> posed(rig->Skins.size(), false);
		auto& registry = scene.GetRegistry();
		const std::uint64_t revision = ++rig->Revision;

		for (std::size_t i = 0; i < model.Parts.size() && i < model.Entities.size(); ++i)
		{
			const ImportedPart& part = model.Parts[i];
			const entt::entity entity = model.Entities[i];

			if (!registry.valid(entity))
			{
				continue;
			}

			if (part.Node != ImportedPart::None && part.Node < local.size())
			{
				if (auto* transform = registry.try_get<Engine::Transform>(entity))
				{
					SetTransform(*transform, place * worldOf(part.Node, worldOf));
				}
			}
			else if (part.Skin < rig->Skins.size())
			{
				auto& skin = rig->Skins[part.Skin];
				auto* renderer = registry.try_get<Engine::SkinnedMeshRenderer>(entity);

				if (!skin.Skeleton || !renderer)
				{
					continue;
				}

				if (auto* transform = registry.try_get<Engine::Transform>(entity))
				{
					SetTransform(*transform, place);
				}

				if (!posed[part.Skin])
				{
					Swim::Animation::AnimationPose pose = Swim::Animation::MakeRestPose(*skin.Skeleton);
					Swim::Animation::SampleClip(*clip->Data, clip->Skins[part.Skin], t, pose);
					skin.Instance->Update(pose);
					posed[part.Skin] = true;
				}

				const auto palette = skin.Instance->GetSkinningMatrices();
				renderer->Palette.assign(palette.begin(), palette.end());
				renderer->PoseRevision = revision;
			}
		}

		return true;
	}

	float ModelAnimationDuration(const ImportedModel& model, std::string_view animation)
	{
		const ModelRig::Clip* clip = model.Rig ? model.Rig->Find(animation) : nullptr;
		return clip ? clip->Data->GetDuration() : 0.0f;
	}

} // namespace Engine
