#include "Tools/Bake/Kit.h"



#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>

// THE CRUSHER: a scrapyard at night. Terraces of flattened cars, bales behind them, a wall of
// rescued televisions, a crane that never stops, a press that eats what the crane brings.
namespace SuperStrikers::Grounds
{

	namespace
	{

		constexpr int WreckPaints = 6;
		constexpr int BaleKinds = 8;
		constexpr float CarHeight = 0.72f;

		// Moves every point by the noise where it is: corners that meet stay together.
		void Crumple(FlatMesh& mesh, float amount, float size, std::uint32_t seed)
		{
			for (auto& v : mesh.Vertices())
			{
				const glm::vec3 p = v.Position / size;
				v.Position += amount * (glm::vec3(Noise(p.x + p.z * 1.7f, p.y + 3.1f * p.z, seed), Noise(p.y + p.x * 1.3f, p.z + 5.0f, seed + 1u), Noise(p.z + p.y * 1.9f, p.x + 9.0f, seed + 2u)) - 0.5f);
			}

			mesh.RecomputeNormals();
			mesh.SmoothNormals(32.0f);
		}

		// The same shape from a tenth of the triangles: corners closer than a hand's width become one.
		// What is left of a door handle under four other cars is not worth drawing.
		FlatMesh Welded(const FlatMesh& mesh, const glm::vec3& cell)
		{
			using Key = std::array<int, 3>;
			std::map<Key, std::pair<glm::vec3, float>> corners;
			const auto keyOf = [&](const glm::vec3& p) { return Key{ static_cast<int>(std::floor(p.x / cell.x)), static_cast<int>(std::floor(p.y / cell.y)), static_cast<int>(std::floor(p.z / cell.z)) }; };
			const auto& from = mesh.Vertices();

			for (const auto& v : from)
			{
				auto& sum = corners[keyOf(v.Position)];
				sum.first += v.Position;
				sum.second += 1.0f;
			}

			const auto corner = [&](const Key& key)
			{
				const auto& sum = corners.at(key);
				return sum.first / sum.second;
			};
			// Inside and outside of a panel fall together: only the one that is seen stays.
			struct Face
			{
				std::array<Key, 3> Corners;
				int Swatch = 0;
				float Out = 0.0f;
			};
			std::map<std::array<Key, 3>, Face> faces;
			const glm::vec3 middle = (mesh.BoundsMin() + mesh.BoundsMax()) * 0.5f;

			for (std::size_t i = 0; i + 2 < from.size(); i += 3)
			{
				Face face{ { keyOf(from[i].Position), keyOf(from[i + 1].Position), keyOf(from[i + 2].Position) }, from[i].Swatch };

				if (face.Corners[0] == face.Corners[1] || face.Corners[1] == face.Corners[2] || face.Corners[0] == face.Corners[2])
				{
					continue;
				}

				const glm::vec3 p = corner(face.Corners[0]);
				const glm::vec3 n = glm::cross(corner(face.Corners[1]) - p, corner(face.Corners[2]) - p);

				if (glm::dot(n, n) < 1.0e-9f)
				{
					continue;
				}

				face.Out = glm::dot(glm::normalize(n), p - middle);
				auto key = face.Corners;
				std::sort(key.begin(), key.end());

				if (const auto [at, fresh] = faces.try_emplace(key, face); !fresh && face.Out > at->second.Out)
				{
					at->second = face;
				}
			}

			FlatMesh out;

			for (const auto& [key, face] : faces)
			{
				out.Tri(corner(face.Corners[0]), corner(face.Corners[1]), corner(face.Corners[2]), face.Swatch);
			}

			return out;
		}

		std::string ReadWreck(int wreck, const char* kind)
		{
			std::ifstream file(std::filesystem::path(SWIM_PROJECT_FOLDER) / "Tools/Bake/Wrecks" / (std::to_string(wreck) + kind), std::ios::binary);

			if (!file)
			{
				throw std::runtime_error("Tools/Bake/Wrecks/" + std::to_string(wreck) + kind + " is missing");
			}

			return std::string(std::istreambuf_iterator<char>(file), {});
		}

		std::vector<Engine::Procedural::SwatchPaint> WreckColours(int wreck)
		{
			std::istringstream text(ReadWreck(wreck, ".swatches"));
			return Engine::Procedural::ReadSwatches(text);
		}

