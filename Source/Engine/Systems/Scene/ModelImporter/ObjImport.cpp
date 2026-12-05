#include "Engine/Systems/Scene/ModelImporter/ObjImport.h"

#include "Engine/Systems/Tooling/Json.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace Engine
{

	namespace
	{

		namespace fs = std::filesystem;
		using Swim::Tooling::Json;

		struct ObjMaterial
		{
			std::array<float, 4> Color{ 1.0f, 1.0f, 1.0f, 1.0f };
			std::string Texture; // File name, copied beside the glTF.
		};

		struct Primitive
		{
			std::string Material;
			std::vector<float> Positions;
			std::vector<float> Normals;
			std::vector<float> Uvs;
			std::vector<std::uint32_t> Indices;
			std::map<std::array<int, 3>, std::uint32_t> Vertices; // (v, vt, vn) -> index; vn -1: flat.
		};

		void Fail(std::string* error, std::string message)
		{
			if (error)
			{
				*error = std::move(message);
			}
		}

		// The rest of a line after its keyword, trimmed (file names may hold spaces).
		std::string Rest(std::istringstream& line)
		{
			std::string rest;
			std::getline(line, rest);
			const auto first = rest.find_first_not_of(" \t");
			const auto last = rest.find_last_not_of(" \t\r");
			return first == std::string::npos ? std::string() : rest.substr(first, last - first + 1);
		}

		void ReadMaterials(const fs::path& file, std::map<std::string, ObjMaterial>& materials)
		{
			std::ifstream in(file);
			ObjMaterial* current = nullptr;

			for (std::string text; std::getline(in, text);)
			{
				std::istringstream line(text);
				std::string key;
				line >> key;

				if (key == "newmtl")
				{
					current = &materials[Rest(line)];
				}
				else if (!current)
				{
					continue;
				}
				else if (key == "Kd")
				{
					line >> current->Color[0] >> current->Color[1] >> current->Color[2];
				}
				else if (key == "d")
				{
					line >> current->Color[3];
				}
				else if (key == "Tr")
				{
					float tr = 0.0f;
					line >> tr;
					current->Color[3] = 1.0f - tr;
				}
				else if (key == "map_Kd")
				{
					// Options (-s, -o...) come before the file name; the name is last.
					std::string rest = Rest(line);

					while (!rest.empty() && rest[0] == '-')
					{
						std::istringstream options(rest);
						std::string flag;
						options >> flag;
						const int args = flag == "-o" || flag == "-s" || flag == "-t" ? 3 : 1;

						for (int i = 0; i < args; ++i)
						{
							std::string skipped;
							options >> skipped;
						}

						rest = Rest(options);
					}

					current->Texture = rest;
				}
			}
		}

		Json Accessor(Json& views, Json& accessors, std::vector<std::uint8_t>& bin, const void* data, std::size_t bytes, std::size_t count,
			const char* type, int component, bool indices)
		{
			while (bin.size() % 4 != 0)
			{
				bin.push_back(0);
			}

			Json view = Json::MakeObject();
			view["buffer"] = 0;
			view["byteOffset"] = static_cast<std::uint64_t>(bin.size());
			view["byteLength"] = static_cast<std::uint64_t>(bytes);
			view["target"] = indices ? 34963 : 34962;
			const auto* p = static_cast<const std::uint8_t*>(data);
			bin.insert(bin.end(), p, p + bytes);
			views.Push(std::move(view));
			Json accessor = Json::MakeObject();
			accessor["bufferView"] = static_cast<std::uint64_t>(views.Size() - 1);
			accessor["componentType"] = component;
			accessor["count"] = static_cast<std::uint64_t>(count);
			accessor["type"] = type;
			accessors.Push(accessor);
			return Json(static_cast<std::uint64_t>(accessors.Size() - 1));
		}

	} // namespace

	bool ConvertObjToGltf(const fs::path& obj, const fs::path& gltf, std::string* error)
	{
		std::ifstream in(obj);

		if (!in)
		{
			Fail(error, "cannot read " + obj.string());
			return false;
		}

		std::vector<glm::vec3> positions;
		std::vector<glm::vec3> normals;
		std::vector<glm::vec2> uvs;
		std::map<std::string, ObjMaterial> materials;
		std::vector<Primitive> primitives(1);
		std::size_t lineNumber = 0;

		const auto resolve = [](int index, std::size_t size)
		{
			return index < 0 ? static_cast<int>(size) + index : index - 1;
		};

		for (std::string text; std::getline(in, text);)
		{
			++lineNumber;
			std::istringstream line(text);
			std::string key;
			line >> key;

			if (key == "v")
			{
				glm::vec3 v{};
				line >> v.x >> v.y >> v.z;
				positions.push_back(v);
			}
			else if (key == "vn")
			{
				glm::vec3 n{};
				line >> n.x >> n.y >> n.z;
				normals.push_back(n);
			}
			else if (key == "vt")
			{
				glm::vec2 t{};
				line >> t.x >> t.y;
				uvs.push_back(t);
			}
			else if (key == "mtllib")
			{
				ReadMaterials(obj.parent_path() / Rest(line), materials);
			}
			else if (key == "usemtl")
			{
				const std::string name = Rest(line);
				auto it = std::find_if(primitives.begin(), primitives.end(),
					[&](const Primitive& p)
					{
						return p.Material == name;
					});

				if (it == primitives.end())
				{
					primitives.push_back({});
					primitives.back().Material = name;
					it = std::prev(primitives.end());
				}

				// The current primitive goes last so faces land in it.
				std::rotate(it, it + 1, primitives.end());
			}
			else if (key == "f")
			{
				std::vector<std::array<int, 3>> corners;

				for (std::string corner; line >> corner;)
				{
					std::array<int, 3> c{ -1, -1, -1 };
					const char* at = corner.c_str();

					for (int part = 0; part < 3 && *at; ++part)
					{
						if (*at != '/')
						{
							char* end = nullptr;
							const long value = std::strtol(at, &end, 10);
							const std::size_t size = part == 0 ? positions.size() : part == 1 ? uvs.size() : normals.size();
							c[part] = resolve(static_cast<int>(value), size);
							at = end;
						}

						if (*at == '/')
						{
							++at;
						}
					}

					if (c[0] < 0 || c[0] >= static_cast<int>(positions.size()) || c[1] >= static_cast<int>(uvs.size()) ||
						c[2] >= static_cast<int>(normals.size()))
					{
						Fail(error, obj.filename().string() + ":" + std::to_string(lineNumber) + ": a face index is out of range");
						return false;
					}

					corners.push_back(c);
				}

				if (corners.size() < 3)
				{
					continue;
				}

				Primitive& primitive = primitives.back();
				const glm::vec3 flat = glm::normalize(
					glm::cross(positions[corners[1][0]] - positions[corners[0][0]], positions[corners[2][0]] - positions[corners[0][0]]) +
					glm::vec3(0.0f, 0.0f, 1e-12f));

				const auto vertex = [&](std::array<int, 3> c) -> std::uint32_t
				{
					// Flat-shaded corners are never shared between faces.
					const auto key = c[2] < 0 ? std::array<int, 3>{ c[0], c[1], -2 - static_cast<int>(primitive.Indices.size()) } : c;

					if (const auto found = primitive.Vertices.find(key); found != primitive.Vertices.end())
					{
						return found->second;
					}

					const glm::vec3 p = positions[c[0]];
					const glm::vec3 n = c[2] >= 0 ? normals[c[2]] : flat;
					const glm::vec2 t = c[1] >= 0 ? uvs[c[1]] : glm::vec2(0.0f);
					primitive.Positions.insert(primitive.Positions.end(), { p.x, p.y, p.z });
					primitive.Normals.insert(primitive.Normals.end(), { n.x, n.y, n.z });
					primitive.Uvs.insert(primitive.Uvs.end(), { t.x, 1.0f - t.y });
					const auto index = static_cast<std::uint32_t>(primitive.Positions.size() / 3 - 1);
					primitive.Vertices[key] = index;
					return index;
				};

				for (std::size_t i = 1; i + 1 < corners.size(); ++i)
				{
					primitive.Indices.push_back(vertex(corners[0]));
					primitive.Indices.push_back(vertex(corners[i]));
					primitive.Indices.push_back(vertex(corners[i + 1]));
				}
			}
		}

		std::erase_if(primitives,
			[](const Primitive& p)
			{
				return p.Indices.empty();
			});

		if (primitives.empty())
		{
			Fail(error, obj.filename().string() + " has no faces");
			return false;
		}

		std::error_code ec;
		fs::create_directories(gltf.parent_path(), ec);
		const auto binName = gltf.stem().string() + ".bin";
		std::vector<std::uint8_t> bin;
		Json views = Json::MakeArray();
		Json accessors = Json::MakeArray();
		Json meshPrimitives = Json::MakeArray();
		Json gltfMaterials = Json::MakeArray();
		Json images = Json::MakeArray();
		Json textures = Json::MakeArray();

		for (const Primitive& primitive : primitives)
		{
			glm::vec3 low(std::numeric_limits<float>::max());
			glm::vec3 high(std::numeric_limits<float>::lowest());

			for (std::size_t i = 0; i < primitive.Positions.size(); i += 3)
			{
				const glm::vec3 p(primitive.Positions[i], primitive.Positions[i + 1], primitive.Positions[i + 2]);
				low = glm::min(low, p);
				high = glm::max(high, p);
			}

			const std::size_t count = primitive.Positions.size() / 3;
			Json attributes = Json::MakeObject();
			attributes["POSITION"] =
				Accessor(views, accessors, bin, primitive.Positions.data(), primitive.Positions.size() * 4, count, "VEC3", 5126, false);
			Json& position = accessors.GetArray().back();
			Json min = Json::MakeArray();
			Json max = Json::MakeArray();

			for (int axis = 0; axis < 3; ++axis)
			{
				min.Push(low[axis]);
				max.Push(high[axis]);
			}

			position["min"] = std::move(min);
			position["max"] = std::move(max);
			attributes["NORMAL"] =
				Accessor(views, accessors, bin, primitive.Normals.data(), primitive.Normals.size() * 4, count, "VEC3", 5126, false);
			attributes["TEXCOORD_0"] =
				Accessor(views, accessors, bin, primitive.Uvs.data(), primitive.Uvs.size() * 4, count, "VEC2", 5126, false);
			Json one = Json::MakeObject();
			one["attributes"] = std::move(attributes);
			one["indices"] = Accessor(views, accessors, bin, primitive.Indices.data(), primitive.Indices.size() * 4,
				primitive.Indices.size(), "SCALAR", 5125, true);

			// Its material.
			const auto found = materials.find(primitive.Material);
			const ObjMaterial material = found != materials.end() ? found->second : ObjMaterial{};
			Json pbr = Json::MakeObject();
			Json color = Json::MakeArray();

			for (const float channel : material.Color)
			{
				color.Push(channel);
			}

			pbr["baseColorFactor"] = std::move(color);
			pbr["metallicFactor"] = 0.0f;
			pbr["roughnessFactor"] = 0.8f;

			if (!material.Texture.empty())
			{
				const fs::path source = obj.parent_path() / material.Texture;
				const fs::path target = gltf.parent_path() / source.filename();

				if (!fs::equivalent(source, target, ec))
				{
					fs::copy_file(source, target, fs::copy_options::overwrite_existing, ec);
				}

				if (fs::is_regular_file(target, ec))
				{
					Json image = Json::MakeObject();
					image["uri"] = source.filename().generic_string();
					images.Push(std::move(image));
					Json texture = Json::MakeObject();
					texture["source"] = static_cast<std::uint64_t>(images.Size() - 1);
					textures.Push(std::move(texture));
					Json info = Json::MakeObject();
					info["index"] = static_cast<std::uint64_t>(textures.Size() - 1);
					pbr["baseColorTexture"] = std::move(info);
				}
			}

			Json m = Json::MakeObject();
			m["name"] = primitive.Material.empty() ? "default" : primitive.Material;
			m["pbrMetallicRoughness"] = std::move(pbr);

			if (material.Color[3] < 0.999f)
			{
				m["alphaMode"] = "BLEND";
			}

			gltfMaterials.Push(std::move(m));
			one["material"] = static_cast<std::uint64_t>(gltfMaterials.Size() - 1);
			meshPrimitives.Push(std::move(one));
		}

		Json root = Json::MakeObject();
		Json asset = Json::MakeObject();
		asset["version"] = "2.0";
		asset["generator"] = "obj import";
		root["asset"] = std::move(asset);
		Json buffer = Json::MakeObject();
		buffer["uri"] = binName;
		buffer["byteLength"] = static_cast<std::uint64_t>(bin.size());
		root["buffers"] = Json(Json::Array{ std::move(buffer) });
		root["bufferViews"] = std::move(views);
		root["accessors"] = std::move(accessors);
		Json mesh = Json::MakeObject();
		mesh["name"] = obj.stem().string();
		mesh["primitives"] = std::move(meshPrimitives);
		root["meshes"] = Json(Json::Array{ std::move(mesh) });
		Json node = Json::MakeObject();
		node["mesh"] = 0;
		node["name"] = obj.stem().string();
		root["nodes"] = Json(Json::Array{ std::move(node) });
		Json scene = Json::MakeObject();
		scene["nodes"] = Json(Json::Array{ Json(0) });
		root["scenes"] = Json(Json::Array{ std::move(scene) });
		root["scene"] = 0;
		root["materials"] = std::move(gltfMaterials);

		if (images.Size() > 0)
		{
			root["images"] = std::move(images);
			root["textures"] = std::move(textures);
		}

		std::ofstream binFile(gltf.parent_path() / binName, std::ios::binary | std::ios::trunc);
		binFile.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
		std::ofstream jsonFile(gltf, std::ios::binary | std::ios::trunc);
		jsonFile << root.Dump(2);

		if (!binFile || !jsonFile)
		{
			Fail(error, "cannot write " + gltf.string());
			return false;
		}

		return true;
	}

} // namespace Engine
