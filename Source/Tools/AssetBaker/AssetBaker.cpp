#include "Tools/AssetBaker/AssetBaker.h"

#include "Tools/AssetCompiler/JpegWriter.h"

#include "Engine/Assets/ContentHash.h"
#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Tools/AssetCompiler/GlbWriter.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <system_error>

namespace Swim::AssetBaker
{

	namespace
	{

		using namespace AssetCompiler;

		std::string ToUtf8(const std::filesystem::path& path)
		{
			const auto text = path.generic_u8string();
			return { text.begin(), text.end() };
		}

		std::filesystem::path FromUtf8(std::string_view text)
		{
			return std::filesystem::path(std::u8string(text.begin(), text.end()));
		}

		std::array<float, 16> ToArray(const glm::mat4& matrix)
		{
			std::array<float, 16> out{};

			for (int column = 0; column < 4; ++column)
			{
				for (int row = 0; row < 4; ++row)
				{
					out[static_cast<std::size_t>(column * 4 + row)] = matrix[column][row];
				}
			}

			return out;
		}

		glm::mat4 LocalOf(const SourceNode& node)
		{
			const auto& at = node.LocalTransform;
			const glm::quat turn(at.Rotation[3], at.Rotation[0], at.Rotation[1], at.Rotation[2]);
			return glm::translate(glm::mat4(1.0f), glm::vec3(at.Translation[0], at.Translation[1], at.Translation[2])) * glm::mat4_cast(turn) *
				glm::scale(glm::mat4(1.0f), glm::vec3(at.Scale[0], at.Scale[1], at.Scale[2]));
		}

		// The importer makes missing tangents itself, so a file only holds the ones that differ.
		bool NeedsTangents(const Engine::ProceduralMeshes::MeshData& mesh)
		{
			auto made = mesh;
			Engine::ProceduralMeshes::GenerateTangents(made);

			for (std::size_t i = 0; i < made.Vertices.size(); ++i)
			{
				const auto& a = made.Vertices[i].Tangent;
				const auto& b = mesh.Vertices[i].Tangent;

				if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] < 0.999f || a[3] * b[3] < 0.0f)
				{
					return true;
				}
			}