		FlatMesh FlattenedCar(int wreck, std::uint32_t seed)
		{
			FlatMesh car;

			const std::string file = ReadWreck(wreck, ".flatmesh");

			if (!car.Load(std::as_bytes(std::span(file))))
			{
				throw std::runtime_error("Tools/Bake/Wrecks/" + std::to_string(wreck) + ".flatmesh cannot be read");
			}

			const glm::vec3 lo = car.BoundsMin();
			const glm::vec3 hi = car.BoundsMax();
			const glm::vec3 size = hi - lo;
			// Along x, 4.6 m long, squashed flat; the roof gave way before the doors did.
			const glm::vec3 scale(1.95f / size.x, 1.0f, 4.6f / size.z);

			for (auto& v : car.Vertices())
			{
				glm::vec3 p = (v.Position - glm::vec3((lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f)) * scale;
				const float h = p.y / size.y;
				p.y = CarHeight * (1.0f - std::pow(1.0f - std::min(h, 1.0f), 1.5f)) * 0.96f;
				p.x *= 1.0f + 0.12f * h * (Noise(p.z * 0.8f, 2.0f, seed) - 0.3f);
				v.Position = { p.z, p.y, -p.x };
			}

			car = Welded(car, { 0.19f, 0.075f, 0.18f });
			Crumple(car, 0.13f, 0.5f, seed);
			return car;
		}

		// A cube out of the press: sheet metal folded into itself.
		FlatMesh Bale(const glm::vec3& half, int paint, std::uint32_t seed)
		{
			FlatMesh bale;
			constexpr int N = 7;
			// One car went in: its paint, what was under it, and a little of its neighbour.
			const std::array<int, 10> colors{ paint, RustDark, paint, SteelDark, Rust, paint, RustDark, Black, Rust, Steel };

			for (int f = 0; f < 6; ++f)
			{
				const int axis = f / 2;
				const float side = f % 2 ? -1.0f : 1.0f;
				const auto point = [&](int i, int k)
				{
					glm::vec3 p(0.0f);
					p[axis] = side;
					p[(axis + 1) % 3] = static_cast<float>(i) / N * 2.0f - 1.0f;
					p[(axis + 2) % 3] = static_cast<float>(k) / N * 2.0f - 1.0f;
					const glm::vec3 q = p * half;
					// Folds: ridged noise pushed in from every side, the edges rounded off.
					const float fold = std::abs(Noise(q.x * 3.1f + q.y * 2.0f, q.z * 3.3f - q.y, seed) - 0.5f) + 0.7f * std::abs(Noise(q.x * 7.0f - q.z * 5.0f, q.y * 8.0f + q.z, seed + 3u) - 0.5f);
					const float corner = glm::length(glm::max(glm::abs(p) - 0.8f, 0.0f));
					return q * (1.0f - 0.22f * fold - 0.25f * corner);
				};
				glm::vec3 out(0.0f);
				out[axis] = side;

				for (int i = 0; i < N; ++i)
				{
					for (int k = 0; k < N; ++k)
					{
						// Pressed flat in layers: long runs of one sheet, one over the other.
						const glm::vec3 mid = (point(i, k) + point(i + 1, k + 1)) * 0.5f;
						const float along = axis == 1 ? mid.x : mid.x + mid.z;
						const int layer = static_cast<int>(std::floor((axis == 1 ? mid.z : mid.y) * 6.5f + 1.8f * Noise(along * 1.1f, mid.y * 0.7f + 4.0f, seed + 9u) + 40.0f));
						const int piece = static_cast<int>(std::floor(along * 0.75f + 3.0f * Hash(layer, 1, seed)));
						const int swatch = colors[static_cast<std::size_t>(std::min(static_cast<int>(Hash(layer, piece, seed + 5u) * 10.0f), 9))];
						bale.Quad(point(i, k), point(i + 1, k), point(i + 1, k + 1), point(i, k + 1), swatch, &out);
					}
				}
			}

			// Strapped.
			for (const float x : { -0.45f, 0.45f })
			{
				for (const float s : { -1.0f, 1.0f })
				{
					bale.Box({ x * half.x, 0.0f, s * half.z * 0.97f }, { 0.025f, half.y * 0.9f, 0.01f }, glm::mat3(1.0f), SteelBright);
				}
			}

			return bale;
		}

		glm::mat4 Place(const glm::vec3& at, float yaw, const glm::vec3& scale = glm::vec3(1.0f))
		{
			return glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), at), yaw, glm::vec3(0, 1, 0)), scale);
		}

		void AddWrecks(Ground& g)
		{
			// A sedan, a hatchback, a muscle car, a pickup, a van and a coupe.
			for (int k = 0; k < 6; ++k)
			{
				g.Shared["Car" + std::to_string(k)].Flat = FlattenedCar(k, 31u + static_cast<std::uint32_t>(k) * 7u);
			}

			constexpr std::array<int, BaleKinds> coats{ Rust, SteelDark, RustDark, Blue, Rust, Red, Steel, Cream };

			for (int k = 0; k < BaleKinds; ++k)
			{
				g.Shared["Bale" + std::to_string(k)].Flat = Bale({ 0.98f, 0.72f, 0.72f }, coats[static_cast<std::size_t>(k)], 71u + static_cast<std::uint32_t>(k) * 5u);
			}

			static constexpr std::array<glm::vec3, WreckPaints> paints{ { { 0.52f, 0.16f, 0.1f }, { 0.16f, 0.29f, 0.42f }, { 0.62f, 0.56f, 0.42f }, { 0.22f, 0.34f, 0.24f }, { 0.66f, 0.45f, 0.12f }, { 0.4f, 0.4f, 0.42f } } };

			for (int k = 0; k < WreckPaints; ++k)
			{
				g.Material("Wreck" + std::to_string(k),
					[k](const std::string& name)
					{
						const glm::vec3& paint = paints[static_cast<std::size_t>(k)];
						const auto seed = static_cast<std::uint32_t>(paint.r * 1000.0f) * 31u + static_cast<std::uint32_t>(paint.g * 1000.0f) * 17u + static_cast<std::uint32_t>(paint.b * 1000.0f);
						const Engine::Procedural::PaletteImages images = Engine::Procedural::MakePaletteImages(512, WreckColours(k), 0.95f, seed);
						MaterialSpec spec;
						spec.Name = name;
						spec.Color = &images.Color;
						spec.Surface = &images.Surface;
						spec.Cells = Engine::Procedural::PaletteGrid;
						spec.Metallic = 1.0f;
						spec.Roughness = 1.0f;
						return Engine::Procedural::PrepareMaterial(spec);
					});
			}
		}

		void PlaceCar(Ground& g, const glm::vec3& at, float yaw, bool shadows = true)
		{
			g.Instances.push_back({ "Car" + std::to_string(g.Pick(6)), "Wreck" + std::to_string(g.Pick(WreckPaints)), Place(at, yaw + (g.Pick(2) ? Pi : 0.0f), { g.Random(0.96f, 1.02f), 1.0f, g.Random(0.94f, 1.04f) }), shadows });
		}

		// Ledges of flattened cars, planks laid on them to stand on.
		void CarTerrace(Ground& g, const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, int levels)
		{
			const glm::vec3 front(facing.x, 0.0f, facing.y);
			const glm::vec3 along = glm::normalize(b - a);
			const float length = glm::length(b - a);
			const float yaw = std::atan2(-along.z, along.x);
			const int cars = std::max(static_cast<int>(length / 4.55f), 1);
			const float step = length / static_cast<float>(cars);
			constexpr float Depth = 2.05f;

			for (int level = 0; level < levels; ++level)
			{
				const float y = static_cast<float>(level) * CarHeight;
				const glm::vec3 row = a - front * (Depth * (static_cast<float>(level) + 0.5f)) + glm::vec3(0, y, 0);

				for (int k = 0; k < cars; ++k)
				{
					const glm::vec3 at = row + along * (step * (static_cast<float>(k) + 0.5f)) + front * g.Random(-0.05f, 0.07f);
					PlaceCar(g, at, yaw + g.Random(-0.02f, 0.02f));

					// What holds the ledges up shows only at the ends.
					if (level > 0 && (k == 0 || k == cars - 1))
					{
						for (int below = 0; below < level; ++below)
						{
							PlaceCar(g, { at.x, static_cast<float>(below) * CarHeight, at.z }, yaw + g.Random(-0.03f, 0.03f));
						}
					}
				}

				const float top = y + CarHeight + 0.06f;
				UvMesh& planks = g.Uv("Planks");

				for (int k = 0; k < cars; ++k)
				{
					const glm::vec3 at = glm::vec3(row.x, top - 0.035f, row.z) + along * (step * (static_cast<float>(k) + 0.5f)) - front * 0.05f;
					planks.Box(at, { step * 0.5f - 0.03f, 0.035f, Depth * 0.46f }, Yaw(yaw + g.Random(-0.008f, 0.008f)), 1.9f);
				}

				for (const float back : { -0.42f, 0.42f })
				{
					const glm::vec3 feet = glm::vec3(row.x, top, row.z) - front * back;
					g.Row(feet + along * 0.4f, feet + along * (length - 0.4f), facing, level == 0 ? 0.95f : 0.84f);
				}
			}
		}

		// A tube television: a box that narrows to the back, a bezel, knobs, legs or none.
		void Television(Ground& g, const glm::vec3& centre, const glm::vec3& front, float w, float h, int view, int look)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 right = glm::normalize(glm::cross(up, front));
			const glm::mat3 basis(right, up, front);
			FlatMesh set;
			static constexpr std::array<int, 5> cases{ WoodDark, PlasticDark, Beige, Wood, Plastic };
			const int swatch = cases[static_cast<std::size_t>(look % 5)];
			const float bezel = 0.07f * w + 0.02f;
			const bool knobs = look % 3 != 1;
			const float side = knobs ? 0.2f * w : bezel;
			const float d = 0.36f * w;
			// The screen sits left of the knobs.
			const float left = -w + bezel;
			const float edge = w - side;
			const float low = -h + bezel * 1.1f;
			const float high = h - bezel;
			const auto at = [&](float x, float y, float z) { return centre + basis * glm::vec3(x, y, z); };
			const auto quad = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& e, const glm::vec3& out, int s)
			{
				const glm::vec3 world = basis * out;
				set.Quad(a, b, c, e, s, &world);
			};
			// The face round the hole, and the hole's sides.
			quad(at(-w, -h, 0), at(w, -h, 0), at(w, low, 0), at(-w, low, 0), { 0, 0, 1 }, swatch);
			quad(at(-w, high, 0), at(w, high, 0), at(w, h, 0), at(-w, h, 0), { 0, 0, 1 }, swatch);
			quad(at(-w, low, 0), at(left, low, 0), at(left, high, 0), at(-w, high, 0), { 0, 0, 1 }, swatch);
			quad(at(edge, low, 0), at(w, low, 0), at(w, high, 0), at(edge, high, 0), { 0, 0, 1 }, knobs ? static_cast<int>(PlasticDark) : swatch);
			const float in = -0.05f;
			quad(at(left, low, 0), at(edge, low, 0), at(edge, low, in), at(left, low, in), { 0, 1, 0 }, PlasticDark);
			quad(at(left, high, 0), at(edge, high, 0), at(edge, high, in), at(left, high, in), { 0, -1, 0 }, PlasticDark);
			quad(at(left, low, 0), at(left, high, 0), at(left, high, in), at(left, low, in), { 1, 0, 0 }, PlasticDark);
			quad(at(edge, low, 0), at(edge, high, 0), at(edge, high, in), at(edge, low, in), { -1, 0, 0 }, PlasticDark);
			// Body.
			const float s = 0.72f;
			quad(at(-w, h, 0), at(w, h, 0), at(w * s, h * s, -2 * d), at(-w * s, h * s, -2 * d), { 0, 1, 0 }, swatch);
			quad(at(-w, -h, 0), at(w, -h, 0), at(w * s, -h, -2 * d), at(-w * s, -h, -2 * d), { 0, -1, 0 }, swatch);
			quad(at(w, -h, 0), at(w, h, 0), at(w * s, h * s, -2 * d), at(w * s, -h, -2 * d), { 1, 0, 0 }, swatch);
			quad(at(-w, -h, 0), at(-w, h, 0), at(-w * s, h * s, -2 * d), at(-w * s, -h, -2 * d), { -1, 0, 0 }, swatch);
			quad(at(-w * s, -h, -2 * d), at(w * s, -h, -2 * d), at(w * s, h * s, -2 * d), at(-w * s, h * s, -2 * d), { 0, 0, -1 }, PlasticDark);

			if (knobs)
			{
				for (int k = 0; k < 2; ++k)
				{
					set.Cylinder(at(w - side * 0.5f, high - side * (0.55f + 0.95f * static_cast<float>(k)), 0.018f), front, side * 0.3f, 0.02f, 14, Chrome, SteelBright, true);
				}

				for (int k = 0; k < 6; ++k)
				{
					set.Box(at(w - side * 0.5f, low + 0.03f * h + 0.07f * h * static_cast<float>(k), 0.004f), { side * 0.34f, 0.012f * h, 0.006f }, basis, Black);
				}
			}

			if (look % 4 == 0)
			{
				Tube(set, at(0.02f, h, -d), at(-0.42f * w, h + 0.75f * h, -d * 1.1f), 0.008f, 5, Chrome);
				Tube(set, at(-0.02f, h, -d), at(0.5f * w, h + 0.7f * h, -d), 0.008f, 5, Chrome);
			}

			g.Flat("Props:sets").Append(set);
			ScreenSpot screen;
			screen.Centre = at((left + edge) * 0.5f, (low + high) * 0.5f, in + 0.004f);
			screen.Right = right;
			screen.Up = up;
			screen.HalfWidth = (edge - left) * 0.5f;
			screen.HalfHeight = (high - low) * 0.5f;
			screen.View = view;
			screen.Tube = true;
			g.Screens.push_back(screen);
		}

		void TelevisionWall(Ground& g, const glm::vec3& foot, const glm::vec3& front, float width, float height)
		{
			// Shelving of scaffold tube, sets of every size wedged into it.
			const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 1, 0), front));
			FlatMesh& props = g.Flat("Props:sets");
			const int rows = std::max(static_cast<int>(height / 1.75f), 2);
			const float tall = height / static_cast<float>(rows);

			for (int r = 0; r <= rows; ++r)
			{
				const glm::vec3 y(0, tall * static_cast<float>(r) - 0.06f, 0);

				for (const float d : { 0.05f, -1.35f })
				{
					Tube(props, foot + y - right * width * 0.5f + front * d, foot + y + right * width * 0.5f + front * d, 0.045f, 8, Steel);
				}

				if (r < rows)
				{
					props.Box(foot + y - front * 0.65f + glm::vec3(0, 0.055f, 0), { width * 0.5f, 0.02f, 0.72f }, glm::mat3(right, glm::vec3(0, 1, 0), front), WoodDark);
				}
			}

			const int posts = std::max(static_cast<int>(width / 3.5f), 2);

			for (int k = 0; k <= posts; ++k)
			{
				const glm::vec3 at = foot + right * (width * (static_cast<float>(k) / static_cast<float>(posts) - 0.5f));

				for (const float d : { 0.12f, -1.4f })
				{
					Tube(props, glm::vec3(at.x, 0.0f, at.z) + front * d, at + front * d + glm::vec3(0, height + 0.3f, 0), 0.05f, 10, SteelDark);
				}

				if (k < posts)
				{
					const glm::vec3 next = foot + right * (width * (static_cast<float>(k + 1) / static_cast<float>(posts) - 0.5f));
					Tube(props, at - front * 1.45f, next - front * 1.45f + glm::vec3(0, height, 0), 0.03f, 6, Steel);
				}
			}

			int look = 0;

			for (int r = 0; r < rows; ++r)
			{
				float x = -width * 0.5f + 0.15f;

				while (true)
				{
					const float h = tall * 0.5f * g.Random(0.72f, 0.9f);
					const float w = std::min(h * g.Random(1.18f, 1.36f), 1.25f);

					if (x + 2.0f * w > width * 0.5f - 0.1f)
					{
						break;
					}

					const float turn = g.Random(-0.09f, 0.09f);
					const glm::vec3 face = Yaw(turn) * front;
					Television(g, foot + right * (x + w) + glm::vec3(0, tall * static_cast<float>(r) + h + 0.02f, 0) + front * g.Random(-0.12f, 0.0f), face, w, h, g.Pick(5) < 3 ? 1 : g.Pick(2) * 2, look++ + g.Pick(3));
					x += 2.0f * w + g.Random(0.05f, 0.2f);
				}
			}
		}

		void Crane(Ground& g, const glm::vec3& foot, float high, float reach)
		{
			FlatMesh& props = g.Flat("Props:crane");
			props.Box(foot + glm::vec3(0, 0.6f, 0), { 2.2f, 0.6f, 2.2f }, glm::mat3(1.0f), Concrete);
			Truss(props, foot + glm::vec3(0, 1.2f, 0), foot + glm::vec3(0, high, 0), 0.8f, 1.9f, 0.09f, Yellow, { 1, 0, 0 });
			const glm::vec3 pivot = foot + glm::vec3(0, high, 0);
			Mover jib;
			jib.Name = "Crane jib";
			jib.Material = "Props";
			FlatMesh& m = jib.Flat;
			m.Cylinder({ 0, 0.25f, 0 }, { 0, 1, 0 }, 1.1f, 0.25f, 24, SteelDark, SteelDark, true);
			Truss(m, { -7.0f, 1.3f, 0 }, { reach, 1.3f, 0 }, 0.62f, 1.6f, 0.075f, Yellow);
			Bar(m, { 0, 1.9f, 0 }, { 0, 5.4f, 0 }, 0.13f, Yellow);
			Bar(m, { 0.0f, 5.3f, 0 }, { reach * 0.72f, 1.95f, 0 }, 0.04f, SteelDark);
			Bar(m, { 0.0f, 5.3f, 0 }, { -6.5f, 1.95f, 0 }, 0.04f, SteelDark);
			m.Box({ -5.9f, 0.4f, 0 }, { 1.0f, 1.0f, 0.9f }, glm::mat3(1.0f), ConcreteDark);
			// The cab, somebody's light on in it.
			m.Box({ 1.7f, 0.35f, 1.35f }, { 0.95f, 0.95f, 0.75f }, glm::mat3(1.0f), Yellow);
			m.Box({ 1.9f, 0.5f, 1.35f }, { 0.77f, 0.5f, 0.77f }, glm::mat3(1.0f), Glass);
			jib.Moves.Motion = GroundMotion::CraneJib;
			jib.Rest.At = pivot;
			Lamp beacon;
			beacon.Position = { reach, 2.4f, 0 };
			beacon.Color = { 1.0f, 0.12f, 0.08f };
			beacon.Intensity = 25.0f;
			beacon.Range = 12.0f;
			beacon.Flicker = 0.0f;
			jib.Lamps.push_back(beacon);
			g.Movers.push_back(std::move(jib));

			Mover cable;
			cable.Name = "Crane cable";
			cable.Material = "Props";

			for (const float dx : { -0.12f, 0.12f })
			{
				Tube(cable.Flat, { dx, 0.0f, 0 }, { dx, 1.0f, 0 }, 0.02f, 6, SteelDark, false);
			}

			cable.Moves = { GroundMotion::CraneCable, 0.0f, reach };
			cable.Rest.At = pivot;
			g.Movers.push_back(std::move(cable));

			Mover magnet;
			magnet.Name = "Crane magnet";
			magnet.Material = "Props";
			magnet.Flat.Lathe({ { 0.0f, -0.25f }, { 1.05f, -0.25f }, { 1.15f, -0.18f }, { 1.15f, 0.08f }, { 1.0f, 0.2f }, { 0.35f, 0.32f }, { 0.3f, 0.5f }, { 0.0f, 0.5f } }, 28, RustDark);
			magnet.Flat.SmoothNormals(35.0f);

			for (int k = 0; k < 3; ++k)
			{
				const float a = 2.1f * static_cast<float>(k);
				Tube(magnet.Flat, { 0.85f * std::cos(a), 0.2f, 0.85f * std::sin(a) }, { 0, 0.95f, 0 }, 0.03f, 6, SteelDark);
			}

			magnet.Moves = { GroundMotion::CraneHook, 0.0f, reach };
			magnet.Rest.At = pivot;
			g.Movers.push_back(std::move(magnet));
			Mover load;
			load.Name = "Crane load";
			load.Material = "Wreck4";
			load.Mesh = "Car2";
			load.Moves = { GroundMotion::CraneHook, 0.0f, reach };
			load.Rest = { pivot - glm::vec3(0, 0.25f + CarHeight, 0), glm::angleAxis(0.4f, glm::vec3(0, 1, 0)) };
			g.Movers.push_back(std::move(load));
		}

		// The press: a gantry of beams, a ram that comes down on what lies in its mouth.
		void Press(Ground& g, const glm::vec3& foot, float yaw)
		{
			FlatMesh frame;

			for (const float x : { -2.6f, 2.6f })
			{
				for (const float z : { -1.4f, 1.4f })
				{
					Beam(frame, { x, 0, z }, { x, 6.4f, z }, 0.34f, 0.4f, Yellow, { 1, 0, 0 });
				}
			}

			for (const float z : { -1.4f, 1.4f })
			{
				Beam(frame, { -2.9f, 6.2f, z }, { 2.9f, 6.2f, z }, 0.35f, 0.7f, Yellow);
			}

			frame.Box({ 0, 6.9f, 0 }, { 1.9f, 0.55f, 1.3f }, glm::mat3(1.0f), SteelDark);
			frame.Box({ 0, 0.3f, 0 }, { 2.5f, 0.3f, 1.7f }, glm::mat3(1.0f), SteelDark);

			for (const float x : { -1.3f, 1.3f })
			{
				frame.Cylinder({ x, 7.4f, 0 }, { 0, 1, 0 }, 0.34f, 0.8f, 20, Steel, SteelDark, true);
			}

			for (int k = 0; k < 9; ++k)
			{
				frame.Box({ -2.6f + 0.65f * static_cast<float>(k), 0.62f, 1.72f }, { 0.16f, 0.1f, 0.02f }, glm::mat3(1.0f), k % 2 ? Black : Yellow);
			}

			g.Flat("Props:press").Append(frame, Place(foot, yaw));
			g.Instances.push_back({ "Car0", "Wreck0", Place(foot + glm::vec3(0, 0.6f, 0), yaw) });
			g.Instances.push_back({ "Car4", "Wreck2", Place(foot + glm::vec3(0, 0.6f + CarHeight, 0), yaw) });
			Mover ram;
			ram.Name = "Press";
			ram.Material = "Props";
			ram.Flat.Box({ 0, 0.35f, 0 }, { 2.35f, 0.35f, 1.35f }, glm::mat3(1.0f), SteelDark);
			ram.Flat.Box({ 0, 0.8f, 0 }, { 1.7f, 0.12f, 1.0f }, glm::mat3(1.0f), RustDark);

			for (const float x : { -1.3f, 1.3f })
			{
				ram.Flat.Cylinder({ x, 2.4f, 0 }, { 0, 1, 0 }, 0.2f, 1.6f, 18, SteelBright, SteelBright, true);
			}

			ram.Moves = { GroundMotion::Press, 0.0f, 2.02f };
			ram.Rest = { foot + glm::vec3(0, 4.1f, 0), glm::angleAxis(yaw, glm::vec3(0, 1, 0)) };
			g.Movers.push_back(std::move(ram));
		}

		void Fire(Ground& g, const glm::vec3& foot)
		{
			Drum(g.Flat("Props:drums"), foot, g.Pick(2) ? Rust : RustDark, g.Random(0.0f, 6.0f));
			g.Flat("Glows:drums").Cylinder(foot + glm::vec3(0, 0.865f, 0), { 0, 1, 0 }, 0.25f, 0.012f, 14, GlowEmber, GlowEmber);
			g.Fumes.push_back({ Fume::Flames, foot + glm::vec3(0, 0.9f, 0), { 0, 1, 0 }, 0.55f });
			g.Fumes.push_back({ Fume::Embers, foot + glm::vec3(0, 1.3f, 0), { 0, 1, 0 }, 0.5f });
			Lamp lamp;
			lamp.Position = foot + glm::vec3(0, 1.5f, 0);
			lamp.Color = { 1.0f, 0.46f, 0.14f };
			lamp.Intensity = 46.0f;
			lamp.Range = 11.0f;
			lamp.Flicker = 0.35f;
			g.Lamps.push_back(lamp);
		}

	} // namespace

	void BuildCrusher(Ground& g)
	{
		const float hl = g.P.HalfLength;
		const float hw = g.P.HalfWidth;
		AddWrecks(g);
		AddFacades(g, { 0.46f, 0.35f, 0.28f }, 0.3f, 2.2f);
		g.Material("Yard",
			[](const std::string& name)
			{
				const TextureImage dirt = Engine::Procedural::MakeGroundTexture(Engine::Procedural::GroundKind::Dirt, { 0.72f, 0.66f, 0.6f }, 17u);
				Picture yard(1024, 1024, glm::vec3(0.3f));
				yard.Each(
					[&](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						c = glm::mix(dirt.Get(x % dirt.Width, y % dirt.Height), glm::vec3(0.26f, 0.24f, 0.225f), 0.55f + 0.35f * TileFbm(u, v, 5, 4, 3u));
						c = glm::mix(c, glm::vec3(0.09f, 0.08f, 0.075f), 0.8f * glm::smoothstep(0.6f, 0.72f, TileFbm(u, v, 6, 4, 8u)));
						c = glm::mix(c, glm::vec3(0.42f, 0.25f, 0.14f), 0.45f * glm::smoothstep(0.55f, 0.75f, TileFbm(u + 0.37f, v, 9, 4, 12u)));
						c *= 0.85f + 0.3f * TileFbm(u, v, 90, 2, 5u);
					});
				return FromPicture(name, yard.ToImage(), 1.6f, 0.86f, 0.4f);
			});
		g.Material("Planks", [](const std::string& name) { return FromPicture(name, Engine::Procedural::MakePlankTexture({ 0.62f, 0.55f, 0.48f }, 5u), 1.4f, 0.85f, 0.2f); });
		g.Snowy.insert(g.Snowy.end(), { "Yard", "Planks" });
		Surround(g, "Yard", -(hl + 95.0f), hl + 95.0f, -(hw + 80.0f), hw + 85.0f, 7.0f);

		// Terraces.
		const int levels = 6;
		const float far = -(hw + FarClear);
		const float wide = hl + 5.5f;
		CarTerrace(g, { -wide, 0, far }, { wide, 0, far }, { 0, 1 }, levels);
		const float end = hl + EndClear;
		CarTerrace(g, { -end, 0, hw - 1.0f }, { -end, 0, -hw - 2.0f }, { 1, 0 }, 4);
		CarTerrace(g, { end, 0, -hw - 2.0f }, { end, 0, hw - 1.0f }, { -1, 0 }, 4);
		NearTerrace(g, "Planks", 3.6f, hl + 6.0f, 8, 2.2f, 0.8f);

		// Walls of bales and wrecks behind.
		const auto wall = [&](const glm::vec3& a, const glm::vec3& b, float low, float high)
		{
			const glm::vec3 along = glm::normalize(b - a);
			const glm::vec3 across(along.z, 0.0f, -along.x);
			const float yaw = std::atan2(-along.z, along.x);
			const float length = glm::length(b - a);

			for (float s = 1.0f; s < length; s += 2.02f)
			{
				const float top = glm::mix(low, high, Fbm(s * 0.11f, 3.0f, 3, g.Seed % 97u));
				int k = 0;

				for (float y = 0.72f; y < top; y += 1.42f, ++k)
				{
					g.Instances.push_back({ "Bale" + std::to_string(g.Pick(BaleKinds)), "Props", Place(a + along * (s + g.Random(-0.06f, 0.06f)) + across * g.Random(-0.14f, 0.14f) + glm::vec3(0, y, 0), yaw + (g.Pick(2) ? Pi : 0.0f) + g.Random(-0.06f, 0.06f)) });
				}
			}
		};
		const float back = far - 2.05f * levels - 3.4f;
		wall({ -hl - 26.0f, 0, back }, { hl + 26.0f, 0, back }, 6.0f, 11.5f);
		wall({ -end - 10.5f, 0, -hw - 14.0f }, { -end - 10.5f, 0, hw + 6.0f }, 5.0f, 9.0f);
		wall({ end + 10.5f, 0, hw + 6.0f }, { end + 10.5f, 0, -hw - 14.0f }, 5.0f, 9.0f);

		// Stacks of cars on top of nothing else, further off.
		for (int k = 0; k < 14; ++k)
		{
			const float side = k % 2 ? 1.0f : -1.0f;
			const glm::vec3 at(side * (hl + 24.0f + g.Random(0.0f, 26.0f)), 0, g.Random(-hw - 26.0f, hw + 40.0f));

			for (int y = 0; y < 4 + g.Pick(7); ++y)
			{
				PlaceCar(g, at + glm::vec3(g.Random(-0.2f, 0.2f), CarHeight * static_cast<float>(y), g.Random(-0.2f, 0.2f)), g.Random(-0.08f, 0.08f) + 0.5f * static_cast<float>(k), false);
			}
		}

		// The televisions: over the heads of the far terrace, in the middle.
		const float setsWide = std::min(2.0f * wide * 0.62f, 26.0f);
		const float setsHigh = 7.2f;
		const glm::vec3 sets(0.0f, CarHeight * levels + 2.6f, far - 2.05f * levels - 0.4f);
		TelevisionWall(g, sets, { 0, 0, 1 }, setsWide, setsHigh);

		for (const float x : { -0.33f, 0.0f, 0.33f })
		{
			Lamp glow;
			glow.Position = sets + glm::vec3(x * setsWide, 2.6f, 2.2f);
			glow.Color = { 0.62f, 0.8f, 1.0f };
			glow.Intensity = 60.0f;
			glow.Range = 15.0f;
			glow.Screen = true;
			g.Lamps.push_back(glow);
		}

		Crane(g, { -hl - 13.0f, 0, back - 8.0f }, 25.0f, std::min(hl + 14.0f, 46.0f));
		Press(g, { hl + 15.0f, 0, -hw - 9.5f }, -0.7f);
		g.Fumes.push_back({ Fume::Steam, { hl + 15.0f, 7.0f, -hw - 9.5f }, { 0, 1, 0 }, 1.0f });

		// Pylons.
		for (const Flood& flood : StadiumFloods(g.Stadium, g.P))
		{
			const glm::vec3 ahead = glm::normalize(flood.Target - flood.Position);
			const glm::vec3 foot(flood.Position.x - ahead.x * 1.4f, 0.0f, flood.Position.z - ahead.z * 1.4f);
			FlatMesh& props = g.Flat("Props:pylons");
			Truss(props, foot, { foot.x, flood.Position.y + 1.0f, foot.z }, 0.55f, 1.5f, 0.07f, Rust, { 1, 0, 0 });
			props.Box(foot + glm::vec3(0, 0.3f, 0), { 1.1f, 0.3f, 1.1f }, glm::mat3(1.0f), Concrete);
			FloodBank(props, g.Uv("Flood"), flood);
		}

		for (const float side : { -1.0f, 1.0f })
		{
			Fire(g, { side * (hl + 6.3f), 0, -hw - 4.0f });
			Fire(g, { side * (hl + 8.5f), 0, hw + 3.4f });
			Fire(g, { side * hl * 0.42f, 0, hw + 5.0f });
		}

		// Somebody is always cutting something.
		for (const float side : { -1.0f, 1.0f })
		{
			const glm::vec3 at(side * wide * 0.86f, CarHeight * levels + 2.2f, back + 1.4f);
			g.Fumes.push_back({ Fume::Sparks, at, glm::normalize(glm::vec3(-side * 0.4f, 0.4f, 1.0f)), 1.2f, glm::vec3(1.0f), 3.1f + side });
			Lamp arc;
			arc.Position = at + glm::vec3(0, 0.3f, 0.6f);
			arc.Color = { 0.6f, 0.78f, 1.0f };
			arc.Intensity = 40.0f;
			arc.Range = 12.0f;
			arc.Flicker = 1.0f;
			g.Lamps.push_back(arc);
		}

		// Cables of bulbs from pylon to pylon behind the terraces, sagging.
		const glm::vec3 a(-wide - 3.0f, 10.5f, far - 7.0f);
		const glm::vec3 b(-setsWide * 0.5f - 0.4f, 13.0f, sets.z);
		const glm::vec3 c(setsWide * 0.5f + 0.4f, 13.0f, sets.z);
		const glm::vec3 d(wide + 3.0f, 10.5f, far - 7.0f);

		for (const auto& [from, to] : { std::pair{ a, b }, std::pair{ c, d } })
		{
			Rope(g.Flat("Props:pylons"), from, to, 1.1f, 0.018f, Black, 14);

			for (int k = 1; k < 14; ++k)
			{
				const float t = static_cast<float>(k) / 14.0f;
				const glm::vec3 at = glm::mix(from, to, t) - glm::vec3(0, 4.4f * t * (1.0f - t) + 0.12f, 0);
				g.Flat("Glows:bulbs").Lathe({ { 0.0f, -0.07f }, { 0.05f, -0.045f }, { 0.06f, 0.0f }, { 0.035f, 0.05f }, { 0.0f, 0.07f } }, 10, GlowWarm, at);

				if (k % 4 == 2)
				{
					Lamp bulb;
					bulb.Position = at - glm::vec3(0, 0.2f, 0);
					bulb.Color = { 1.0f, 0.72f, 0.42f };
					bulb.Intensity = 16.0f;
					bulb.Range = 9.0f;
					bulb.NightOnly = true;
					g.Lamps.push_back(bulb);
				}
			}
		}

		Tube(g.Flat("Props:pylons"), { a.x, 0, a.z }, a + glm::vec3(0, 0.2f, 0), 0.09f, 10, RustDark);
		Tube(g.Flat("Props:pylons"), { d.x, 0, d.z }, d + glm::vec3(0, 0.2f, 0), 0.09f, 10, RustDark);

		// The rest of the East Side: tenements and stacks round the yard.
		for (int k = 0; k < 26; ++k)
		{
			const float t = static_cast<float>(k) / 26.0f * 2.0f * Pi;
			const glm::vec2 out(std::cos(t), std::sin(t));
			const glm::vec3 foot(out.x * (hl + 82.0f + g.Random(0.0f, 14.0f)), 0, out.y * (hw + 78.0f + g.Random(0.0f, 14.0f)) + 4.0f);
			Tower(g, "Facade:city", foot, { g.Random(7.0f, 12.0f), g.Random(6.0f, 10.0f) }, g.Random(14.0f, 38.0f), std::array{ 1, 4, 1, 6 }[static_cast<std::size_t>(g.Pick(4))], g.Random(-0.3f, 0.3f));
		}

		for (const float x : { -0.7f, 0.2f, 1.1f })
		{
			const glm::vec3 foot(x * (hl + 30.0f), 0, back - 48.0f);
			FlatMesh stack;
			stack.Lathe({ { 2.6f, 0.0f }, { 2.0f, 30.0f }, { 1.75f, 44.0f }, { 1.95f, 44.3f }, { 1.95f, 45.4f }, { 1.6f, 45.4f }, { 1.6f, 40.0f } }, 28, Brick, foot);
			stack.SmoothNormals(35.0f);
			g.Flat("Props:roofs").Append(stack);
			g.Fumes.push_back({ Fume::Smoke, foot + glm::vec3(0, 46.0f, 0), { 0.3f, 1, 0 }, 5.0f });
		}

		// Wire round the yard.
		for (const float side : { -1.0f, 1.0f })
		{
			const float x = side * (hl + 21.0f);
			FlatMesh& props = g.Flat("Props:pylons");

			for (float z = -hw - 20.0f; z < hw + 48.0f; z += 4.0f)
			{
				Tube(props, { x, 0, z }, { x, 3.2f, z }, 0.045f, 8, Steel);
			}

			Tube(props, { x, 3.15f, -hw - 20.0f }, { x, 3.15f, hw + 48.0f }, 0.03f, 6, Steel, false);
			const float z0 = -hw - 20.0f;
			const float z1 = hw + 48.0f;
			g.Uv("Netting:yard").Quad({ x, 0, z0 }, { x, 0, z1 }, { x, 3.15f, z1 }, { x, 3.15f, z0 }, { 0, 3.15f }, { z1 - z0, 3.15f }, { z1 - z0, 0 }, { 0, 0 }, { -side, 0, 0 });
		}

		for (int k = 0; k < 10; ++k)
		{
			g.Flags.push_back({ g.Random(-wide, wide) * 0.94f, CarHeight * static_cast<float>(1 + k % levels) + 0.06f, far - 2.05f * (static_cast<float>(k % levels) + 0.5f), 0.0f });
		}
	}

} // namespace SuperStrikers::Grounds
