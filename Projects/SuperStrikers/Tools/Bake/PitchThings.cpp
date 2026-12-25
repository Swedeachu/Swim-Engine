#include "Play/PitchThings.h"
#include "Sim/SimMath.h"
#include "Sim/Teams.h"
#include "Tools/Bake/Bake.h"

#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// What lies and rolls about on a pitch (Play/PitchThings.h), as models and paint.
namespace SuperStrikers::Bake
{

	namespace
	{

		namespace Meshes = Engine::ProceduralMeshes;
		using Engine::Procedural::MaterialSpec;
		using Engine::Procedural::PreparedMaterial;
		using Engine::Procedural::TextureImage;
		using Things = PitchThings;

		constexpr float ChainLength = 26.0f;

		float Hash(float x, float y, float seed)
		{
			return glm::fract(std::sin(x * 127.1f + y * 311.7f + seed * 74.7f) * 43758.5453f);
		}

		float Noise(float x, float y, float seed)
		{
			const float ix = std::floor(x);
			const float iy = std::floor(y);
			float fx = x - ix;
			float fy = y - iy;
			fx = fx * fx * (3.0f - 2.0f * fx);
			fy = fy * fy * (3.0f - 2.0f * fy);
			return Mix(Mix(Hash(ix, iy, seed), Hash(ix + 1.0f, iy, seed), fx), Mix(Hash(ix, iy + 1.0f, seed), Hash(ix + 1.0f, iy + 1.0f, seed), fx), fy);
		}

		// Turned on a lathe about +Y: x the radius, y the height, from the bottom up. A sharp edge
		// is a point given twice.
		MeshData Lathe(const std::vector<glm::vec2>& profile, int around, float turns = 1.0f)
		{
			MeshData mesh;
			std::vector<glm::vec2> normals(profile.size());
			float length = 0.0f;

			for (std::size_t i = 0; i < profile.size(); ++i)
			{
				glm::vec2 way(0.0f);

				for (const int step : { -1, 1 })
				{
					const auto j = static_cast<std::ptrdiff_t>(i) + step;

					if (j < 0 || j >= static_cast<std::ptrdiff_t>(profile.size()) || profile[static_cast<std::size_t>(j)] == profile[i])
					{
						continue;
					}

					const glm::vec2 d = (profile[static_cast<std::size_t>(j)] - profile[i]) * static_cast<float>(step);
					way += d / glm::length(d);
				}

				normals[i] = glm::length(way) > 1.0e-5f ? glm::normalize(glm::vec2(way.y, -way.x)) : glm::vec2(1.0f, 0.0f);
				length += i > 0 ? glm::distance(profile[i], profile[i - 1]) : 0.0f;
			}

			float run = 0.0f;

			for (std::size_t i = 0; i < profile.size(); ++i)
			{
				run += i > 0 ? glm::distance(profile[i], profile[i - 1]) : 0.0f;

				for (int k = 0; k <= around; ++k)
				{
					const float share = static_cast<float>(k) / static_cast<float>(around);
					const float a = share * 2.0f * Pi;
					const float c = std::cos(a);
					const float s = std::sin(a);
					mesh.AddVertex({ profile[i].x * c, profile[i].y, -profile[i].x * s }, { normals[i].x * c, normals[i].y, -normals[i].x * s }, { share * turns, 1.0f - run / length });
				}
			}

			for (std::size_t i = 0; i + 1 < profile.size(); ++i)
			{
				if (profile[i] == profile[i + 1])
				{
					continue;
				}

				for (int k = 0; k < around; ++k)
				{
					const auto row = static_cast<std::uint32_t>(around + 1);
					const std::uint32_t a = static_cast<std::uint32_t>(i) * row + static_cast<std::uint32_t>(k);
					mesh.AddQuad(a, a + 1, a + row + 1, a + row);
				}
			}

			Meshes::GenerateTangents(mesh);
			return mesh;
		}