			return false;
		}

		SourcePrimitive ToPart(const Engine::ProceduralMeshes::MeshData& mesh, std::uint32_t material)
		{
			SourcePrimitive part;
			part.Indices = mesh.Indices;
			part.MaterialIndex = material == None ? std::nullopt : std::optional(material);
			part.Vertices.reserve(mesh.Vertices.size());
			const bool tangents = NeedsTangents(mesh);

			for (const auto& from : mesh.Vertices)
			{
				SourceVertex vertex;
				vertex.Position = from.Position;
				vertex.Normal = from.Normal;
				vertex.Tangent = from.Tangent;
				vertex.TexCoord0 = from.TexCoord0;
				vertex.HasNormal = vertex.HasTexCoord0 = true;
				vertex.HasTangent = tangents;
				part.Vertices.push_back(vertex);
			}

			return part;
		}

		std::vector<std::byte> ToBytes(std::string_view text)
		{
			const auto bytes = std::as_bytes(std::span(text));
			return { bytes.begin(), bytes.end() };
		}

		std::optional<std::vector<std::byte>> ReadFile(const std::filesystem::path& path)
		{
			std::ifstream file(path, std::ios::binary | std::ios::ate);

			if (!file)
			{
				return std::nullopt;
			}

			std::vector<std::byte> bytes(static_cast<std::size_t>(file.tellg()));
			file.seekg(0);
			file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			return file || bytes.empty() ? std::optional(std::move(bytes)) : std::nullopt;
		}

		// By way of another file beside it, so that nobody reads half of one.
		void WriteFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
		{
			std::filesystem::create_directories(path.parent_path());
			auto beside = path;
			beside += ".new";
			{
				std::ofstream file(beside, std::ios::binary | std::ios::trunc);
				file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
				file.close();

				if (!file)
				{
					throw std::runtime_error("the file cannot be written");
				}
			}

			std::filesystem::rename(beside, path);
		}

		bool Matches(std::string_view pattern, std::string_view text)
		{
			if (pattern.empty() || text.empty())
			{
				return text.empty() && pattern.find_first_not_of('*') == std::string_view::npos;
			}

			if (pattern.front() == '*')
			{
				return Matches(pattern.substr(1), text) || Matches(pattern, text.substr(1));
			}

			return (pattern.front() == '?' || pattern.front() == text.front()) && Matches(pattern.substr(1), text.substr(1));
		}

		void Put(std::vector<std::byte>& out, std::uint32_t value, int bytes)
		{
			for (int i = 0; i < bytes; ++i)
			{
				out.push_back(static_cast<std::byte>(value >> (i * 8)));
			}
		}

	} // namespace

	// --- Models -------------------------------------------------------------------------

	std::uint32_t ModelBuilder::AddMaterial(std::string name, const glm::vec4& color, float metallic, float roughness, const glm::vec3& emissive)
	{
		SourceMaterial material;
		material.Name = std::move(name);
		material.BaseColorFactor = { color.r, color.g, color.b, color.a };
		material.MetallicFactor = metallic;
		material.RoughnessFactor = roughness;
		material.EmissiveFactor = { emissive.r, emissive.g, emissive.b };
		material.AlphaMode = color.a < 1.0f ? SourceAlphaMode::Blend : SourceAlphaMode::Opaque;
		model.Materials.push_back(std::move(material));
		return static_cast<std::uint32_t>(model.Materials.size() - 1);
	}

	SourceMaterial& ModelBuilder::GetMaterial(std::uint32_t material) { return model.Materials.at(material); }

	std::uint32_t ModelBuilder::AddTexture(std::string name, const Tooling::Image& image, bool repeat)
	{
		const auto png = Tooling::EncodePng(image);

		if (png.empty())
		{
			throw std::invalid_argument("the picture \"" + name + "\" is empty");
		}

		const auto bytes = std::as_bytes(std::span(png));
		const SourceWrap wrap = repeat ? SourceWrap::Repeat : SourceWrap::ClampToEdge;
		SourceSampler sampler;
		sampler.MagFilter = SourceFilter::Linear;
		sampler.MinFilter = SourceFilter::LinearMipmapLinear;
		sampler.WrapU = sampler.WrapV = wrap;
		const auto same = std::find_if(model.Samplers.begin(), model.Samplers.end(), [wrap](const SourceSampler& one) { return one.WrapU == wrap; });
		const auto samplerAt = static_cast<std::uint32_t>(same - model.Samplers.begin());

		if (same == model.Samplers.end())
		{
			model.Samplers.push_back(sampler);
		}

		model.Images.push_back({ name, SourceImageMimeType::Png, {}, { bytes.begin(), bytes.end() } });
		model.Textures.push_back({ std::move(name), static_cast<std::uint32_t>(model.Images.size() - 1), samplerAt });
		return static_cast<std::uint32_t>(model.Textures.size() - 1);
	}

	std::uint32_t ModelBuilder::AddMesh(std::string name, const Engine::ProceduralMeshes::MeshData& mesh, std::uint32_t material)
	{
		model.Meshes.push_back({ std::move(name), { ToPart(mesh, material) }, {} });
		return static_cast<std::uint32_t>(model.Meshes.size() - 1);
	}

	std::uint32_t ModelBuilder::AddMesh(std::string name, const Engine::ProceduralMeshes::SkinnedMeshData& mesh, std::uint32_t material)
	{
		SourcePrimitive part = ToPart(mesh.Mesh, material);

		if (mesh.Influences.size() != part.Vertices.size())
		{
			throw std::invalid_argument("the mesh \"" + name + "\" does not say for every vertex which joints move it");
		}

		for (std::size_t i = 0; i < part.Vertices.size(); ++i)
		{
			part.Vertices[i].Joints = mesh.Influences[i].Joints;
			part.Vertices[i].Weights = mesh.Influences[i].Weights;
			part.Vertices[i].HasSkin = true;
		}

		model.Meshes.push_back({ std::move(name), { std::move(part) }, {} });
		return static_cast<std::uint32_t>(model.Meshes.size() - 1);
	}

	void ModelBuilder::AddPart(std::uint32_t mesh, const Engine::ProceduralMeshes::MeshData& part, std::uint32_t material)
	{
		model.Meshes.at(mesh).Primitives.push_back(ToPart(part, material));
	}

	std::uint32_t ModelBuilder::AddNode(std::string name, std::uint32_t mesh, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale,
		std::uint32_t parent)
	{
		SourceNode node;
		node.Name = std::move(name);
		node.Parent = parent == None ? SourceNode::InvalidNode : parent;
		node.MeshIndex = mesh == None ? std::nullopt : std::optional(mesh);
		node.LocalTransform.Translation = { position.x, position.y, position.z };
		node.LocalTransform.Rotation = { rotation.x, rotation.y, rotation.z, rotation.w };
		node.LocalTransform.Scale = { scale.x, scale.y, scale.z };
		model.Nodes.push_back(std::move(node));
		return static_cast<std::uint32_t>(model.Nodes.size() - 1);
	}

	std::uint32_t ModelBuilder::AddSkin(std::string name, std::vector<std::uint32_t> joints)
	{
		SourceSkin skin;
		skin.Name = std::move(name);

		for (const std::uint32_t joint : joints)
		{
			glm::mat4 world(1.0f);

			for (std::uint32_t at = joint; at != SourceNode::InvalidNode; at = model.Nodes.at(at).Parent)
			{
				world = LocalOf(model.Nodes.at(at)) * world;
			}

			skin.InverseBindMatrices.push_back(ToArray(glm::inverse(world)));
		}

		skin.Joints = std::move(joints);
		model.Skins.push_back(std::move(skin));
		return static_cast<std::uint32_t>(model.Skins.size() - 1);
	}

	void ModelBuilder::SetSkin(std::uint32_t node, std::uint32_t skin) { model.Nodes.at(node).SkinIndex = skin; }

	void ModelBuilder::AddAnimation(std::string name, const std::vector<float>& times, const std::vector<Turn>& turns, const std::vector<Move>& moves)
	{
		SourceAnimation animation;
		animation.Name = std::move(name);
		const auto channel = [&](std::uint32_t node, Swim::Assets::AnimationPath path, std::uint32_t components, std::size_t keys) -> std::vector<float>&
		{
			if (keys != times.size())
			{
				throw std::invalid_argument("the animation \"" + animation.Name + "\" has another number of keys than times");
			}

			SourceAnimationChannel& out = animation.Channels.emplace_back();
			out.Node = node;
			out.Path = path;
			out.Components = components;
			out.Times = times;
			return out.Values;
		};

		for (const Turn& turn : turns)
		{
			auto& values = channel(turn.Node, Swim::Assets::AnimationPath::Rotation, 4, turn.Keys.size());

			for (const glm::quat& key : turn.Keys)
			{
				values.insert(values.end(), { key.x, key.y, key.z, key.w });
			}
		}

		for (const Move& move : moves)
		{
			auto& values = channel(move.Node, Swim::Assets::AnimationPath::Translation, 3, move.Keys.size());

			for (const glm::vec3& key : move.Keys)
			{
				values.insert(values.end(), { key.x, key.y, key.z });
			}
		}

		model.Animations.push_back(std::move(animation));
	}

	// --- Sounds -------------------------------------------------------------------------

	std::vector<std::byte> WriteWav(const Sound& sound)
	{
		if (sound.Channels == 0 || sound.Rate == 0 || sound.Samples.size() % sound.Channels != 0)
		{
			throw std::invalid_argument("the sound has no channels, no rate or a cut-off end");
		}

		const auto size = static_cast<std::uint32_t>(sound.Samples.size() * 2);
		std::vector<std::byte> out = ToBytes("RIFF");
		out.reserve(44 + size);
		const auto text = [&out](std::string_view word)
		{
			const auto bytes = std::as_bytes(std::span(word));
			out.insert(out.end(), bytes.begin(), bytes.end());
		};
		Put(out, 36 + size, 4);
		text("WAVEfmt ");
		Put(out, 16, 4);
		Put(out, 1, 2); // Plain numbers.
		Put(out, sound.Channels, 2);
		Put(out, sound.Rate, 4);
		Put(out, sound.Rate * sound.Channels * 2, 4);
		Put(out, sound.Channels * 2, 2);
		Put(out, 16, 2);
		text("data");
		Put(out, size, 4);

		for (const float sample : sound.Samples)
		{
			const float held = std::isfinite(sample) ? std::clamp(sample, -1.0f, 1.0f) : 0.0f;
			Put(out, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(held * 32767.0f))), 2);
		}

		return out;
	}

	// --- Baking -------------------------------------------------------------------------

	void Baker::AddModel(std::string path, std::function<void(ModelBuilder&)> make)
	{
		AddFile(std::move(path),
			[make = std::move(make)]
			{
				ModelBuilder model;
				make(model);
				GlbWriteResult written = WriteGlb(model.GetModel(), { .Compress = model.IsCompressed() });

				if (!written)
				{
					throw std::runtime_error(written.Error);
				}

				return std::move(written.Bytes);
			});
	}

	namespace
	{

		// The model of one node and all that hangs on it, with only what it uses.
		AssetCompiler::IntermediateModel TakeOut(const AssetCompiler::IntermediateModel& all, std::uint32_t root)
		{
			using namespace AssetCompiler;
			IntermediateModel one;
			std::map<std::uint32_t, std::uint32_t> nodes;
			std::map<std::uint32_t, std::uint32_t> meshes;
			std::map<std::uint32_t, std::uint32_t> materials;
			std::map<std::uint32_t, std::uint32_t> textures;
			std::map<std::uint32_t, std::uint32_t> images;
			std::map<std::uint32_t, std::uint32_t> samplers;
			const auto copy = [](std::optional<std::uint32_t>& index, auto& known, const auto& from, auto& to, const auto& then)
			{
				if (!index)
				{
					return;
				}

				const auto [found, added] = known.try_emplace(*index, static_cast<std::uint32_t>(to.size()));

				if (added)
				{
					auto item = from.at(*index);
					then(item);
					found->second = static_cast<std::uint32_t>(to.size());
					to.push_back(std::move(item));
				}

				index = found->second;
			};
			const auto nothing = [](auto&) {};
			const auto texture = [&](std::optional<std::uint32_t>& index)
			{
				copy(index, textures, all.Textures, one.Textures,
					[&](SourceTexture& item)
					{
						copy(item.ImageIndex, images, all.Images, one.Images, nothing);
						copy(item.SamplerIndex, samplers, all.Samplers, one.Samplers, nothing);
					});
			};

			// Whoever holds others stands before them.
			for (std::uint32_t i = 0; i < all.Nodes.size(); ++i)
			{
				SourceNode node = all.Nodes[i];

				if (i != root && !nodes.contains(node.Parent))
				{
					continue;
				}

				if (node.SkinIndex)
				{
					throw std::runtime_error(all.Nodes[root].Name + " has a skeleton: such a model needs a file of its own (AddModel)");
				}

				node.Parent = i == root ? SourceNode::InvalidNode : nodes.at(node.Parent);
				copy(node.MeshIndex, meshes, all.Meshes, one.Meshes,
					[&](SourceMesh& mesh)
					{
						for (SourcePrimitive& part : mesh.Primitives)
						{
							copy(part.MaterialIndex, materials, all.Materials, one.Materials,
								[&](SourceMaterial& material)
								{
									texture(material.BaseColorTexture);
									texture(material.MetallicRoughnessTexture);
									texture(material.NormalTexture);
									texture(material.OcclusionTexture);
									texture(material.EmissiveTexture);
								});
						}
					});
				nodes[i] = static_cast<std::uint32_t>(one.Nodes.size());
				one.Nodes.push_back(std::move(node));
			}

			one.Roots = { 0 };
			return one;
		}

		std::vector<std::byte> WriteOrThrow(const AssetCompiler::IntermediateModel& model, bool compress)
		{
			GlbWriteResult written = WriteGlb(model, { .Compress = compress });

			if (!written)
			{
				throw std::runtime_error(written.Error);
			}

			return std::move(written.Bytes);
		}

	} // namespace

	void Baker::AddModelFolder(std::string folder, std::function<void(ModelBuilder&)> make)
	{
		if (!folders.emplace(std::move(folder), std::move(make)).second)
		{
			throw std::invalid_argument("A folder of models is baked twice");
		}
	}

	void Baker::OpenFolders(const std::vector<std::string>& only) const
	{
		struct Open
		{
			std::string Folder;
			std::function<void(ModelBuilder&)> Make;
			std::shared_ptr<ModelBuilder> Model = std::make_shared<ModelBuilder>();
			std::string Error;
		};

		std::vector<Open> all;

		for (auto at = folders.begin(); at != folders.end();)
		{
			// Whether a pattern can mean anything in there: compared as far as it is plain text.
			const std::string inside = at->first + "/";
			const bool wanted = only.empty() || std::any_of(only.begin(), only.end(),
				[&inside](const std::string& pattern)
				{
					const std::string plain = pattern.substr(0, pattern.find_first_of("*?"));
					const std::size_t same = std::min(plain.size(), inside.size());
					return plain.compare(0, same, inside, 0, same) == 0 && (plain.size() != pattern.size() || plain.size() > inside.size());
				});

			if (!wanted)
			{
				++at;
				continue;
			}

			all.push_back({ at->first, at->second });
			at = folders.erase(at);
		}

		Jobs::ForEachTask(static_cast<int>(all.size()),
			[&](int task)
			{
				Open& one = all[static_cast<std::size_t>(task)];

				try
				{
					one.Make(*one.Model);
				}
				catch (const std::exception& failure)
				{
					one.Error = failure.what();
				}
			});

		for (const Open& one : all)
		{
			if (!one.Error.empty())
			{
				throw std::runtime_error(one.Folder + ": " + one.Error);
			}

			opened.push_back(one.Folder + "/");
			const auto& nodes = one.Model->GetModel().Nodes;

			for (std::uint32_t i = 0; i < nodes.size(); ++i)
			{
				if (nodes[i].Parent != AssetCompiler::SourceNode::InvalidNode)
				{
					continue;
				}

				std::string name = nodes[i].Name;
				std::replace_if(name.begin(), name.end(), [](char letter) { return std::string_view("<>:\"/\\|?*").find(letter) != std::string_view::npos; }, '_');
				const std::string path = one.Folder + "/" + name + ".glb";

				if (name.empty() || !items.emplace(path, [model = one.Model, i] { return WriteOrThrow(TakeOut(model->GetModel(), i), model->IsCompressed()); }).second)
				{
					throw std::invalid_argument("Assets/" + path + " is baked twice, or has no name");
				}
			}
		}
	}

	void Baker::AddPicture(std::string path, std::function<Tooling::Image()> make)
	{
		AddFile(std::move(path),
			[make = std::move(make)]
			{
				const auto png = Tooling::EncodePng(make());

				if (png.empty())
				{
					throw std::runtime_error("the picture is empty");
				}

				const auto bytes = std::as_bytes(std::span(png));
				return std::vector<std::byte>(bytes.begin(), bytes.end());
			});
	}

	void Baker::AddPhoto(std::string path, std::function<Tooling::Image()> make, int quality)
	{
		AddFile(std::move(path),
			[make = std::move(make), quality]
			{
				auto bytes = AssetCompiler::EncodeJpeg(make(), quality);

				if (bytes.empty())
				{
					throw std::runtime_error("the picture is empty");
				}

				return bytes;
			});
	}

	void Baker::AddSound(std::string path, std::function<Sound()> make)
	{
		AddFile(std::move(path), [make = std::move(make)] { return WriteWav(make()); });
	}

	void Baker::AddText(std::string path, std::function<std::string()> make)
	{
		AddFile(std::move(path), [make = std::move(make)] { return ToBytes(make()); });
	}

	void Baker::AddFile(std::string path, std::function<std::vector<std::byte>()> make)
	{
		const auto file = FromUtf8(path).lexically_normal();

		if (path.empty() || file.is_absolute() || file.has_root_name() || *file.begin() == "..")
		{
			throw std::invalid_argument("\"" + path + "\" is no path in the Assets folder");
		}

		if (!items.emplace(ToUtf8(file), std::move(make)).second)
		{
			throw std::invalid_argument("Assets/" + path + " is baked twice");
		}
	}

	std::vector<std::string> Baker::GetPaths() const
	{
		OpenFolders({});
		std::vector<std::string> paths;

		for (const auto& [path, make] : items)
		{
			paths.push_back(path);
		}

		return paths;
	}

	std::map<std::string, std::string> Baker::ReadRecord() const
	{
		std::map<std::string, std::string> hashes;
		const auto bytes = ReadFile(record);

		if (!bytes)
		{
			return hashes;
		}

		std::string error;
		const auto json = Tooling::Json::TryParse({ reinterpret_cast<const char*>(bytes->data()), bytes->size() }, &error);

		if (!json)
		{
			throw std::runtime_error(ToUtf8(record) + " cannot be read: " + error);
		}

		for (const auto& [path, hash] : json->GetObject())
		{
			hashes[path] = hash.AsString();
		}

		return hashes;
	}

	std::vector<std::string> Baker::GetLeftOver() const
	{
		OpenFolders({});
		std::vector<std::string> left;

		for (const auto& [path, hash] : ReadRecord())
		{
			if (!items.contains(path))
			{
				left.push_back(path);
			}
		}

		return left;
	}

	std::vector<BakeResult> Baker::Run(const BakeOptions& options)
	{
		OpenFolders(options.Only);
		auto hashes = ReadRecord();
		std::vector<const std::pair<const std::string, std::function<std::vector<std::byte>()>>*> wanted;

		for (const auto& item : items)
		{
			if (options.Only.empty() || std::any_of(options.Only.begin(), options.Only.end(), [&item](const std::string& one) { return Matches(one, item.first); }))
			{
				wanted.push_back(&item);
			}
		}

		std::vector<BakeResult> results(wanted.size());
		std::vector<std::string> made(wanted.size());
		std::mutex reporting;
		Jobs::ForEachTask(static_cast<int>(wanted.size()),
			[&](int task)
			{
				const auto at = static_cast<std::size_t>(task);
				BakeResult& result = results[at];
				result.Path = wanted[at]->first;

				try
				{
					const auto file = assets / FromUtf8(result.Path);
					const auto before = ReadFile(file);
					const auto known = hashes.find(result.Path);
					const std::string there = before ? Assets::ComputeContentHash(*before).ToHex() : std::string();

					// Nothing to work out when it would not be written anyway.
					if (before && !options.Overwrite && (known == hashes.end() || known->second != there))
					{
						result.State = BakeState::Kept;
						result.Bytes = before->size();
					}
					else
					{
						const auto bytes = wanted[at]->second();
						const std::string hash = Assets::ComputeContentHash(bytes).ToHex();
						result.Bytes = bytes.size();
						result.State = hash == there ? BakeState::Same : BakeState::Written;

						if (result.State == BakeState::Written && !options.Check)
						{
							WriteFile(file, bytes);
						}

						made[at] = hash;
					}
				}
				catch (const std::exception& failure)
				{
					result.State = BakeState::Failed;
					result.Error = failure.what();
				}

				if (options.Report)
				{
					const std::scoped_lock lock(reporting);
					options.Report(result);
				}
			});

		if (!options.Check)
		{
			// What a folder had and is not made any more, as long as it is ours.
			std::erase_if(hashes,
				[&](const auto& entry)
				{
					if (items.contains(entry.first) || std::none_of(opened.begin(), opened.end(), [&](const std::string& folder) { return entry.first.starts_with(folder) && entry.first.find('/', folder.size()) == std::string::npos; }))
					{
						return false;
					}

					const auto file = assets / FromUtf8(entry.first);

					if (const auto there = ReadFile(file); there && Assets::ComputeContentHash(*there).ToHex() == entry.second)
					{
						std::error_code ignored;
						std::filesystem::remove(file, ignored);
					}

					return true;
				});
			auto json = Tooling::Json::MakeObject();

			for (std::size_t i = 0; i < results.size(); ++i)
			{
				if (!made[i].empty())
				{
					hashes[results[i].Path] = made[i];
				}
			}

			for (const auto& [path, hash] : hashes)
			{
				json[path] = hash;
			}

			const auto text = ToBytes(json.Dump(1) + "\n");

			if (const auto before = ReadFile(record); !before || *before != text)
			{
				WriteFile(record, text);
			}
		}

		return results;
	}

	int RunBaker(int argc, char** argv, const std::filesystem::path& project, void (*bake)(Baker&))
	{
		BakeOptions options;
		bool list = false;

		for (int i = 1; i < argc; ++i)
		{
			const std::string_view word = argv[i];

			if (word == "--list")
			{
				list = true;
			}
			else if (word == "--check")
			{
				options.Check = true;
			}
			else if (word == "--overwrite")
			{
				options.Overwrite = true;
			}
			else if (word.starts_with("-"))
			{
				std::printf("Makes the project's baked assets.\n\n"
							"  [path...]    Only these, * and ? stand for anything: \"Models/City/*\"\n"
							"  --list       Names them all\n"
							"  --check      Writes nothing; says what is not as it would be baked\n"
							"  --overwrite  Also files that were changed by hand since\n");
				return word == "--help" ? 0 : 2;
			}
			else
			{
				options.Only.emplace_back(word.starts_with("Assets/") ? word.substr(7) : word);
			}
		}

		try
		{
			Baker baker(project / "Assets", project / "Tools" / "Bake" / "Baked.json");
			bake(baker);

			if (list)
			{
				for (const std::string& path : baker.GetPaths())
				{
					std::printf("%s\n", path.c_str());
				}

				return 0;
			}

			options.Report = [&options](const BakeResult& result)
			{
				if (result.State != BakeState::Same)
				{
					std::printf("%s  %s%s%s\n",
						result.State == BakeState::Failed	  ? "FAILED "
							: result.State == BakeState::Kept ? "kept   "
							: options.Check					  ? "differs"
															  : "written",
						result.Path.c_str(), result.State == BakeState::Kept ? "  (changed by hand; --overwrite makes it anew)" : result.Error.empty() ? "" : ": ",
						result.Error.c_str());
					std::fflush(stdout);
				}
			};
			std::array<int, 4> counts{};
			const auto results = baker.Run(options);

			for (const BakeResult& result : results)
			{
				++counts[static_cast<std::size_t>(result.State)];
			}

			for (const std::string& path : baker.GetLeftOver())
			{
				std::printf("left     %s  (nothing bakes it any more)\n", path.c_str());
			}

			std::printf("%zu assets: %d the same, %d %s, %d kept, %d failed\n", results.size(), counts[0], counts[1], options.Check ? "different" : "written", counts[2],
				counts[3]);

			if (results.empty() && !options.Only.empty())
			{
				std::printf("No baked asset has such a path. --list names them.\n");
				return 1;
			}

			return counts[3] || (options.Check && counts[1]) ? 1 : 0;
		}
		catch (const std::exception& failure)
		{
			std::printf("FAILED   %s\n", failure.what());
			return 1;
		}
	}

} // namespace Swim::AssetBaker
