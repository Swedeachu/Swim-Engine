#include "Tools/AssetBaker/AssetRecipe.h"

#include "Engine/Math/ColorMath.h"
#include "Engine/Math/Noise.h"
#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Systems/Renderer/Runtime/MeshDeform.h"
#include "Engine/Systems/Text/TextMesh.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <unordered_map>

namespace Swim::AssetBaker
{

	namespace
	{

		using Engine::ProceduralMeshes::MeshData;
		using Tooling::Json;

		constexpr std::uint32_t MaxTriangles = 1000000;
		constexpr int MaxPicture = 4096;

		[[noreturn]] void Refuse(const std::string& where, const std::string& what) { throw std::invalid_argument(where + ": " + what); }

		// A misspelt word is an error, not something that silently does nothing.
		void CheckWords(const Json& json, const std::string& where, std::initializer_list<const char*> known)
		{
			if (!json.IsObject())
			{
				Refuse(where, "has to be an object");
			}

			for (const auto& [word, value] : json.GetObject())
			{
				if (std::none_of(known.begin(), known.end(), [&word](const char* one) { return word == one; }))
				{
					std::string all;

					for (const char* one : known)
					{
						all += (all.empty() ? "" : ", ") + std::string(one);
					}

					Refuse(where, "\"" + word + "\" is not known; there are " + all);
				}
			}
		}

		float Number(const Json& json, const std::string& where, const char* name, float fallback, float low, float high)
		{
			const Json* found = json.Find(name);

			if (!found)
			{
				return fallback;
			}

			const float value = found->AsFloat(std::nanf(""));

			if (!(value >= low && value <= high))
			{
				Refuse(where, std::string(name) + " has to be a number from " + std::to_string(low) + " to " + std::to_string(high));
			}

			return value;
		}

		int Whole(const Json& json, const std::string& where, const char* name, int fallback, int low, int high)
		{
			return static_cast<int>(std::lround(Number(json, where, name, static_cast<float>(fallback), static_cast<float>(low), static_cast<float>(high))));
		}

		template <int Count> glm::vec<Count, float> ToVector(const Json& json, const std::string& where)
		{
			glm::vec<Count, float> out(0.0f);

			for (int i = 0; i < Count; ++i)
			{
				out[i] = json.Size() == static_cast<std::size_t>(Count) ? json[static_cast<std::size_t>(i)].AsFloat(std::nanf("")) : std::nanf("");

				if (!(std::abs(out[i]) < 1.0e5f))
				{
					Refuse(where, "has to be " + std::to_string(Count) + " numbers");
				}
			}

			return out;
		}

		template <int Count> glm::vec<Count, float> Vector(const Json& json, const std::string& where, const char* name, const glm::vec<Count, float>& fallback)
		{
			const Json* found = json.Find(name);
			return found ? ToVector<Count>(*found, where + "." + name) : fallback;
		}

		template <int Count> std::vector<glm::vec<Count, float>> Points(const Json& json, const std::string& where, const char* name, std::size_t least)
		{
			const Json& list = json[name];
			std::vector<glm::vec<Count, float>> out;

			for (std::size_t i = 0; i < list.Size(); ++i)
			{
				out.push_back(ToVector<Count>(list[i], where + "." + name + "[" + std::to_string(i) + "]"));
			}

			if (out.size() < least || out.size() > 100000)
			{
				Refuse(where, std::string(name) + " has to be a list of at least " + std::to_string(least) + " points");
			}

			return out;
		}

		// --- Shapes ---------------------------------------------------------------------

		// Loose triangles: what every shape is until its place is known. Normals and joined corners come last.
		struct Surface
		{
			std::vector<glm::vec3> Corners;
			std::vector<glm::vec2> Uvs;

			void Tri(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec2& ua, const glm::vec2& ub, const glm::vec2& uc)
			{
				if (glm::length(glm::cross(b - a, c - a)) > 1.0e-12f)
				{
					Corners.insert(Corners.end(), { a, b, c });
					Uvs.insert(Uvs.end(), { ua, ub, uc });
				}
			}

			void Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, const glm::vec2& ua, const glm::vec2& ub,
				const glm::vec2& uc, const glm::vec2& ud)
			{
				Tri(a, b, c, ua, ub, uc);
				Tri(a, c, d, ua, uc, ud);
			}

			void Tri(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) { Tri(a, b, c, {}, {}, {}); }