		MeshData KegMesh()
		{
			std::vector<glm::vec2> p = { { 0.0f, -Things::KegHalf + 0.05f }, { 0.30f, -Things::KegHalf + 0.05f }, { 0.30f, -Things::KegHalf + 0.05f }, { 0.31f, -Things::KegHalf }, { 0.31f, -Things::KegHalf }, { 0.335f, -Things::KegHalf }, { 0.335f, -Things::KegHalf } };

			// Staves with a belly, and four hoops standing proud of them.
			for (int i = 0; i <= 36; ++i)
			{
				const float y = Mix(-Things::KegHalf, Things::KegHalf, static_cast<float>(i) / 36.0f);
				float r = 0.335f + (Things::KegRadius - 0.35f) * (1.0f - (y * y) / (Things::KegHalf * Things::KegHalf));

				for (const float hoop : { -0.42f, -0.18f, 0.18f, 0.42f })
				{
					r += std::abs(y - hoop) < 0.043f ? 0.014f : 0.0f;
				}

				p.push_back({ r, y });
			}

			for (const glm::vec2& q : { glm::vec2(0.335f, Things::KegHalf), glm::vec2(0.335f, Things::KegHalf), glm::vec2(0.31f, Things::KegHalf), glm::vec2(0.31f, Things::KegHalf), glm::vec2(0.30f, Things::KegHalf - 0.05f), glm::vec2(0.30f, Things::KegHalf - 0.05f), glm::vec2(0.0f, Things::KegHalf - 0.05f) })
			{
				p.push_back(q);
			}

			return Lathe(p, 40);
		}

		MeshData CanMesh()
		{
			// A spray can as big as a boot: nose along +Y.
			return Lathe({ { 0.0f, -0.30f }, { 0.12f, -0.30f }, { 0.12f, -0.30f }, { 0.145f, -0.315f }, { 0.15f, -0.295f }, { 0.142f, -0.275f }, { 0.142f, -0.275f }, { 0.142f, 0.16f }, { 0.142f, 0.16f }, { 0.150f, 0.172f }, { 0.150f, 0.188f },
							 { 0.135f, 0.205f }, { 0.105f, 0.245f }, { 0.070f, 0.265f }, { 0.066f, 0.268f }, { 0.066f, 0.268f }, { 0.066f, 0.282f }, { 0.050f, 0.286f }, { 0.050f, 0.286f }, { 0.050f, 0.345f }, { 0.044f, 0.358f }, { 0.0f, 0.360f } },
				28);
		}

		// A puddle of radius 1: domed, and at its uneven rim just below the ground.
		MeshData PuddleMesh(float seed, float lumps, float ragged, float high)
		{
			MeshData mesh;
			constexpr int Rings = 14;
			constexpr int Around = 56;
			const auto surface = [&](float r, float a)
			{
				const float x = std::cos(a);
				const float z = std::sin(a);
				const float rim = 1.0f - ragged * Noise(x * 2.2f + 9.0f, z * 2.2f + 9.0f, seed);
				const float s = r * rim;
				const float y = high * (1.0f - std::pow(r, 6.0f)) * (0.75f + lumps * Noise(x * s * 5.0f + 20.0f, z * s * 5.0f + 20.0f, seed + 3.0f)) - 0.012f * std::pow(r, 6.0f);
				return glm::vec3(x * s, y, z * s);
			};

			for (int i = 0; i <= Rings; ++i)
			{
				for (int k = 0; k <= Around; ++k)
				{
					const float r = static_cast<float>(i) / Rings;
					const float a = static_cast<float>(k) / Around * 2.0f * Pi;
					const glm::vec3 at = surface(r, a);
					const glm::vec3 out = surface(r + 0.03f, a) - surface(std::max(r - 0.03f, 0.0f), a);
					const glm::vec3 along = surface(std::max(r, 0.05f), a + 0.05f) - surface(std::max(r, 0.05f), a - 0.05f);
					glm::vec3 n = glm::cross(along, out);
					n = glm::length(n) > 1.0e-9f ? glm::normalize(n) : glm::vec3(0, 1, 0);
					n = n.y < 0.0f ? -n : n;
					mesh.AddVertex({ at.x, at.y, at.z }, { n.x, n.y, n.z }, { at.x * 0.5f + 0.5f, at.z * 0.5f + 0.5f });
				}
			}

			for (int i = 0; i < Rings; ++i)
			{
				for (int k = 0; k < Around; ++k)
				{
					const auto a = static_cast<std::uint32_t>(i * (Around + 1) + k);
					constexpr auto Row = static_cast<std::uint32_t>(Around + 1);
					mesh.AddTriangle(a, a + Row + 1, a + Row);

					if (i > 0)
					{
						mesh.AddTriangle(a, a + 1, a + Row + 1);
					}
				}
			}

			Meshes::GenerateTangents(mesh);
			return mesh;
		}

