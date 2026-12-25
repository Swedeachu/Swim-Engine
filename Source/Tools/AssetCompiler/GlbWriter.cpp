#include "Tools/AssetCompiler/GlbWriter.h"

#include <draco/compression/expert_encode.h>
#include <draco/core/encoder_buffer.h>
#include <draco/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace Swim::AssetCompiler
{

	namespace
	{

		constexpr int FloatType = 5126;
		constexpr int ShortType = 5123;
		constexpr int IntType = 5125;
		constexpr int VertexTarget = 34962;
		constexpr int IndexTarget = 34963;

		std::string Number(float value)
		{
			if (!std::isfinite(value))
			{
				throw std::invalid_argument("a number of the model is not finite");
			}

			char text[48];
			const auto end = std::to_chars(text, text + sizeof(text), value);
			return { text, end.ptr };
		}

		template <std::size_t N> std::string Numbers(const std::array<float, N>& values)
		{
			std::string text = "[";

			for (std::size_t i = 0; i < N; ++i)
			{
				text += (i ? "," : "") + Number(values[i]);
			}

			return text + "]";
		}

		std::string Quoted(std::string_view text)
		{
			constexpr char digits[] = "0123456789abcdef";
			std::string out = "\"";

			for (const char c : text)
			{
				if (c == '"' || c == '\\')
				{
					out += '\\';
					out += c;
				}
				else if (static_cast<unsigned char>(c) < 0x20)
				{
					out += "\\u00";
					out += digits[(c >> 4) & 15];
					out += digits[c & 15];
				}
				else
				{
					out += c;
				}
			}

			return out + '"';
		}

		// One of the file's lists ("accessors": [...]).
		class List
		{

		  public:

			// `item` without its braces. Returns its place.
			std::uint32_t Add(const std::string& item)
			{
				text += (count ? ",{" : "{") + item + "}";
				return count++;
			}

			bool IsEmpty() const { return count == 0; }

			std::string Write(const char* name) const { return count ? ",\"" + std::string(name) + "\":[" + text + "]" : std::string(); }

		  private:

			std::string text;
			std::uint32_t count = 0;

		};

		std::string Reference(const char* name, const std::optional<std::uint32_t>& at)
		{
			return at ? ",\"" + std::string(name) + "\":" + std::to_string(*at) : std::string();
		}

		class Writer
		{

		  public:

			Writer(const IntermediateModel& model, const GlbWriteOptions& options) : model(model)
			{
				float place = 0.0f;
				float picture = 0.0f;

				for (const SourceMesh& mesh : model.Meshes)
				{
					for (const SourcePrimitive& primitive : mesh.Primitives)
					{
						if (options.Compress && IsCompressible(primitive))
						{
							place = std::max(place, ExtentOf(primitive.Vertices, &SourceVertex::Position));
							picture = std::max(picture, ExtentOf(primitive.Vertices, &SourceVertex::TexCoord0));
							compress = true;
						}
					}
				}

				placeStep = StepFor(place, 16, 1.0f / 512.0f);
				pictureStep = StepFor(picture, 14, 1.0f / 8192.0f);
			}

			std::vector<std::byte> Write()
			{
				for (const SourceImage& image : model.Images)
				{
					Add(image);
				}

				for (const SourceSampler& sampler : model.Samplers)
				{
					samplers.Add(TextOf(sampler));
				}

				for (const SourceTexture& texture : model.Textures)
				{
					Add(texture);
				}

				for (const SourceMaterial& material : model.Materials)
				{
					Add(material);
				}

				for (const SourceMesh& mesh : model.Meshes)
				{
					Add(mesh);
				}

				for (const SourceSkin& skin : model.Skins)
				{
					Add(skin);
				}

				AddNodes();

				for (const SourceAnimation& animation : model.Animations)
				{
					Add(animation);
				}

				std::string roots;

				for (std::size_t i = 0; i < model.Nodes.size(); ++i)
				{
					if (model.Nodes[i].Parent == SourceNode::InvalidNode)
					{
						roots += (roots.empty() ? "" : ",") + std::to_string(i);
					}
				}

				std::string extensions;
				const auto use = [&extensions](const char* name) { extensions += (extensions.empty() ? "\"" : ",\"") + std::string(name) + '"'; };
				usesWebP ? use("EXT_texture_webp") : void();
				usesUnlit ? use("KHR_materials_unlit") : void();
				usesDraco ? use("KHR_draco_mesh_compression") : void();
				std::string required = usesWebP ? "\"EXT_texture_webp\"" : "";
				required += !usesDraco ? "" : usesWebP ? ",\"KHR_draco_mesh_compression\"" : "\"KHR_draco_mesh_compression\"";
				std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Swim Engine\"}";
				json += extensions.empty() ? "" : ",\"extensionsUsed\":[" + extensions + "]";
				json += required.empty() ? "" : ",\"extensionsRequired\":[" + required + "]";
				json += ",\"scene\":0,\"scenes\":[{" + (roots.empty() ? std::string() : "\"nodes\":[" + roots + "]") + "}]";
				json += nodes.Write("nodes") + meshes.Write("meshes") + skins.Write("skins") + animations.Write("animations");
				json += materials.Write("materials") + textures.Write("textures") + samplers.Write("samplers") + images.Write("images");
				json += accessors.Write("accessors") + views.Write("bufferViews");
				json += bytes.empty() ? "" : ",\"buffers\":[{\"byteLength\":" + std::to_string(bytes.size()) + "}]";
				json += "}";
				json.resize((json.size() + 3) / 4 * 4, ' ');
				bytes.resize((bytes.size() + 3) / 4 * 4);
				const std::size_t total = 12 + 8 + json.size() + (bytes.empty() ? 0 : 8 + bytes.size());

				if (total > std::numeric_limits<std::uint32_t>::max())
				{
					throw std::length_error("the model is larger than a .glb file can be (4 GB)");
				}

				std::vector<std::byte> file;
				file.reserve(total);
				Put(file, 0x46546c67u); // "glTF"
				Put(file, 2u);
				Put(file, static_cast<std::uint32_t>(total));
				Put(file, static_cast<std::uint32_t>(json.size()));
				Put(file, 0x4e4f534au); // "JSON"
				const auto text = std::as_bytes(std::span(json));
				file.insert(file.end(), text.begin(), text.end());

				if (!bytes.empty())
				{
					Put(file, static_cast<std::uint32_t>(bytes.size()));
					Put(file, 0x004e4942u); // "BIN"
					file.insert(file.end(), bytes.begin(), bytes.end());
				}

				return file;
			}

		  private:

			static void Put(std::vector<std::byte>& out, std::uint32_t value)
			{
				for (int i = 0; i < 4; ++i)
				{
					out.push_back(static_cast<std::byte>(value >> (i * 8)));
				}
			}

			std::uint32_t AddView(std::span<const std::byte> data, int target = 0)
			{
				bytes.resize((bytes.size() + 3) / 4 * 4);
				const std::size_t at = bytes.size();
				bytes.insert(bytes.end(), data.begin(), data.end());
				return views.Add("\"buffer\":0,\"byteOffset\":" + std::to_string(at) + ",\"byteLength\":" + std::to_string(data.size()) +
					(target ? ",\"target\":" + std::to_string(target) : std::string()));
			}

			// `components` numbers an element.
			template <typename T> std::uint32_t AddAccessor(const std::vector<T>& data, int components, int type, const char* shape, int target, bool bounds)
			{
				if (!std::all_of(data.begin(), data.end(), [](T value) { return std::isfinite(static_cast<float>(value)); }))
				{
					throw std::invalid_argument("a number of the model is not finite");
				}

				std::string text = "\"bufferView\":" + std::to_string(AddView(std::as_bytes(std::span(data)), target)) + ",\"componentType\":" + std::to_string(type) +
					",\"count\":" + std::to_string(data.size() / static_cast<std::size_t>(components)) + ",\"type\":\"" + shape + '"';

				if (bounds)
				{
					std::string low;
					std::string high;

					for (int c = 0; c < components; ++c)
					{
						float least = std::numeric_limits<float>::max();
						float most = std::numeric_limits<float>::lowest();

						for (std::size_t i = static_cast<std::size_t>(c); i < data.size(); i += static_cast<std::size_t>(components))
						{
							least = std::min(least, static_cast<float>(data[i]));
							most = std::max(most, static_cast<float>(data[i]));
						}

						low += (c ? "," : "") + Number(least);
						high += (c ? "," : "") + Number(most);
					}

					text += ",\"min\":[" + low + "],\"max\":[" + high + "]";
				}

				return accessors.Add(text);
			}

			template <std::size_t N>
			std::uint32_t AddFloats(const std::vector<SourceVertex>& vertices, std::array<float, N> SourceVertex::*field, const char* shape, bool bounds = false)
			{
				std::vector<float> data;
				data.reserve(vertices.size() * N);

				for (const SourceVertex& vertex : vertices)
				{
					data.insert(data.end(), (vertex.*field).begin(), (vertex.*field).end());
				}

				return AddAccessor(data, static_cast<int>(N), FloatType, shape, VertexTarget, bounds);
			}

			std::uint32_t AddDeltas(const std::vector<std::array<float, 3>>& deltas, std::size_t count, bool bounds)
			{
				if (deltas.size() != count)
				{
					throw std::invalid_argument("a blend shape has another number of vertices than its mesh");
				}

				std::vector<float> data;
				data.reserve(count * 3);

				for (const auto& delta : deltas)
				{
					data.insert(data.end(), delta.begin(), delta.end());
				}

				return AddAccessor(data, 3, FloatType, "VEC3", VertexTarget, bounds);
			}

			void Add(const SourceImage& image)
			{
				const char* mime = image.MimeType == SourceImageMimeType::Png ? "image/png"
					: image.MimeType == SourceImageMimeType::Jpeg			  ? "image/jpeg"
					: image.MimeType == SourceImageMimeType::WebP			  ? "image/webp"
																			  : nullptr;

				if (!mime || image.EncodedBytes.empty())
				{
					throw std::invalid_argument("the picture \"" + image.Name + "\" is not a PNG, JPEG or WebP file");
				}

				images.Add("\"name\":" + Quoted(image.Name) + ",\"mimeType\":\"" + mime + "\",\"bufferView\":" + std::to_string(AddView(image.EncodedBytes)));
			}

			static std::string TextOf(const SourceSampler& sampler)
			{
				constexpr std::array<int, 7> filters{ 0, 9728, 9729, 9984, 9985, 9986, 9987 };
				constexpr std::array<int, 3> wraps{ 10497, 33648, 33071 };
				std::string text = "\"wrapS\":" + std::to_string(wraps[static_cast<std::size_t>(sampler.WrapU)]) +
					",\"wrapT\":" + std::to_string(wraps[static_cast<std::size_t>(sampler.WrapV)]);
				const int mag = filters[static_cast<std::size_t>(sampler.MagFilter)];
				const int min = filters[static_cast<std::size_t>(sampler.MinFilter)];
				text += mag ? ",\"magFilter\":" + std::to_string(mag) : "";
				text += min ? ",\"minFilter\":" + std::to_string(min) : "";
				return text + (sampler.Name.empty() ? "" : ",\"name\":" + Quoted(sampler.Name));
			}

			void Add(const SourceTexture& texture)
			{
				std::string text = "\"name\":" + Quoted(texture.Name) + Reference("sampler", texture.SamplerIndex);

				if (texture.ImageIndex && *texture.ImageIndex < model.Images.size() && model.Images[*texture.ImageIndex].MimeType == SourceImageMimeType::WebP)
				{
					text += ",\"extensions\":{\"EXT_texture_webp\":{\"source\":" + std::to_string(*texture.ImageIndex) + "}}";
					usesWebP = true;
				}
				else
				{
					text += Reference("source", texture.ImageIndex);
				}

				textures.Add(text);
			}

			void Add(const SourceMaterial& material)
			{
				const auto picture = [](const char* name, const std::optional<std::uint32_t>& at)
				{
					return at ? ",\"" + std::string(name) + "\":{\"index\":" + std::to_string(*at) + "}" : std::string();
				};
				std::string text = "\"name\":" + Quoted(material.Name) + ",\"pbrMetallicRoughness\":{\"baseColorFactor\":" + Numbers(material.BaseColorFactor) +
					",\"metallicFactor\":" + Number(material.MetallicFactor) + ",\"roughnessFactor\":" + Number(material.RoughnessFactor) +
					picture("baseColorTexture", material.BaseColorTexture) + picture("metallicRoughnessTexture", material.MetallicRoughnessTexture) + "}";
				text += picture("normalTexture", material.NormalTexture) + picture("occlusionTexture", material.OcclusionTexture) +
					picture("emissiveTexture", material.EmissiveTexture) + ",\"emissiveFactor\":" + Numbers(material.EmissiveFactor);

				if (material.AlphaMode == SourceAlphaMode::Mask)
				{
					text += ",\"alphaMode\":\"MASK\",\"alphaCutoff\":" + Number(material.AlphaCutoff);
				}
				else if (material.AlphaMode == SourceAlphaMode::Blend)
				{
					text += ",\"alphaMode\":\"BLEND\"";
				}

				text += material.DoubleSided ? ",\"doubleSided\":true" : "";
				text += material.Unlit ? ",\"extensions\":{\"KHR_materials_unlit\":{}}" : "";
				usesUnlit = usesUnlit || material.Unlit;
				materials.Add(text);
			}

			void Add(const SourceMesh& mesh)
			{
				std::string primitives;

				for (const SourcePrimitive& primitive : mesh.Primitives)
				{
					primitives += (primitives.empty() ? "{" : ",{") + TextOf(mesh, primitive) + "}";
				}

				if (primitives.empty())
				{
					throw std::invalid_argument("the mesh \"" + mesh.Name + "\" is empty");
				}

				std::string text = "\"name\":" + Quoted(mesh.Name) + ",\"primitives\":[" + primitives + "]";

				if (!mesh.DefaultWeights.empty())
				{
					text += ",\"weights\":" + ListOf(mesh.DefaultWeights);
				}

				meshes.Add(text);
			}

			std::string TextOf(const SourceMesh& mesh, const SourcePrimitive& primitive)
			{
				const auto& vertices = primitive.Vertices;

				if (vertices.empty())
				{
					throw std::invalid_argument("the mesh \"" + mesh.Name + "\" has a part without vertices");
				}

				const auto all = [&vertices](bool SourceVertex::*has)
				{
					return std::all_of(vertices.begin(), vertices.end(), [has](const SourceVertex& vertex) { return vertex.*has; });
				};

				if (compress && IsCompressible(primitive))
				{
					if (const std::string text = Compressed(mesh, primitive); !text.empty())
					{
						return text;
					}
				}

				std::string attributes = "\"POSITION\":" + std::to_string(AddFloats(vertices, &SourceVertex::Position, "VEC3", true));
				const auto attribute = [&attributes](const char* name, std::uint32_t accessor)
				{
					attributes += ",\"" + std::string(name) + "\":" + std::to_string(accessor);
				};

				if (all(&SourceVertex::HasNormal))
				{
					attribute("NORMAL", AddFloats(vertices, &SourceVertex::Normal, "VEC3"));
				}

				if (all(&SourceVertex::HasTangent))
				{
					attribute("TANGENT", AddFloats(vertices, &SourceVertex::Tangent, "VEC4"));
				}

				if (all(&SourceVertex::HasTexCoord0))
				{
					attribute("TEXCOORD_0", AddFloats(vertices, &SourceVertex::TexCoord0, "VEC2"));
				}

				if (all(&SourceVertex::HasSkin))
				{
					std::vector<std::uint16_t> joints;
					joints.reserve(vertices.size() * 4);

					for (const SourceVertex& vertex : vertices)
					{
						joints.insert(joints.end(), vertex.Joints.begin(), vertex.Joints.end());
					}

					attribute("JOINTS_0", AddAccessor(joints, 4, ShortType, "VEC4", VertexTarget, false));
					attribute("WEIGHTS_0", AddFloats(vertices, &SourceVertex::Weights, "VEC4"));
				}

				std::string text = "\"attributes\":{" + attributes + "},\"mode\":" + std::to_string(static_cast<int>(primitive.Topology)) +
					Reference("material", primitive.MaterialIndex);

				if (!primitive.Indices.empty())
				{
					if (*std::max_element(primitive.Indices.begin(), primitive.Indices.end()) >= vertices.size())
					{
						throw std::invalid_argument("the mesh \"" + mesh.Name + "\" uses a vertex that is not there");
					}

					// 65535 has another meaning in files with small numbers.
					if (vertices.size() < 65535)
					{
						std::vector<std::uint16_t> small;
						small.reserve(primitive.Indices.size());

						for (const std::uint32_t index : primitive.Indices)
						{
							small.push_back(static_cast<std::uint16_t>(index));
						}

						text += ",\"indices\":" + std::to_string(AddAccessor(small, 1, ShortType, "SCALAR", IndexTarget, false));
					}
					else
					{
						text += ",\"indices\":" + std::to_string(AddAccessor(primitive.Indices, 1, IntType, "SCALAR", IndexTarget, false));
					}
				}

				std::string targets;

				for (const SourceMorphTarget& target : primitive.Targets)
				{
					std::string one;
					const auto deltas = [&](const char* name, const std::vector<std::array<float, 3>>& values, bool bounds)
					{
						if (!values.empty())
						{
							one += (one.empty() ? "\"" : ",\"") + std::string(name) + "\":" + std::to_string(AddDeltas(values, vertices.size(), bounds));
						}
					};
					deltas("POSITION", target.Position, true);
					deltas("NORMAL", target.Normal, false);
					deltas("TANGENT", target.Tangent, false);
					targets += (targets.empty() ? "{" : ",{") + one + "}";
				}

				return text + (targets.empty() ? "" : ",\"targets\":[" + targets + "]");
			}

			// --- Draco ------------------------------------------------------------------

			static bool IsCompressible(const SourcePrimitive& primitive)
			{
				constexpr std::size_t Worthwhile = 200; // Vertices.
				return primitive.Topology == SourcePrimitiveTopology::Triangles && primitive.Targets.empty() && primitive.Vertices.size() >= Worthwhile &&
					std::none_of(primitive.Vertices.begin(), primitive.Vertices.end(), [](const SourceVertex& vertex) { return vertex.HasSkin; });
			}

			template <std::size_t N> static float ExtentOf(const std::vector<SourceVertex>& vertices, std::array<float, N> SourceVertex::*field)
			{
				float extent = 0.0f;

				for (std::size_t c = 0; c < N; ++c)
				{
					const auto [low, high] = std::minmax_element(vertices.begin(), vertices.end(),
						[&](const SourceVertex& a, const SourceVertex& b) { return (a.*field)[c] < (b.*field)[c]; });
					extent = std::max(extent, ((*high).*field)[c] - ((*low).*field)[c]);
				}

				return extent;
			}

			// The grid of the whole file, a power of two so that every point of it is an exact float:
			// `bits` of steps over the largest mesh, but no coarser than `coarsest` while 24 bits reach.
			static float StepFor(float extent, int bits, float coarsest)
			{
				if (!std::isfinite(extent) || extent <= 0.0f)
				{
					return coarsest;
				}

				float step = std::min(std::ldexp(1.0f, static_cast<int>(std::ceil(std::log2(extent))) - bits), coarsest);
				step = std::max(step, std::ldexp(1.0f, -19)); // Finer than 2 micrometres SetGrid cannot say.

				while (extent / step > static_cast<float>(1 << 23))
				{
					step *= 2.0f;
				}

				return step;
			}

			// An attribute in which equal values are one: by that the encoder sees which triangles touch.
			// `step`: 0 for values that stay as they are.
			template <std::size_t N>
			static int AddAttribute(draco::Mesh& out, const std::vector<SourceVertex>& vertices, std::array<float, N> SourceVertex::*field,
				draco::GeometryAttribute::Type type, float step, std::array<float, N>& low, std::array<float, N>& high)
			{
				std::map<std::array<float, N>, std::uint32_t> seen;
				std::vector<std::array<float, N>> values;
				std::vector<std::uint32_t> places;
				places.reserve(vertices.size());
				low.fill(std::numeric_limits<float>::max());
				high.fill(std::numeric_limits<float>::lowest());

				for (const SourceVertex& vertex : vertices)
				{
					std::array<float, N> value = vertex.*field;

					for (std::size_t c = 0; c < N; ++c)
					{
						if (!std::isfinite(value[c]))
						{
							throw std::invalid_argument("a number of the model is not finite");
						}

						value[c] = (step > 0.0f ? std::round(value[c] / step) * step : value[c]) + 0.0f;
						low[c] = std::min(low[c], value[c]);
						high[c] = std::max(high[c], value[c]);
					}

					const auto [found, fresh] = seen.try_emplace(value, static_cast<std::uint32_t>(values.size()));
					fresh ? values.push_back(value) : void();
					places.push_back(found->second);
				}

				auto attribute = std::make_unique<draco::PointAttribute>();
				attribute->Init(type, static_cast<std::int8_t>(N), draco::DT_FLOAT32, false, values.size());
				attribute->SetExplicitMapping(vertices.size());

				for (std::uint32_t i = 0; i < values.size(); ++i)
				{
					attribute->SetAttributeValue(draco::AttributeValueIndex(i), values[i].data());
				}

				for (std::uint32_t i = 0; i < places.size(); ++i)
				{
					attribute->SetPointMapEntry(draco::PointIndex(i), draco::AttributeValueIndex(places[i]));
				}

				return out.AddAttribute(std::move(attribute));
			}

			template <std::size_t N>
			static void SetGrid(draco::ExpertEncoder& encoder, int attribute, float step, const std::array<float, N>& low, const std::array<float, N>& high)
			{
				// Draco keeps these numbers as text with six decimals. Whole origins and ranges from 16 on
				// come out of it as they went in; anything else would move the grid a little, by another
				// amount in each mesh. The bits that adds are always zero and pack to almost nothing.
				std::array<float, N> origin{};
				float extent = 16.0f;

				for (std::size_t c = 0; c < N; ++c)
				{
					origin[c] = std::floor(low[c]);
					extent = std::max(extent, high[c] - origin[c]);
				}

				int bits = 1;

				while (static_cast<float>((1 << bits) - 1) < extent / step)
				{
					++bits;
				}

				encoder.SetAttributeExplicitQuantization(attribute, bits, static_cast<int>(N), origin.data(), step * static_cast<float>((1 << bits) - 1));
			}

			// The primitive in Draco's form; empty when that cannot hold it.
			std::string Compressed(const SourceMesh& mesh, const SourcePrimitive& primitive)
			{
				const auto& vertices = primitive.Vertices;
				const std::size_t corners = primitive.Indices.empty() ? vertices.size() : primitive.Indices.size();
				const auto cornerOf = [&primitive](std::size_t i) { return primitive.Indices.empty() ? static_cast<std::uint32_t>(i) : primitive.Indices[i]; };
				draco::Mesh out;
				out.set_num_points(static_cast<std::uint32_t>(vertices.size()));
				out.SetNumFaces(corners / 3);

				for (std::size_t i = 0; i + 2 < corners; i += 3)
				{
					draco::Mesh::Face face;

					for (std::size_t c = 0; c < 3; ++c)
					{
						const std::uint32_t corner = cornerOf(i + c);

						if (corner >= vertices.size())
						{
							throw std::invalid_argument("the mesh \"" + mesh.Name + "\" uses a vertex that is not there");
						}

						face[c] = draco::PointIndex(corner);
					}

					out.SetFace(draco::FaceIndex(static_cast<std::uint32_t>(i / 3)), face);
				}

				const auto all = [&vertices](bool SourceVertex::*has)
				{
					return std::all_of(vertices.begin(), vertices.end(), [has](const SourceVertex& vertex) { return vertex.*has; });
				};
				std::array<float, 3> low{}, high{}, unused3a{}, unused3b{};
				std::array<float, 2> pictureLow{}, pictureHigh{};
				std::array<float, 4> unused4a{}, unused4b{};
				const int position = AddAttribute(out, vertices, &SourceVertex::Position, draco::GeometryAttribute::POSITION, placeStep, low, high);
				const int normal = !all(&SourceVertex::HasNormal) ? -1
					: AddAttribute(out, vertices, &SourceVertex::Normal, draco::GeometryAttribute::NORMAL, 0.0f, unused3a, unused3b);
				const int tangent = !all(&SourceVertex::HasTangent) ? -1
					: AddAttribute(out, vertices, &SourceVertex::Tangent, draco::GeometryAttribute::GENERIC, 0.0f, unused4a, unused4b);
				const int picture = !all(&SourceVertex::HasTexCoord0) ? -1
					: AddAttribute(out, vertices, &SourceVertex::TexCoord0, draco::GeometryAttribute::TEX_COORD, pictureStep, pictureLow, pictureHigh);
				draco::ExpertEncoder encoder(out);
				encoder.SetTrackEncodedProperties(true);
				encoder.SetSpeedOptions(3, 3); // Always the same: the same model gives the same bytes.
				encoder.SetEncodingMethod(draco::MESH_EDGEBREAKER_ENCODING);
				SetGrid(encoder, position, placeStep, low, high);

				if (normal >= 0)
				{
					encoder.SetAttributeQuantization(normal, 12);
				}

				if (tangent >= 0)
				{
					const std::array<float, 4> origin{ -1.0f, -1.0f, -1.0f, -1.0f };
					encoder.SetAttributeExplicitQuantization(tangent, 12, 4, origin.data(), 2.0f);
				}

				if (picture >= 0)
				{
					SetGrid(encoder, picture, pictureStep, pictureLow, pictureHigh);
				}

				draco::EncoderBuffer buffer;

				if (!encoder.EncodeToBuffer(&buffer).ok() || encoder.num_encoded_faces() == 0)
				{
					return {};
				}

				// What a reader finds when it has unpacked it.
				const std::string count = ",\"count\":" + std::to_string(encoder.num_encoded_points());
				std::string attributes;
				std::string ids;
				const auto attribute = [&](const char* name, int id, const char* shape, const std::string& bounds)
				{
					if (id >= 0)
					{
						const std::string start = (ids.empty() ? "\"" : ",\"") + std::string(name) + "\":";
						attributes += start + std::to_string(accessors.Add("\"componentType\":" + std::to_string(FloatType) + count + ",\"type\":\"" + shape + '"' + bounds));
						ids += start + std::to_string(out.attribute(id)->unique_id());
					}
				};
				attribute("POSITION", position, "VEC3", ",\"min\":" + Numbers(low) + ",\"max\":" + Numbers(high));
				attribute("NORMAL", normal, "VEC3", {});
				attribute("TANGENT", tangent, "VEC4", {});
				attribute("TEXCOORD_0", picture, "VEC2", {});
				const std::uint32_t indices = accessors.Add("\"componentType\":" + std::to_string(IntType) + ",\"count\":" + std::to_string(encoder.num_encoded_faces() * 3) +
					",\"type\":\"SCALAR\"");
				const std::uint32_t view = AddView(std::as_bytes(std::span(buffer.data(), buffer.size())));
				usesDraco = true;
				return "\"attributes\":{" + attributes + "},\"mode\":4,\"indices\":" + std::to_string(indices) + Reference("material", primitive.MaterialIndex) +
					",\"extensions\":{\"KHR_draco_mesh_compression\":{\"bufferView\":" + std::to_string(view) + ",\"attributes\":{" + ids + "}}}";
			}

			static std::string ListOf(const std::vector<float>& values)
			{
				std::string text;

				for (const float value : values)
				{
					text += (text.empty() ? "" : ",") + Number(value);
				}

				return "[" + text + "]";
			}

			void Add(const SourceSkin& skin)
			{
				std::string joints;

				for (const std::uint32_t joint : skin.Joints)
				{
					joints += (joints.empty() ? "" : ",") + std::to_string(joint);
				}

				std::string text = "\"name\":" + Quoted(skin.Name) + ",\"joints\":[" + joints + "]" + Reference("skeleton", skin.Skeleton);

				if (!skin.InverseBindMatrices.empty())
				{
					std::vector<float> data;

					for (const auto& matrix : skin.InverseBindMatrices)
					{
						data.insert(data.end(), matrix.begin(), matrix.end());
					}

					text += ",\"inverseBindMatrices\":" + std::to_string(AddAccessor(data, 16, FloatType, "MAT4", 0, false));
				}

				skins.Add(text);
			}

			void AddNodes()
			{
				std::vector<std::string> children(model.Nodes.size());

				for (std::size_t i = 0; i < model.Nodes.size(); ++i)
				{
					if (const std::uint32_t parent = model.Nodes[i].Parent; parent != SourceNode::InvalidNode)
					{
						if (parent >= children.size())
						{
							throw std::invalid_argument("a node of the model lies in one that is not there");
						}

						children[parent] += (children[parent].empty() ? "" : ",") + std::to_string(i);
					}
				}

				for (std::size_t i = 0; i < model.Nodes.size(); ++i)
				{
					const SourceNode& node = model.Nodes[i];
					const Swim::Assets::AssetTransform none;
					const auto& at = node.LocalTransform;
					std::string text = "\"name\":" + Quoted(node.Name) + Reference("mesh", node.MeshIndex) + Reference("skin", node.SkinIndex);
					text += at.Translation != none.Translation ? ",\"translation\":" + Numbers(at.Translation) : "";
					text += at.Rotation != none.Rotation ? ",\"rotation\":" + Numbers(at.Rotation) : "";
					text += at.Scale != none.Scale ? ",\"scale\":" + Numbers(at.Scale) : "";
					text += node.Weights.empty() ? "" : ",\"weights\":" + ListOf(node.Weights);
					text += children[i].empty() ? "" : ",\"children\":[" + children[i] + "]";
					nodes.Add(text);
				}
			}

			void Add(const SourceAnimation& animation)
			{
				constexpr std::array<const char*, 4> paths{ "translation", "rotation", "scale", "weights" };
				constexpr std::array<const char*, 3> kinds{ "STEP", "LINEAR", "CUBICSPLINE" };
				List channels;
				List keys;

				for (const SourceAnimationChannel& channel : animation.Channels)
				{
					const bool weights = channel.Path == Swim::Assets::AnimationPath::MorphWeights;
					const int components = weights ? 1 : static_cast<int>(channel.Components);
					const char* shape = weights ? "SCALAR" : components == 4 ? "VEC4" : "VEC3";
					const std::uint32_t input = AddAccessor(channel.Times, 1, FloatType, "SCALAR", 0, true);
					const std::uint32_t output = AddAccessor(channel.Values, components, FloatType, shape, 0, false);
					const std::uint32_t sampler = keys.Add("\"input\":" + std::to_string(input) + ",\"output\":" + std::to_string(output) + ",\"interpolation\":\"" +
						kinds[static_cast<std::size_t>(channel.Interpolation)] + '"');
					channels.Add("\"sampler\":" + std::to_string(sampler) + ",\"target\":{\"node\":" + std::to_string(channel.Node) + ",\"path\":\"" +
						paths[static_cast<std::size_t>(channel.Path)] + "\"}");
				}

				if (!channels.IsEmpty())
				{
					animations.Add("\"name\":" + Quoted(animation.Name) + channels.Write("channels") + keys.Write("samplers"));
				}
			}

			const IntermediateModel& model;
			std::vector<std::byte> bytes;
			List nodes;
			List meshes;
			List skins;
			List animations;
			List materials;
			List textures;
			List samplers;
			List images;
			List accessors;
			List views;
			bool usesWebP = false;
			bool usesUnlit = false;
			bool usesDraco = false;
			bool compress = false;
			float placeStep = 0.0f;
			float pictureStep = 0.0f;

		};

	} // namespace

	GlbWriteResult WriteGlb(const IntermediateModel& model, const GlbWriteOptions& options)
	{
		try
		{
			return { Writer(model, options).Write(), {} };
		}
		catch (const std::exception& failure)
		{
			return { {}, failure.what() };
		}
	}

	bool SaveGlb(const IntermediateModel& model, const std::filesystem::path& path, std::string& error, bool* changed)
	{
		const GlbWriteResult written = WriteGlb(model);
		error = written.Error;

		if (changed)
		{
			*changed = false;
		}

		if (!written)
		{
			return false;
		}

		std::error_code problem;

		if (std::filesystem::file_size(path, problem) == written.Bytes.size() && !problem)
		{
			std::ifstream old(path, std::ios::binary);
			std::vector<char> there(written.Bytes.size());

			if (old.read(there.data(), static_cast<std::streamsize>(there.size())) && std::memcmp(there.data(), written.Bytes.data(), there.size()) == 0)
			{
				return true;
			}
		}

		if (path.has_parent_path())
		{
			std::filesystem::create_directories(path.parent_path(), problem);
		}

		auto beside = path;
		beside += ".new";
		{
			std::ofstream file(beside, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(written.Bytes.data()), static_cast<std::streamsize>(written.Bytes.size()));
			file.close();

			if (!file)
			{
				error = "the file cannot be written";
				std::filesystem::remove(beside, problem);
				return false;
			}
		}

		std::filesystem::rename(beside, path, problem);

		if (problem)
		{
			error = "the file cannot be replaced: " + problem.message();
			std::filesystem::remove(beside, problem);
			return false;
		}

		if (changed)
		{
			*changed = true;
		}

		return true;
	}

} // namespace Swim::AssetCompiler