			void Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) { Quad(a, b, c, d, {}, {}, {}, {}); }
		};

		// One metre of surface is one repeat, seen from the side that a triangle faces most.
		void ProjectUvs(Surface& surface)
		{
			for (std::size_t i = 0; i + 2 < surface.Corners.size(); i += 3)
			{
				const glm::vec3* p = &surface.Corners[i];
				const glm::vec3 n = glm::cross(p[1] - p[0], p[2] - p[0]);
				const glm::vec3 size = glm::abs(n);

				for (std::size_t k = 0; k < 3; ++k)
				{
					const glm::vec3& at = p[k];
					surface.Uvs[i + k] = size.y >= size.x && size.y >= size.z ? glm::vec2(at.x, n.y > 0.0f ? at.z : -at.z)
						: size.x >= size.z										 ? glm::vec2(n.x > 0.0f ? -at.z : at.z, -at.y)
																				 : glm::vec2(n.z > 0.0f ? at.x : -at.x, -at.y);
				}
			}
		}

		// Flat faces, a strip along every edge and a triangle at every corner.
		Surface MakeBevelledBox(const glm::vec3& half, float bevel)
		{
			Surface out;
			const glm::vec3 inner = half - glm::vec3(bevel);
			// The corner of the box in this octant, on the face across `axis`.
			const auto corner = [&](const glm::vec3& sign, int axis)
			{
				glm::vec3 at = sign * inner;
				at[axis] = sign[axis] * half[axis];
				return at;
			};
			const auto facing = [&out](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
			{
				if (glm::dot(glm::cross(b - a, c - a), a + b + c + d) >= 0.0f)
				{
					out.Quad(a, b, c, d);
				}
				else
				{
					out.Quad(a, d, c, b);
				}
			};

			for (int axis = 0; axis < 3; ++axis)
			{
				const int u = (axis + 1) % 3;
				const int v = (axis + 2) % 3;

				for (const float side : { -1.0f, 1.0f })
				{
					const auto sign = [&](float su, float sv)
					{
						glm::vec3 s;
						s[axis] = side, s[u] = su, s[v] = sv;
						return s;
					};
					facing(corner(sign(-1, -1), axis), corner(sign(1, -1), axis), corner(sign(1, 1), axis), corner(sign(-1, 1), axis));

					// The edges that run along `axis`, one for each side of u and v.
					for (const float other : { -1.0f, 1.0f })
					{
						glm::vec3 low;
						low[axis] = -1.0f, low[u] = side, low[v] = other;
						glm::vec3 high = low;
						high[axis] = 1.0f;

						if (bevel > 0.0f)
						{
							facing(corner(low, u), corner(high, u), corner(high, v), corner(low, v));
						}
					}
				}
			}

			for (int i = 0; bevel > 0.0f && i < 8; ++i)
			{
				const glm::vec3 sign(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f);
				const glm::vec3 a = corner(sign, 0), b = corner(sign, 1), c = corner(sign, 2);
				glm::dot(glm::cross(b - a, c - a), sign) >= 0.0f ? out.Tri(a, b, c) : out.Tri(a, c, b);
			}

			return out;
		}

		// (radius, height) points turned around Y. Going up the outside, faces look outward.
		Surface MakeLathe(const std::vector<glm::vec2>& profile, int segments)
		{
			Surface out;
			std::vector<float> along(profile.size(), 0.0f);

			for (std::size_t i = 1; i < profile.size(); ++i)
			{
				along[i] = along[i - 1] + glm::length(profile[i] - profile[i - 1]);
			}

			const auto at = [&](std::size_t row, int step)
			{
				const float angle = glm::two_pi<float>() * static_cast<float>(step % segments) / static_cast<float>(segments);
				return glm::vec3(std::sin(angle) * profile[row].x, profile[row].y, std::cos(angle) * profile[row].x);
			};
			const float length = std::max(along.back(), 1.0e-6f);

			for (std::size_t row = 0; row + 1 < profile.size(); ++row)
			{
				for (int s = 0; s < segments; ++s)
				{
					const float u0 = static_cast<float>(s) / static_cast<float>(segments), u1 = static_cast<float>(s + 1) / static_cast<float>(segments);
					const float v0 = 1.0f - along[row] / length, v1 = 1.0f - along[row + 1] / length;
					out.Quad(at(row, s), at(row, s + 1), at(row + 1, s + 1), at(row + 1, s), { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v1 });
				}
			}

			return out;
		}

		std::vector<glm::vec2> MakeArc(float radius, float centre, float from, float to, int steps)
		{
			std::vector<glm::vec2> out;

			for (int i = 0; i <= steps; ++i)
			{
				const float angle = glm::radians(glm::mix(from, to, static_cast<float>(i) / static_cast<float>(steps)));
				out.emplace_back(std::max(std::cos(angle) * radius, 0.0f), centre + std::sin(angle) * radius);
			}

			// The poles exactly on the axis.
			out.front().x = std::abs(from) == 90.0f ? 0.0f : out.front().x;
			out.back().x = std::abs(to) == 90.0f ? 0.0f : out.back().x;
			return out;
		}

		// An outline in the XY plane given depth along Z, with its front and back edges cut by `bevel`.
		Surface MakeExtrusion(std::vector<glm::vec2> outline, float depth, float bevel, const std::string& where)
		{
			float area = 0.0f;

			for (std::size_t i = 0; i < outline.size(); ++i)
			{
				const glm::vec2 &a = outline[i], &b = outline[(i + 1) % outline.size()];
				area += a.x * b.y - b.x * a.y;
			}

			if (area < 0.0f)
			{
				std::reverse(outline.begin(), outline.end());
			}

			const std::size_t count = outline.size();
			std::vector<glm::vec2> inner = outline;

			for (std::size_t i = 0; bevel > 0.0f && i < count; ++i)
			{
				const glm::vec2 in = outline[i] - outline[(i + count - 1) % count], next = outline[(i + 1) % count] - outline[i];

				if (glm::length(in) < 1.0e-6f || glm::length(next) < 1.0e-6f)
				{
					Refuse(where, "two points of the outline are the same");
				}

				const glm::vec2 n0 = glm::normalize(glm::vec2(-in.y, in.x)), n1 = glm::normalize(glm::vec2(-next.y, next.x));
				const glm::vec2 middle = n0 + n1;
				// Along the middle of the corner; a very sharp one is not followed all the way.
				inner[i] += middle * (bevel / std::max(1.0f + glm::dot(n0, n1), 0.25f));
			}

			Swim::Text::FontFace::GlyphContour contour;

			for (const glm::vec2& point : inner)
			{
				contour.push_back({ point.x, point.y });
			}

			const auto triangles = Swim::Text::TriangulateContours({ contour });

			if (triangles.empty())
			{
				Refuse(where, "the outline cannot be filled; it must not cross itself");
			}

			Surface out;
			const float half = depth * 0.5f;
			const auto put = [](const glm::vec2& point, float z) { return glm::vec3(point, z); };

			for (std::size_t i = 0; i + 2 < triangles.size(); i += 3)
			{
				const glm::vec2 &a = inner[triangles[i]], &b = inner[triangles[i + 1]], &c = inner[triangles[i + 2]];
				out.Tri(put(a, half), put(b, half), put(c, half));
				out.Tri(put(a, -half), put(c, -half), put(b, -half));
			}

			for (std::size_t i = 0; i < count; ++i)
			{
				const std::size_t j = (i + 1) % count;
				out.Quad(put(outline[i], half - bevel), put(outline[i], bevel - half), put(outline[j], bevel - half), put(outline[j], half - bevel));
				out.Quad(put(inner[i], half), put(outline[i], half - bevel), put(outline[j], half - bevel), put(inner[j], half));
				out.Quad(put(outline[i], bevel - half), put(inner[i], -half), put(inner[j], -half), put(outline[j], bevel - half));
			}

			return out;
		}

		// A round tube along a path; the ring is carried along, so that it does not twist.
		Surface MakeTube(const std::vector<glm::vec3>& path, float radius, int segments, bool closed, const std::string& where)
		{
			Surface out;
			const std::size_t count = path.size();
			std::vector<std::vector<glm::vec3>> rings;
			glm::vec3 side(0.0f);
			std::vector<float> along(count + 1, 0.0f);

			for (std::size_t i = 0; i < count; ++i)
			{
				const glm::vec3 before = i > 0 ? path[i] - path[i - 1] : closed ? path[0] - path[count - 1] : path[1] - path[0];
				const glm::vec3 after = i + 1 < count ? path[i + 1] - path[i] : closed ? path[0] - path[i] : before;

				if (glm::length(before) < 1.0e-6f || glm::length(after) < 1.0e-6f)
				{
					Refuse(where, "two points of the path are the same");
				}

				along[i + 1] = along[i] + glm::length(after);
				const glm::vec3 in = glm::normalize(before);
				glm::vec3 forward = in + glm::normalize(after);
				forward = glm::length(forward) > 1.0e-4f ? glm::normalize(forward) : in;
				side -= forward * glm::dot(side, forward);

				if (glm::length(side) < 1.0e-4f)
				{
					side = glm::cross(forward, std::abs(forward.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
				}

				side = glm::normalize(side);
				const glm::vec3 up = glm::cross(forward, side);
				// A bend cuts the tube at an angle: wider, so that it stays as thick.
				const glm::vec3 bend = glm::normalize(after) - in;
				const float widen = 1.0f / std::max(glm::dot(forward, in), 0.5f);
				auto& ring = rings.emplace_back();

				for (int s = 0; s < segments; ++s)
				{
					const float angle = glm::two_pi<float>() * static_cast<float>(s) / static_cast<float>(segments);
					glm::vec3 offset = (side * std::cos(angle) + up * std::sin(angle)) * radius;

					if (glm::length(bend) > 1.0e-4f)
					{
						const glm::vec3 across = glm::normalize(bend);
						offset += across * glm::dot(offset, across) * (widen - 1.0f);
					}

					ring.push_back(path[i] + offset);
				}
			}

			for (std::size_t i = 0; i + (closed ? 0 : 1) < count; ++i)
			{
				const auto &a = rings[i], &b = rings[(i + 1) % count];
				// A closed tube may come round turned: start where the corners are nearest.
				std::size_t turn = 0;

				for (std::size_t s = 1; i + 1 == count && s < b.size(); ++s)
				{
					turn = glm::length(b[s] - a[0]) < glm::length(b[turn] - a[0]) ? s : turn;
				}

				for (std::size_t s = 0; s < a.size(); ++s)
				{
					const std::size_t t = (s + 1) % a.size();
					const float u0 = static_cast<float>(s) / static_cast<float>(segments), u1 = static_cast<float>(s + 1) / static_cast<float>(segments);
					out.Quad(a[s], a[t], b[(t + turn) % b.size()], b[(s + turn) % b.size()], { u0, along[i] }, { u1, along[i] }, { u1, along[i + 1] }, { u0, along[i + 1] });
				}
			}

			for (std::size_t s = 1; !closed && s + 1 < rings.front().size(); ++s)
			{
				out.Tri(rings.front()[0], rings.front()[s + 1], rings.front()[s]);
				out.Tri(rings.back()[0], rings.back()[s], rings.back()[s + 1]);
			}

			return out;
		}

		Surface MakeShape(const Json& shape, const std::string& where)
		{
			const std::string kind = shape["shape"].AsString();
			const auto check = [&](std::initializer_list<const char*> own)
			{
				std::vector<const char*> known{ "shape", "material", "position", "rotation", "scale", "mirror", "copies", "smooth", "tile" };
				known.insert(known.end(), own.begin(), own.end());

				for (const auto& [word, value] : shape.GetObject())
				{
					if (std::none_of(known.begin(), known.end(), [&word = word](const char* one) { return word == one; }))
					{
						std::string all;

						for (const char* one : known)
						{
							all += (all.empty() ? "" : ", ") + std::string(one);
						}

						Refuse(where, "a " + kind + " has no \"" + word + "\"; it has " + all);
					}
				}
			};
			const int segments = Whole(shape, where, "segments", 24, 3, 256);
			const float radius = Number(shape, where, "radius", 0.5f, 1.0e-5f, 1.0e4f);
			const float height = Number(shape, where, "height", 1.0f, 1.0e-5f, 1.0e4f);

			if (kind == "box")
			{
				check({ "size", "bevel" });
				const glm::vec3 size = Vector<3>(shape, where, "size", glm::vec3(1.0f));

				if (glm::any(glm::lessThanEqual(size, glm::vec3(0.0f))))
				{
					Refuse(where, "size has to be above zero");
				}

				return MakeBevelledBox(size * 0.5f, Number(shape, where, "bevel", 0.0f, 0.0f, std::min({ size.x, size.y, size.z }) * 0.499f));
			}

			if (kind == "sphere")
			{
				check({ "radius", "segments" });
				return MakeLathe(MakeArc(radius, 0.0f, -90.0f, 90.0f, std::max(segments / 2, 2)), segments);
			}

			if (kind == "capsule")
			{
				check({ "radius", "height", "segments" }); // height: between the middles of its round ends.
				auto profile = MakeArc(radius, -height * 0.5f, -90.0f, 0.0f, std::max(segments / 4, 2));
				const auto top = MakeArc(radius, height * 0.5f, 0.0f, 90.0f, std::max(segments / 4, 2));
				profile.insert(profile.end(), top.begin(), top.end());
				return MakeLathe(profile, segments);
			}

			if (kind == "cylinder")
			{
				check({ "radius", "topRadius", "height", "segments", "bevel" });
				const float top = Number(shape, where, "topRadius", radius, 0.0f, 1.0e4f);
				const float bevel = Number(shape, where, "bevel", 0.0f, 0.0f, std::min({ radius, top > 0.0f ? top : radius, height * 0.5f }) * 0.99f);
				const float half = height * 0.5f;
				std::vector<glm::vec2> profile{ { 0.0f, -half }, { radius - bevel, -half } };

				if (bevel > 0.0f)
				{
					profile.push_back({ radius, -half + bevel });
				}

				if (top > 0.0f && bevel > 0.0f)
				{
					profile.push_back({ top, half - bevel });
				}

				profile.push_back({ std::max(top - bevel, 0.0f), half });

				if (top > 0.0f)
				{
					profile.push_back({ 0.0f, half });
				}

				return MakeLathe(profile, segments);
			}

			if (kind == "torus")
			{
				check({ "radius", "thickness", "segments", "sides" });
				const float thick = Number(shape, where, "thickness", radius * 0.25f, 1.0e-5f, radius);
				const int sides = Whole(shape, where, "sides", 12, 3, 128);
				std::vector<glm::vec2> profile;

				for (int i = 0; i <= sides; ++i)
				{
					const float angle = glm::two_pi<float>() * static_cast<float>(i % sides) / static_cast<float>(sides);
					profile.emplace_back(radius + std::cos(angle) * thick, std::sin(angle) * thick);
				}

				return MakeLathe(profile, segments);
			}

			if (kind == "lathe")
			{
				check({ "profile", "segments" });
				auto profile = Points<2>(shape, where, "profile", 2);

				for (const glm::vec2& point : profile)
				{
					if (point.x < 0.0f)
					{
						Refuse(where, "a profile has [radius, height] points, and no radius is below zero");
					}
				}

				return MakeLathe(profile, segments);
			}

			if (kind == "extrude")
			{
				check({ "outline", "depth", "bevel" });
				const float depth = Number(shape, where, "depth", 0.1f, 1.0e-5f, 1.0e4f);
				return MakeExtrusion(Points<2>(shape, where, "outline", 3), depth, Number(shape, where, "bevel", 0.0f, 0.0f, depth * 0.499f), where);
			}

			if (kind == "tube")
			{
				check({ "path", "radius", "segments", "closed" });
				const bool closed = shape["closed"].AsBool(false);
				return MakeTube(Points<3>(shape, where, "path", closed ? 3 : 2), Number(shape, where, "radius", 0.05f, 1.0e-5f, 1.0e4f), Whole(shape, where, "segments", 12, 3, 128),
					closed, where);
			}

			if (kind == "mesh")
			{
				check({ "points", "faces" });
				const auto points = Points<3>(shape, where, "points", 3);
				const Json& faces = shape["faces"];
				Surface out;

				for (std::size_t i = 0; i < faces.Size(); ++i)
				{
					std::vector<glm::vec3> corners;

					for (std::size_t k = 0; k < faces[i].Size(); ++k)
					{
						const double at = faces[i][k].AsNumber(-1.0);

						if (!(at >= 0.0 && at < static_cast<double>(points.size())))
						{
							Refuse(where + ".faces[" + std::to_string(i) + "]", "names a point that is not there; the first is 0");
						}

						corners.push_back(points[static_cast<std::size_t>(at)]);
					}

					for (std::size_t k = 1; k + 1 < corners.size(); ++k)
					{
						out.Tri(corners[0], corners[k], corners[k + 1]);
					}
				}

				if (out.Corners.empty())
				{
					Refuse(where, "faces has to be a list of lists with three or more point numbers, counter-clockwise from outside");
				}

				return out;
			}

			Refuse(where, "shape has to be box, sphere, capsule, cylinder, torus, lathe, extrude, tube or mesh");
		}

		glm::mat3 ToRotation(const glm::vec3& degrees) { return glm::mat3_cast(glm::quat(glm::radians(degrees))); }

		MeshData ToMesh(const Surface& surface, float smooth)
		{
			const auto normals = Engine::MeshDeform::CreaseNormals(surface.Corners, smooth);
			MeshData mesh;
			struct KeyHash
			{
				std::size_t operator()(const std::array<float, 8>& key) const
				{
					std::size_t hash = 1469598103934665603ull;

					for (const float value : key)
					{
						std::uint32_t bits = 0;
						std::memcpy(&bits, &value, sizeof(bits));
						hash = (hash ^ bits) * 1099511628211ull;
					}

					return hash;
				}
			};
			std::unordered_map<std::array<float, 8>, std::uint32_t, KeyHash> seen;

			for (std::size_t i = 0; i < surface.Corners.size(); ++i)
			{
				const glm::vec3 p = surface.Corners[i] + 0.0f; // No minus zero: it would be another corner.
				const glm::vec3 n = normals[i] + 0.0f;
				const glm::vec2 uv = surface.Uvs[i] + 0.0f;
				const auto [found, fresh] = seen.try_emplace({ p.x, p.y, p.z, n.x, n.y, n.z, uv.x, uv.y }, static_cast<std::uint32_t>(mesh.Vertices.size()));

				if (fresh)
				{
					mesh.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { uv.x, uv.y });
				}

				mesh.Indices.push_back(found->second);
			}

			Engine::ProceduralMeshes::GenerateTangents(mesh);
			return mesh;
		}

	} // namespace

	ModelSummary BuildModel(ModelBuilder& model, const Json& recipe)
	{
		CheckWords(recipe, "the model", { "materials", "pieces" });
		std::map<std::string, std::uint32_t> materials;
		const Json& paints = recipe["materials"];

		for (std::size_t i = 0; i < paints.Size(); ++i)
		{
			const std::string where = "materials[" + std::to_string(i) + "]";
			const Json& paint = paints[i];
			CheckWords(paint, where, { "name", "color", "metallic", "roughness", "emissive" });
			const std::string name = paint["name"].AsString();

			if (name.empty() || materials.contains(name))
			{
				Refuse(where, "needs a name of its own");
			}

			const glm::vec3 color = Vector<3>(paint, where, "color", glm::vec3(0.6f));
			materials[name] = model.AddMaterial(name, glm::vec4(color, 1.0f), Number(paint, where, "metallic", 0.0f, 0.0f, 1.0f), Number(paint, where, "roughness", 0.6f, 0.0f, 1.0f),
				Vector<3>(paint, where, "emissive", glm::vec3(0.0f)));
		}

		ModelSummary summary;
		std::map<std::string, std::uint32_t> nodes;
		std::vector<glm::mat4> places;
		const Json& pieces = recipe["pieces"];

		if (pieces.Size() == 0)
		{
			Refuse("the model", "pieces is empty");
		}

		bool first = true;

		for (std::size_t i = 0; i < pieces.Size(); ++i)
		{
			const std::string where = "pieces[" + std::to_string(i) + "]";
			const Json& piece = pieces[i];
			CheckWords(piece, where, { "name", "parent", "position", "rotation", "shapes" });
			const std::string name = piece["name"].AsString();

			if (name.empty() || nodes.contains(name))
			{
				Refuse(where, "needs a name of its own");
			}

			std::uint32_t parent = None;

			if (piece.Contains("parent"))
			{
				const auto found = nodes.find(piece["parent"].AsString());

				if (found == nodes.end())
				{
					Refuse(where, "its parent has to be a piece before it in the list");
				}

				parent = found->second;
			}

			const glm::vec3 position = Vector<3>(piece, where, "position", glm::vec3(0.0f));
			const glm::mat3 turn = ToRotation(Vector<3>(piece, where, "rotation", glm::vec3(0.0f)));
			const glm::mat4 place = (parent == None ? glm::mat4(1.0f) : places[parent]) * glm::translate(glm::mat4(1.0f), position) * glm::mat4(turn);
			// One part for each material and smoothness, in the order in which they come.
			std::vector<std::pair<std::pair<std::uint32_t, float>, Surface>> parts;
			const Json& shapes = piece["shapes"];

			for (std::size_t s = 0; s < shapes.Size(); ++s)
			{
				const std::string at = where + ".shapes[" + std::to_string(s) + "]";
				const Json& shape = shapes[s];

				if (!shape.IsObject())
				{
					Refuse(at, "has to be an object");
				}

				Surface surface = MakeShape(shape, at);
				std::uint32_t material = None;

				if (shape.Contains("material"))
				{
					const auto found = materials.find(shape["material"].AsString());

					if (found == materials.end())
					{
						Refuse(at, "there is no material \"" + shape["material"].AsString() + "\" in materials");
					}

					material = found->second;
				}

				const std::string kind = shape["shape"].AsString();
				const bool round = kind != "box" && kind != "extrude" && kind != "mesh";
				const float smooth = Number(shape, at, "smooth", round ? 40.0f : 0.0f, 0.0f, 180.0f);
				const glm::vec3 scale = Vector<3>(shape, at, "scale", glm::vec3(1.0f));

				if (scale.x * scale.y * scale.z == 0.0f)
				{
					Refuse(at, "scale must not be zero");
				}

				const glm::mat3 basis = ToRotation(Vector<3>(shape, at, "rotation", glm::vec3(0.0f)));
				const glm::vec3 offset = Vector<3>(shape, at, "position", glm::vec3(0.0f));
				const Json& copies = shape["copies"];
				int count = 1;
				glm::vec3 step(0.0f), stepTurn(0.0f);

				if (!copies.IsNull())
				{
					CheckWords(copies, at + ".copies", { "count", "step", "turn" });
					count = Whole(copies, at + ".copies", "count", 1, 1, 1000);
					step = Vector<3>(copies, at + ".copies", "step", glm::vec3(0.0f));
					stepTurn = Vector<3>(copies, at + ".copies", "turn", glm::vec3(0.0f));
				}

				const std::string mirror = shape["mirror"].AsString();

				if (!mirror.empty() && mirror != "x" && mirror != "y" && mirror != "z")
				{
					Refuse(at, "mirror has to be x, y or z");
				}

				const bool own = shape.Contains("tile");
				const float tile = Number(shape, at, "tile", 1.0f, 1.0e-4f, 1.0e4f);

				for (glm::vec3& corner : surface.Corners)
				{
					corner = corner * scale;
				}

				// By metres, unless the shape has a way round that a picture follows better.
				if (!round || own)
				{
					ProjectUvs(surface);
				}

				for (glm::vec2& uv : surface.Uvs)
				{
					uv /= tile;
				}

				const std::pair key{ material, smooth };
				auto part = std::find_if(parts.begin(), parts.end(), [&key](const auto& one) { return one.first == key; });
				Surface& target = part == parts.end() ? parts.emplace_back(key, Surface{}).second : part->second;

				for (int copy = 0; copy < count; ++copy)
				{
					const glm::mat3 around = ToRotation(stepTurn * static_cast<float>(copy));

					for (int side = 0; side < (mirror.empty() ? 1 : 2); ++side)
					{
						glm::vec3 flip(1.0f);

						if (side == 1)
						{
							flip[mirror[0] - 'x'] = -1.0f;
						}

						const bool turned = (scale.x * scale.y * scale.z < 0.0f) != (side == 1);

						for (std::size_t c = 0; c < surface.Corners.size(); ++c)
						{
							const std::size_t from = turned && c % 3 != 0 ? (c % 3 == 1 ? c + 1 : c - 1) : c;
							const glm::vec3 corner = flip * (around * (offset + basis * surface.Corners[from]) + step * static_cast<float>(copy));
							target.Corners.push_back(corner);
							target.Uvs.push_back(surface.Uvs[from]);
							const glm::vec3 world(place * glm::vec4(corner, 1.0f));
							summary.Low = first ? world : glm::min(summary.Low, world);
							summary.High = first ? world : glm::max(summary.High, world);
							first = false;
						}

						summary.Triangles += static_cast<std::uint32_t>(surface.Corners.size() / 3);

						if (summary.Triangles > MaxTriangles)
						{
							Refuse(at, "the model has more than a million triangles");
						}
					}
				}
			}

			std::uint32_t mesh = None;

			for (const auto& [key, surface] : parts)
			{
				const MeshData data = ToMesh(surface, key.second);
				mesh == None ? void(mesh = model.AddMesh(name, data, key.first)) : model.AddPart(mesh, data, key.first);
			}

			nodes[name] = model.AddNode(name, mesh, position, glm::quat_cast(turn), glm::vec3(1.0f), parent);
			places.push_back(place);
			++summary.Pieces;
		}

		if (summary.Triangles == 0)
		{
			Refuse("the model", "has no shapes");
		}

		return summary;
	}

	// --- Pictures ---------------------------------------------------------------------------

	namespace
	{

		// 0..1, several sizes of noise over each other; repeats without a seam.
		float Fbm(float u, float v, int cells, int octaves)
		{
			float sum = 0.0f, weight = 0.5f, total = 0.0f;

			for (int i = 0; i < octaves; ++i, cells *= 2, weight *= 0.5f)
			{
				sum += Engine::TileNoise(u, v, cells) * weight;
				total += weight;
			}

			return sum / total;
		}

		// How much of a layer lies on a spot (0..1), and which of its two colours (0..1).
		struct Spot
		{
			float Cover = 1.0f;
			float Mix = 0.0f;
		};

		using Paint = std::function<Spot(const glm::vec2& pixel, const glm::vec2& uv)>;

		float Edge(float distance) { return glm::clamp(0.5f - distance, 0.0f, 1.0f); } // Pixels outside the outline.

		float SegmentDistance(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b)
		{
			const glm::vec2 ab = b - a;
			const float t = glm::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1.0e-6f), 0.0f, 1.0f);
			return glm::length(p - a - ab * t);
		}

		Paint MakeLayer(const Json& layer, const std::string& where, const glm::vec2& size)
		{
			const std::string kind = layer["kind"].AsString();
			const auto check = [&](std::initializer_list<const char*> own)
			{
				std::vector<const char*> known{ "kind", "color", "color2", "opacity", "blend", "wear" };
				known.insert(known.end(), own.begin(), own.end());

				for (const auto& [word, value] : layer.GetObject())
				{
					if (std::none_of(known.begin(), known.end(), [&word = word](const char* one) { return word == one; }))
					{
						std::string all;

						for (const char* one : known)
						{
							all += (all.empty() ? "" : ", ") + std::string(one);
						}

						Refuse(where, "a " + kind + " layer has no \"" + word + "\"; it has " + all);
					}
				}
			};
			const auto cells = [&](const glm::vec2& fallback)
			{
				const glm::vec2 count = Vector<2>(layer, where, "cells", fallback);

				if (count.x < 1.0f || count.y < 1.0f || count.x > size.x || count.y > size.y)
				{
					Refuse(where, "cells has to be two numbers from 1 to the picture's size");
				}

				return glm::floor(count);
			};

			if (kind == "fill")
			{
				check({});
				return [](const glm::vec2&, const glm::vec2&) { return Spot{}; };
			}

			if (kind == "gradient")
			{
				check({ "angle" }); // 0: from the left to the right; 90: from the top to the bottom.
				const float angle = glm::radians(Number(layer, where, "angle", 90.0f, -360.0f, 360.0f));
				const glm::vec2 way(std::cos(angle), std::sin(angle));
				const float reach = std::abs(way.x) + std::abs(way.y);
				return [way, reach](const glm::vec2&, const glm::vec2& uv) { return Spot{ 1.0f, glm::dot(uv - 0.5f, way) / reach + 0.5f }; };
			}

			if (kind == "noise")
			{
				check({ "scale", "detail", "stretch", "contrast", "seed" });
				const int scale = Whole(layer, where, "scale", 8, 1, 512);
				const int detail = Whole(layer, where, "detail", 4, 1, 8);
				const int stretch = Whole(layer, where, "stretch", 1, 1, 64); // Along the picture's width: wood, brushed metal.
				const float contrast = Number(layer, where, "contrast", 1.5f, 0.0f, 20.0f);
				const float seed = static_cast<float>(Whole(layer, where, "seed", 0, 0, 100000));
				return [=](const glm::vec2&, const glm::vec2& uv)
				{
					// Another part of the same endless pattern for each seed.
					const glm::vec2 at = glm::fract(uv + glm::vec2(seed * 0.3819f, seed * 0.6180f));
					const float value = stretch == 1 ? Fbm(at.x, at.y, scale, detail) : Fbm(at.x, glm::fract(at.y * static_cast<float>(stretch)), scale, detail);
					return Spot{ 1.0f, glm::clamp((value - 0.5f) * contrast + 0.5f, 0.0f, 1.0f) };
				};
			}

			if (kind == "checker" || kind == "stripes")
			{
				kind == "checker" ? check({ "cells" }) : check({ "count", "angle", "share" });

				if (kind == "checker")
				{
					const glm::vec2 count = cells(glm::vec2(8.0f));
					return [count](const glm::vec2&, const glm::vec2& uv)
					{
						const glm::vec2 cell = glm::floor(uv * count);
						return Spot{ 1.0f, std::fmod(cell.x + cell.y, 2.0f) };
					};
				}

				// Whole numbers of stripes over the width and height, so that they repeat.
				const float count = static_cast<float>(Whole(layer, where, "count", 8, 1, 1024));
				const float angle = glm::radians(Number(layer, where, "angle", 0.0f, -360.0f, 360.0f));
				const float share = Number(layer, where, "share", 0.5f, 0.0f, 1.0f);
				const glm::vec2 way = glm::round(glm::vec2(std::cos(angle), std::sin(angle)) * count);
				const float sharp = 1.0f / std::max(glm::length(way / size), 1.0e-6f);
				return [=](const glm::vec2&, const glm::vec2& uv)
				{
					const float at = glm::fract(glm::dot(uv, way));
					return Spot{ Edge((std::abs(at - 0.5f) - share * 0.5f) * sharp), 0.0f };
				};
			}

			if (kind == "bricks")
			{
				check({ "cells", "gap", "round", "shift", "vary", "seed" }); // color2: the gaps are what lies below.
				const glm::vec2 count = cells({ 4.0f, 8.0f });
				const float gap = Number(layer, where, "gap", 4.0f, 0.0f, 256.0f) * 0.5f;
				const float round = Number(layer, where, "round", 0.0f, 0.0f, 256.0f);
				const float shift = Number(layer, where, "shift", 0.5f, 0.0f, 1.0f);
				const float vary = Number(layer, where, "vary", 1.0f, 0.0f, 1.0f); // How far each goes to color2 by itself.
				const auto seed = static_cast<std::uint32_t>(Whole(layer, where, "seed", 0, 0, 100000));
				return [=](const glm::vec2&, const glm::vec2& uv)
				{
					glm::vec2 at = uv * count;
					const float row = std::floor(at.y);
					at.x += std::fmod(row, 2.0f) * shift;
					const glm::vec2 cell(std::fmod(std::floor(at.x), count.x), row);
					const glm::vec2 brick = size / count;
					const glm::vec2 inside = glm::abs(glm::fract(at) - 0.5f) * brick - (brick * 0.5f - gap - round);
					const float distance = glm::length(glm::max(inside, glm::vec2(0.0f))) + std::min(std::max(inside.x, inside.y), 0.0f) - round;
					return Spot{ Edge(distance), Engine::HashUnit(static_cast<int>(cell.x), static_cast<int>(cell.y), seed) * vary };
				};
			}

			if (kind == "spots")
			{
				check({ "cells", "radius", "vary", "seed" });
				const glm::vec2 count = cells(glm::vec2(8.0f));
				const float radius = Number(layer, where, "radius", 6.0f, 0.1f, 4096.0f);
				const float vary = Number(layer, where, "vary", 0.5f, 0.0f, 1.0f); // In place, size and colour; 0: a grid of dots.
				const auto seed = static_cast<std::uint32_t>(Whole(layer, where, "seed", 0, 0, 100000));
				return [=](const glm::vec2&, const glm::vec2& uv)
				{
					const glm::vec2 at = uv * count, cell = glm::floor(at);
					Spot best{ 0.0f, 0.0f };

					for (int y = -1; y <= 1; ++y)
					{
						for (int x = -1; x <= 1; ++x)
						{
							const glm::vec2 near = cell + glm::vec2(x, y);
							const glm::ivec2 home(glm::mod(near, count));
							const auto random = [&](std::uint32_t which) { return Engine::HashUnit(home.x, home.y, seed * 4 + which); };
							const glm::vec2 middle = near + 0.5f + (glm::vec2(random(0), random(1)) - 0.5f) * vary;
							const float distance = glm::length((at - middle) * size / count) - radius * (1.0f - vary * random(2));

							if (const float cover = Edge(distance); cover > best.Cover)
							{
								best = { cover, random(3) * vary };
							}
						}
					}

					return best;
				};
			}

			if (kind == "rect" || kind == "circle" || kind == "line" || kind == "polygon")
			{
				// Pixels, from the top left.
				const float outline = Number(layer, where, "outline", 0.0f, 0.0f, 4096.0f); // Only a line this wide along its edge.
				const auto finish = [outline](float distance) { return Spot{ Edge(outline > 0.0f ? std::max(distance, -distance - outline) : distance), 0.0f }; };

				if (kind == "rect")
				{
					check({ "at", "size", "round", "outline" });
					const glm::vec2 corner = Vector<2>(layer, where, "at", glm::vec2(0.0f)), extent = Vector<2>(layer, where, "size", size);
					const float round = std::min(Number(layer, where, "round", 0.0f, 0.0f, 4096.0f), std::min(extent.x, extent.y) * 0.5f);
					return [=](const glm::vec2& pixel, const glm::vec2&)
					{
						const glm::vec2 inside = glm::abs(pixel - corner - extent * 0.5f) - extent * 0.5f + round;
						return finish(glm::length(glm::max(inside, glm::vec2(0.0f))) + std::min(std::max(inside.x, inside.y), 0.0f) - round);
					};
				}

				if (kind == "circle")
				{
					check({ "at", "radius", "outline" });
					const glm::vec2 middle = Vector<2>(layer, where, "at", size * 0.5f);
					const float radius = Number(layer, where, "radius", std::min(size.x, size.y) * 0.25f, 0.1f, 8192.0f);
					return [=](const glm::vec2& pixel, const glm::vec2&) { return finish(glm::length(pixel - middle) - radius); };
				}

				if (kind == "line")
				{
					check({ "points", "width" });
					const auto points = Points<2>(layer, where, "points", 2);
					const float width = Number(layer, where, "width", 4.0f, 0.1f, 4096.0f) * 0.5f;
					return [=](const glm::vec2& pixel, const glm::vec2&)
					{
						float distance = 1.0e9f;

						for (std::size_t i = 0; i + 1 < points.size(); ++i)
						{
							distance = std::min(distance, SegmentDistance(pixel, points[i], points[i + 1]));
						}

						return Spot{ Edge(distance - width), 0.0f };
					};
				}

				check({ "points", "outline" });
				const auto points = Points<2>(layer, where, "points", 3);
				return [=](const glm::vec2& pixel, const glm::vec2&)
				{
					float distance = 1.0e9f;
					bool inside = false;

					for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++)
					{
						const glm::vec2 &a = points[i], &b = points[j];
						distance = std::min(distance, SegmentDistance(pixel, a, b));
						inside ^= (a.y > pixel.y) != (b.y > pixel.y) && pixel.x < (b.x - a.x) * (pixel.y - a.y) / (b.y - a.y) + a.x;
					}

					return finish(inside ? -distance : distance);
				};
			}

			Refuse(where, "kind has to be fill, gradient, noise, checker, stripes, bricks, spots, rect, circle, line or polygon");
		}

	} // namespace

	Tooling::Image BuildPicture(const Json& recipe)
	{
		CheckWords(recipe, "the picture", { "size", "background", "layers", "output", "strength", "roughness", "variation" });
		const glm::vec2 size = glm::floor(Vector<2>(recipe, "the picture", "size", glm::vec2(512.0f)));

		if (size.x < 1.0f || size.y < 1.0f || size.x > static_cast<float>(MaxPicture) || size.y > static_cast<float>(MaxPicture))
		{
			Refuse("the picture", "size has to be two numbers from 1 to " + std::to_string(MaxPicture));
		}

		const int width = static_cast<int>(size.x), height = static_cast<int>(size.y);
		std::vector<glm::vec4> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), Vector<4>(recipe, "the picture", "background", glm::vec4(0.0f)));
		const Json& layers = recipe["layers"];

		if (layers.Size() == 0 || layers.Size() > 64)
		{
			Refuse("the picture", "layers has to be a list of 1 to 64");
		}

		for (std::size_t i = 0; i < layers.Size(); ++i)
		{
			const std::string where = "layers[" + std::to_string(i) + "]";
			const Json& layer = layers[i];

			if (!layer.IsObject())
			{
				Refuse(where, "has to be an object");
			}

			const Paint paint = MakeLayer(layer, where, size);
			const glm::vec3 color = Vector<3>(layer, where, "color", glm::vec3(1.0f));
			const std::string kind = layer["kind"].AsString();
			// Two colours without being told: what a pattern is for.
			const bool pattern = kind == "gradient" || kind == "noise" || kind == "checker";
			const glm::vec3 color2 = Vector<3>(layer, where, "color2", pattern ? glm::vec3(0.0f) : color);
			const float opacity = Number(layer, where, "opacity", 1.0f, 0.0f, 1.0f);
			const float wear = Number(layer, where, "wear", 0.0f, 0.0f, 1.0f); // How much of it has gone, in flakes.
			const std::string blend = layer["blend"].AsString("over");

			if (blend != "over" && blend != "multiply" && blend != "add" && blend != "erase")
			{
				Refuse(where, "blend has to be over, multiply, add or erase");
			}

			for (int y = 0; y < height; ++y)
			{
				for (int x = 0; x < width; ++x)
				{
					const glm::vec2 pixel(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
					const glm::vec2 uv = pixel / size;
					const Spot spot = paint(pixel, uv);
					float cover = spot.Cover * opacity;

					if (wear > 0.0f && cover > 0.0f)
					{
						cover *= glm::smoothstep(wear - 0.04f, wear + 0.04f, glm::clamp((Fbm(uv.x, uv.y, 8, 5) - 0.5f) * 1.8f + 0.5f, 0.05f, 0.95f));
					}

					glm::vec4& under = pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
					const glm::vec3 own = glm::mix(color, color2, spot.Mix);
					const glm::vec3 below(under);

					if (blend == "erase")
					{
						under.a *= 1.0f - cover;
					}
					else if (blend == "over")
					{
						const float alpha = cover + under.a * (1.0f - cover);
						under = alpha > 0.0f ? glm::vec4((own * cover + below * under.a * (1.0f - cover)) / alpha, alpha) : under;
					}
					else
					{
						under = glm::vec4(blend == "add" ? below + own * cover : below * glm::mix(glm::vec3(1.0f), own, cover), under.a);
					}
				}
			}
		}

		Engine::Procedural::TextureImage image(width, height);

		for (std::size_t i = 0; i < pixels.size(); ++i)
		{
			for (int c = 0; c < 3; ++c)
			{
				image.Pixels[i * 4 + static_cast<std::size_t>(c)] = Engine::LinearToSrgb8(pixels[i][c]);
			}

			image.Pixels[i * 4 + 3] = static_cast<std::uint8_t>(std::lround(glm::clamp(pixels[i].a, 0.0f, 1.0f) * 255.0f));
		}

		const std::string output = recipe["output"].AsString("color");

		if (output == "normal")
		{
			image = Engine::Procedural::MakeNormalFromColor(image, Number(recipe, "the picture", "strength", 1.0f, 0.0f, 20.0f));
		}
		else if (output == "surface")
		{
			image = Engine::Procedural::MakeSurfaceFromColor(image, Number(recipe, "the picture", "roughness", 0.6f, 0.0f, 1.0f),
				Number(recipe, "the picture", "variation", 0.3f, 0.0f, 1.0f), false, 1);
		}
		else if (output != "color")
		{
			Refuse("the picture", "output has to be color, normal or surface");
		}

		Tooling::Image out;
		out.Width = static_cast<std::uint32_t>(image.Width);
		out.Height = static_cast<std::uint32_t>(image.Height);
		out.Rgba = std::move(image.Pixels);
		return out;
	}

} // namespace Swim::AssetBaker