		// Crystals shoulder to shoulder along x, each leaning its own way.
		MeshData IceMesh()
		{
			MeshData mesh;
			const auto face = [&](const std::vector<glm::vec3>& points)
			{
				const glm::vec3 n = glm::normalize(glm::cross(points[1] - points[0], points[2] - points[0]));
				std::vector<std::uint32_t> index;

				for (const glm::vec3& p : points)
				{
					index.push_back(mesh.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { (p.x + p.z) * 0.6f, 1.0f - p.y * 0.42f }));
				}

				for (std::size_t i = 2; i < points.size(); ++i)
				{
					mesh.AddTriangle(index[0], index[i - 1], index[i]);
				}
			};
			constexpr int Count = 17;

			for (int row = 0; row < 2; ++row)
			{
				for (int i = 0; i < Count - row * 4; ++i)
				{
					const float f = static_cast<float>(i);
					const float r = static_cast<float>(row);
					const float share = (f + 0.5f) / static_cast<float>(Count - row * 4) * 2.0f - 1.0f;
					const glm::vec3 foot(share * Things::IceHalf, -0.15f, (Hash(f, r, 1.0f) - 0.5f) * 0.34f + (row == 0 ? 0.0f : (i % 2 == 0 ? 0.34f : -0.34f)));
					const float wide = (row == 0 ? 0.24f : 0.17f) * (0.8f + 0.5f * Hash(f, r, 2.0f));
					const float tall = (row == 0 ? 2.1f : 1.05f) * (0.62f + 0.5f * Hash(f, r, 3.0f)) * (1.0f - 0.35f * std::pow(std::abs(share), 3.0f));
					const glm::vec3 lean = glm::normalize(glm::vec3(share * 0.22f + (Hash(f, r, 4.0f) - 0.5f) * 0.3f, 1.0f, (Hash(f, r, 5.0f) - 0.5f) * 0.42f + foot.z * 0.5f));
					const glm::vec3 side = glm::normalize(glm::cross(lean, glm::vec3(0.0f, 0.0f, 1.0f)));
					const glm::vec3 deep = glm::cross(side, lean);
					const float twist = Hash(f, r, 6.0f) * 2.0f;
					std::array<glm::vec3, 6> low;
					std::array<glm::vec3, 6> high;
					const glm::vec3 tip = foot + lean * tall + side * (Hash(f, r, 7.0f) - 0.5f) * wide * 0.7f;

					for (int k = 0; k < 6; ++k)
					{
						const float a = twist + static_cast<float>(k) * Pi / 3.0f;
						const float own = wide * (0.85f + 0.3f * Hash(f, static_cast<float>(k), 8.0f + r));
						const glm::vec3 out = (side * std::cos(a) - deep * std::sin(a)) * own;
						low[static_cast<std::size_t>(k)] = foot + out;
						high[static_cast<std::size_t>(k)] = foot + out * 0.86f + lean * tall * (0.66f + 0.14f * Hash(f, static_cast<float>(k), 9.0f));
					}

					for (std::size_t k = 0; k < 6; ++k)
					{
						const std::size_t j = (k + 1) % 6;
						std::vector<glm::vec3> wall = { low[k], low[j], high[j] };
						std::vector<glm::vec3> wall2 = { low[k], high[j], high[k] };
						std::vector<glm::vec3> roof = { high[k], high[j], tip };

						for (auto* one : { &wall, &wall2, &roof })
						{
							const glm::vec3 n = glm::cross((*one)[1] - (*one)[0], (*one)[2] - (*one)[0]);

							if (glm::dot(n, (*one)[0] - (foot + lean * glm::dot((*one)[0] - foot, lean))) < 0.0f)
							{
								std::swap((*one)[1], (*one)[2]);
							}

							face(*one);
						}
					}
				}
			}

			Meshes::GenerateTangents(mesh);
			return mesh;
		}

		// The ball at the origin, with its ribs, shackle and a length of chain up +Y.
		MeshData WreckerMesh()
		{
			MeshData mesh;
			std::vector<glm::vec2> p;

			for (int i = 0; i <= 40; ++i)
			{
				const float a = (static_cast<float>(i) / 40.0f - 0.5f) * Pi;
				const float band = std::abs(a) < 0.09f || std::abs(std::abs(a) - 0.72f) < 0.045f ? 0.035f : 0.0f;
				p.push_back({ std::max(0.0f, std::cos(a)) * (1.2f + band), std::sin(a) * (1.2f + band) });
			}

			Meshes::AppendMesh(mesh, Lathe(p, 56, 2.0f), glm::vec3(0.0f));
			Meshes::AppendMesh(mesh, Lathe({ { 0.0f, 1.1f }, { 0.34f, 1.1f }, { 0.34f, 1.1f }, { 0.34f, 1.25f }, { 0.30f, 1.31f }, { 0.13f, 1.35f }, { 0.10f, 1.5f }, { 0.0f, 1.5f } }, 28), glm::vec3(0.0f));

			// Links: rings pulled long, every other one turned.
			const MeshData ring = Meshes::MakeTorus(0.13f, 0.034f, 20, 10);
			MeshData link = ring;

			for (auto& vertex : link.Vertices)
			{
				vertex.Position[0] += vertex.Position[0] > 0.0f ? 0.07f : -0.07f;
			}

			const glm::mat3 upright(glm::rotate(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), Pi * 0.5f, glm::vec3(0, 0, 1)));
			const glm::mat3 across = glm::mat3(glm::rotate(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), Pi * 0.5f, glm::vec3(0, 1, 0))) * upright;
			constexpr float Step = 0.325f;

			for (int i = 0; 1.6f + static_cast<float>(i) * Step < ChainLength; ++i)
			{
				Meshes::AppendMesh(mesh, link, { 0.0f, 1.6f + static_cast<float>(i) * Step, 0.0f }, i % 2 == 0 ? upright : across);
			}

			return mesh;
		}

		// Lightning from 0 to 1 along x, a little tube that jumps about.
		MeshData BoltMesh(float seed)
		{
			MeshData mesh;
			constexpr int Joints = 13;
			std::vector<glm::vec3> path;

			for (int i = 0; i <= Joints; ++i)
			{
				const float t = static_cast<float>(i) / Joints;
				const float wild = std::sin(t * Pi) * 0.34f;
				path.push_back({ t, (Hash(static_cast<float>(i), 1.0f, seed) - 0.5f) * wild + 0.12f * std::sin(t * Pi), (Hash(static_cast<float>(i), 2.0f, seed) - 0.5f) * wild });
			}

			const auto tube = [&](const glm::vec3& a, const glm::vec3& b, float ra, float rb)
			{
				const glm::vec3 way = glm::normalize(b - a);
				const glm::vec3 side = glm::normalize(glm::cross(way, std::abs(way.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
				const glm::vec3 up = glm::cross(side, way);
				std::array<std::uint32_t, 7> low{};
				std::array<std::uint32_t, 7> high{};

				for (int k = 0; k <= 6; ++k)
				{
					const float t = static_cast<float>(k) / 6.0f * 2.0f * Pi;
					const glm::vec3 n = side * std::cos(t) + up * std::sin(t);
					const glm::vec3 p = a + n * ra;
					const glm::vec3 q = b + n * rb;
					low[static_cast<std::size_t>(k)] = mesh.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { static_cast<float>(k) / 6.0f, 0.0f });
					high[static_cast<std::size_t>(k)] = mesh.AddVertex({ q.x, q.y, q.z }, { n.x, n.y, n.z }, { static_cast<float>(k) / 6.0f, 1.0f });
				}

				for (std::size_t k = 0; k < 6; ++k)
				{
					mesh.AddQuad(low[k], high[k], high[k + 1], low[k + 1]);
				}
			};

			for (std::size_t i = 0; i + 1 < path.size(); ++i)
			{
				tube(path[i], path[i + 1], 0.0085f, 0.0085f);

				if (i % 3 == 1)
				{
					// A fork that comes to nothing.
					const glm::vec3 off((Hash(static_cast<float>(i), 5.0f, seed) - 0.2f) * 0.16f, (Hash(static_cast<float>(i), 6.0f, seed) - 0.5f) * 0.3f, (Hash(static_cast<float>(i), 7.0f, seed) - 0.5f) * 0.3f);
					tube(path[i], path[i] + off * 0.55f, 0.006f, 0.004f);
					tube(path[i] + off * 0.55f, path[i] + off + glm::vec3(0.03f, -0.03f, 0.02f), 0.004f, 0.0012f);
				}
			}

			Meshes::GenerateTangents(mesh);
			return mesh;
		}

		// A flat ring lying on the ground: outer radius 1, low and rounded, `gaps` cut out of it.
		MeshData RingMesh(float inner, float high, int gaps, float open, bool arrow)
		{
			MeshData mesh;
			constexpr int Around = 96;
			const auto strip = [&](float from, float to, int pieces)
			{
				constexpr int Across = 6;
				std::uint32_t before = 0;

				for (int i = 0; i <= pieces; ++i)
				{
					const float a = Mix(from, to, static_cast<float>(i) / static_cast<float>(pieces));
					// Ends that taper off.
					const float end = gaps > 0 ? Saturate(static_cast<float>(std::min(i, pieces - i)) / 2.0f + 0.35f) : 1.0f;
					const auto first = static_cast<std::uint32_t>(mesh.Vertices.size());

					for (int k = 0; k <= Across; ++k)
					{
						const float t = static_cast<float>(k) / Across;
						const float bend = (t - 0.5f) * Pi;
						const float r = Mix(inner, 1.0f, 0.5f + (t - 0.5f) * end);
						const float y = std::cos(bend) * high * end - 0.004f;
						const glm::vec3 out(std::cos(a), 0.0f, std::sin(a));
						const glm::vec3 n = glm::normalize(out * std::sin(bend) + glm::vec3(0.0f, std::cos(bend) + 0.2f, 0.0f));
						mesh.AddVertex({ out.x * r, y, out.z * r }, { n.x, n.y, n.z }, { t, static_cast<float>(i) / static_cast<float>(pieces) });
					}

					if (i > 0)
					{
						for (std::uint32_t k = 0; k < Across; ++k)
						{
							mesh.AddQuad(before + k, first + k, first + k + 1, before + k + 1);
						}
					}

					before = first;
				}
			};

			if (gaps == 0)
			{
				strip(0.0f, 2.0f * Pi, Around);
			}

			for (int g = 0; g < gaps; ++g)
			{
				const float each = 2.0f * Pi / static_cast<float>(gaps);
				strip(each * (static_cast<float>(g) + open * 0.5f), each * (static_cast<float>(g) + 1.0f - open * 0.5f), Around / gaps);
			}

			if (arrow)
			{
				// Points the way the player faces, along +x.
				const auto add = [&](const glm::vec3& p, const glm::vec3& n) { return mesh.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f }); };
				const glm::vec3 up(0, 1, 0);
				const std::uint32_t tip = add({ 1.52f, 0.0f, 0.0f }, up);
				const std::uint32_t top = add({ 1.24f, high * 1.8f, 0.0f }, up);
				const std::uint32_t left = add({ 1.13f, 0.0f, -0.30f }, up);
				const std::uint32_t right = add({ 1.13f, 0.0f, 0.30f }, up);
				const std::uint32_t back = add({ 1.21f, 0.0f, 0.0f }, up);
				mesh.AddTriangle(tip, left, top);
				mesh.AddTriangle(tip, top, right);
				mesh.AddTriangle(left, back, top);
				mesh.AddTriangle(back, right, top);
			}

			Meshes::GenerateTangents(mesh);
			return mesh;
		}

		// --- Pictures. ------------------------------------------------------------------------

		TextureImage Paint(int width, int height, const std::function<glm::vec3(float u, float v)>& at)
		{
			TextureImage image(width, height);

			for (int y = 0; y < height; ++y)
			{
				for (int x = 0; x < width; ++x)
				{
					image.Set(x, y, glm::clamp(at((static_cast<float>(x) + 0.5f) / static_cast<float>(width), (static_cast<float>(y) + 0.5f) / static_cast<float>(height)), 0.0f, 1.0f));
				}
			}

			return image;
		}

		// Colour, relief and sheen from one picture.
		PreparedMaterial Painted(const std::string& name, const TextureImage& color, float relief, float roughness, float variation, float metal)
		{
			const TextureImage normal = Engine::Procedural::MakeNormalFromColor(color, relief);
			const TextureImage surface = Engine::Procedural::MakeSurfaceFromColor(color, roughness, variation, false, 5u);
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &color;
			spec.Normal = &normal;
			spec.Metallic = metal;
			spec.Roughness = roughness;
			spec.Surface = metal > 0.0f ? nullptr : &surface;
			spec.Body = true;
			return Engine::Procedural::PrepareMaterial(spec);
		}

		PreparedMaterial PaintKeg(const std::string& name)
		{
			const TextureImage color = Paint(1024, 512,
				[](float u, float v)
				{
					const float stave = u * 18.0f;
					const float seam = std::abs(glm::fract(stave) - 0.5f) * 2.0f;
					const float grain = Noise(stave * 9.0f, v * 7.0f + std::floor(stave) * 3.0f, 2.0f) * 0.6f + Noise(stave * 34.0f, v * 11.0f, 4.0f) * 0.4f;
					glm::vec3 c = glm::mix(glm::vec3(0.30f, 0.15f, 0.075f), glm::vec3(0.52f, 0.30f, 0.15f), grain) * (0.82f + 0.3f * Hash(std::floor(stave), 0.0f, 7.0f));
					c *= seam > 0.93f ? 0.35f : 1.0f;
					// The hoops, in the heights of the profile (the ends take a tenth of it each).
					const float y = (0.5f - v) * 1.68f;

					for (const float hoop : { -0.42f, -0.18f, 0.18f, 0.42f })
					{
						const float d = std::abs(y - hoop);

						if (d < 0.05f)
						{
							const float rust = Noise(u * 60.0f, y * 40.0f, 11.0f);
							c = glm::mix(glm::vec3(0.20f, 0.20f, 0.21f), glm::vec3(0.40f, 0.20f, 0.10f), rust * 0.7f);
							c *= d > 0.042f ? 0.45f : 1.0f;
							c = std::abs(glm::fract(u * 9.0f) - 0.5f) < 0.03f && d < 0.02f ? glm::vec3(0.55f) : c; // Rivets.
						}
					}

					// A red band with a white flash on it, twice round.
					if (std::abs(y) < 0.115f)
					{
						const float scuff = Noise(u * 40.0f, y * 30.0f, 21.0f) * 0.6f + Noise(u * 130.0f, y * 90.0f, 22.0f) * 0.4f;
						glm::vec3 paint(0.68f, 0.07f, 0.04f);
						const float x = (glm::fract(u * 4.0f) - 0.5f) * 0.66f;
						const float bolt = std::abs(x - (y > 0.0f ? y * 0.5f - 0.03f : y * 0.5f + 0.03f));
						paint = bolt < 0.028f * (1.4f - std::abs(y) * 9.0f) ? glm::vec3(0.93f, 0.90f, 0.82f) : paint;
						paint = std::abs(y) > 0.1f ? glm::vec3(0.93f, 0.75f, 0.12f) : paint;
						c = scuff > 0.68f ? c : paint * (0.8f + 0.3f * grain);
					}

					return c;
				});
			return Painted(name, color, 1.6f, 0.62f, 0.3f, 0.0f);
		}

		TextureImage PaintCan(const glm::vec3& main, const glm::vec3& second)
		{
			return Paint(512, 512,
				[&](float u, float v)
				{
					// v: 0 at the nozzle. The body is most of the way round the profile.
					const float drip = 0.36f + 0.09f * Noise(u * 22.0f, 1.0f, 3.0f);
					glm::vec3 c = v < drip ? main : glm::vec3(0.87f, 0.87f, 0.84f);

					if (v > 0.46f && v < 0.66f)
					{
						const float lean = glm::fract(u * 6.0f + v * 3.0f);
						c = lean < 0.5f ? second : main * 0.55f;
					}

					c = v < 0.115f ? glm::vec3(0.90f) : c; // The cap,
					c = v > 0.80f ? glm::vec3(0.62f, 0.63f, 0.65f) : c; // and bare tin.
					const float dent = Noise(u * 30.0f, v * 30.0f, 6.0f) * 0.5f + Noise(u * 90.0f, v * 80.0f, 8.0f) * 0.5f;
					return dent > 0.76f ? glm::vec3(0.5f, 0.5f, 0.52f) : c * (0.86f + 0.2f * dent);
				});
		}

		// Spilt oil: black, wet, with the colours of a petrol station's puddle.
		PreparedMaterial PaintGrease(const std::string& name)
		{
			const TextureImage color = Paint(512, 512,
				[](float u, float v)
				{
					const float film = Noise(u * 5.0f, v * 5.0f, 31.0f) * 2.4f + Noise(u * 12.0f, v * 12.0f, 32.0f);
					const glm::vec3 rainbow = 0.5f + 0.5f * glm::vec3(std::cos(film * 6.0f), std::cos(film * 6.0f + 2.1f), std::cos(film * 6.0f + 4.2f));
					return glm::vec3(0.085f, 0.070f, 0.080f) + rainbow * 0.36f * SmoothStep(0.3f, 1.7f, film);
				});
			PreparedMaterial out = Painted(name, color, 0.3f, 0.15f, 0.05f, 0.0f);
			out.Surface = {};
			return out;
		}

		PreparedMaterial PaintMud(const std::string& name)
		{
			const TextureImage color = Paint(1024, 1024,
				[](float u, float v)
				{
					const float lumps = Noise(u * 14.0f, v * 14.0f, 41.0f) * 0.5f + Noise(u * 37.0f, v * 37.0f, 42.0f) * 0.3f + Noise(u * 90.0f, v * 90.0f, 43.0f) * 0.2f;
					glm::vec3 c = glm::mix(glm::vec3(0.12f, 0.075f, 0.040f), glm::vec3(0.30f, 0.20f, 0.11f), lumps);
					c = glm::mix(c, glm::vec3(0.16f, 0.22f, 0.07f), SmoothStep(0.55f, 0.75f, Noise(u * 9.0f, v * 9.0f, 44.0f)) * 0.7f);
					return c;
				});
			return Painted(name, color, 3.2f, 0.34f, 0.5f, 0.0f);
		}

		PreparedMaterial PaintIce(const std::string& name)
		{
			const TextureImage color = Paint(512, 512,
				[](float u, float v)
				{
					const float crack = std::abs(Noise(u * 9.0f, v * 9.0f, 51.0f) - 0.5f);
					glm::vec3 c = glm::mix(glm::vec3(0.52f, 0.80f, 0.94f), glm::vec3(0.90f, 0.97f, 1.0f), Noise(u * 6.0f, v * 4.0f, 52.0f));
					c = glm::mix(c, glm::vec3(0.18f, 0.46f, 0.70f), Saturate(v) * 0.55f);
					return crack < 0.018f ? glm::vec3(1.0f) : c;
				});
			PreparedMaterial out = Painted(name, color, 0.7f, 0.12f, 0.2f, 0.0f);
			out.Desc.Emissive = { 0.03f, 0.09f, 0.14f }; // Light goes some way into it.
			return out;
		}

		PreparedMaterial PaintWreckingBall(const std::string& name)
		{
			const TextureImage color = Paint(1024, 512,
				[](float u, float v)
				{
					const float rust = Noise(u * 18.0f, v * 14.0f, 61.0f) * 0.55f + Noise(u * 60.0f, v * 45.0f, 62.0f) * 0.45f;
					glm::vec3 c = glm::mix(glm::vec3(0.17f, 0.165f, 0.17f), glm::vec3(0.36f, 0.19f, 0.10f), SmoothStep(0.42f, 0.72f, rust));
					const float dent = Noise(u * 26.0f, v * 22.0f, 63.0f);
					c *= dent > 0.72f ? 1.5f : 1.0f;
					// Yellow and black, mostly worn off.
					const bool band = std::abs(v - 0.5f) < 0.055f;
					return band && rust < 0.6f ? (glm::fract(u * 14.0f + v * 6.0f) < 0.5f ? glm::vec3(0.88f, 0.62f, 0.06f) : glm::vec3(0.05f)) : c;
				});
			return Painted(name, color, 2.2f, 0.55f, 0.35f, 0.0f);
		}

		// White ones take the colour of a club in the match.
		void AddGlow(Swim::AssetBaker::Baker& baker, const std::string& name, const glm::vec3& light)
		{
			Engine::MaterialAsset glow;
			glow.BaseColor = { 0.02f, 0.02f, 0.02f, 1.0f };
			glow.Metallic = 0.0f;
			glow.Roughness = 0.6f;
			glow.Emissive = light;
			glow.Unlit = true;
			AddMaterial(baker, Things::MaterialOf(name), glow);
		}

	} // namespace

	void AddPitchThings(Swim::AssetBaker::Baker& baker)
	{
		baker.AddModelFolder(Things::KitFolder,
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				const auto add = [&](const std::string& name, const MeshData& mesh, const std::string& material) { model.AddNode(name, model.AddMesh(name, mesh, model.AddMaterial(Things::MaterialOf(material)))); };
				add("Keg", KegMesh(), "Keg");
				add("Can", CanMesh(), "Can");
				add("Grease", PuddleMesh(3.0f, 0.12f, 0.22f, 0.022f), "Grease");
				add("Mud", PuddleMesh(8.0f, 0.75f, 0.16f, 0.020f), "Mud");
				add("Ice", IceMesh(), "Ice");
				add("Wrecking Ball", WreckerMesh(), "Wrecking Ball");
				add("Wave", RingMesh(0.93f, 0.05f, 0, 0.0f, false), "Wave");
				add("Mark", RingMesh(0.86f, 0.022f, 3, 0.22f, true), "Mark");

				for (const int which : { 1, 2, 3 })
				{
					add("Bolt " + std::to_string(which), BoltMesh(static_cast<float>(which)), "Bolt");
				}
			});

		const auto painted = [&](const std::string& name, PreparedMaterial (*paint)(const std::string&), bool surface = true)
		{ AddPainted(baker, Things::Folder + name, { .Surface = surface }, [=] { return paint(Things::Folder + name); }); };
		painted("Keg", PaintKeg);
		painted("Grease", PaintGrease, false);
		painted("Mud", PaintMud);
		painted("Ice", PaintIce);
		painted("Wrecking Ball", PaintWreckingBall);
		AddPainted(baker, Things::Folder + std::string("Can"), {}, [] { return Painted("Can", PaintCan(GetTeam(0).Primary, GetTeam(0).Accent), 0.5f, 0.32f, 0.25f, 0.0f); });

		for (int team = 0; team < TeamCount * 2; ++team)
		{
			baker.AddPhoto(Things::CanPicture(team), [team] { return ToPicture(PaintCan(GetTeam(team).Primary, GetTeam(team).Accent)); }, PhotoQuality);
		}

		AddGlow(baker, "Wave", glm::vec3(7.0f));
		AddGlow(baker, "Mark", glm::vec3(2.4f));
		AddGlow(baker, "Receiver", glm::vec3(0.9f));
		AddGlow(baker, "Landing", glm::vec3(1.0f, 0.72f, 0.12f) * 1.5f);
		AddGlow(baker, "Bolt", glm::vec3(0.55f, 0.75f, 1.0f) * 26.0f);
	}

} // namespace SuperStrikers::Bake
