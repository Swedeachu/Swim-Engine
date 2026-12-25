#include "Racing/CarDamage.h"

#include "Engine/Systems/Renderer/Runtime/MeshDeform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>

namespace TakedownRush
{

	namespace
	{

		glm::vec3 P(const Swim::Render::StandardVertex& v)
		{
			return { v.Position[0], v.Position[1], v.Position[2] };
		}

		bool InCell(const Swim::Render::StandardVertex& v, int swatch)
		{
			const int u = static_cast<int>(std::floor(v.TexCoord0[0] * static_cast<float>(PaletteGrid)));
			const int w = static_cast<int>(std::floor(v.TexCoord0[1] * static_cast<float>(PaletteGrid)));
			return u == swatch % PaletteGrid && w == swatch / PaletteGrid;
		}

		// The rim left in a broken window: exactly the swatch centre, which no intact pane uses
		// on all three corners, so a broken window is never broken again.
		bool IsRim(const Swim::Render::StandardVertex& v)
		{
			const glm::vec2 rim = SwatchUv(SwGlass);
			return v.TexCoord0[0] == rim.x && v.TexCoord0[1] == rim.y;
		}

		float Unit(std::uint32_t& state)
		{
			state = state * 1664525u + 1013904223u;
			return static_cast<float>(state >> 8) / 16777216.0f;
		}

		// -1..1 in soft folds, about `size` metres apart.
		float Folds(const glm::vec3& p, float size, std::uint32_t seed)
		{
			std::uint32_t state = seed * 2654435761u + 11u;
			float sum = 0.0f;

			for (int i = 0; i < 3; ++i)
			{
				const glm::vec3 way = glm::normalize(glm::vec3(Unit(state), Unit(state), Unit(state)) * 2.0f - 1.0f + glm::vec3(0.001f));
				sum += std::sin(glm::dot(p, way) * (6.2832f / size) * (0.7f + 0.6f * Unit(state)) + 6.2832f * Unit(state));
			}

			return sum / 3.0f;
		}

		struct Dent
		{
			glm::vec3 Point{ 0.0f };
			glm::vec3 Push{ 0.0f };
			float Radius = 0.8f;
			float Crumple = 0.45f; // Of the depth, in folds.
			std::uint32_t Seed = 1;
		};

		// Not MeshDeform::Dent: that one shakes each vertex by itself, and the windows, lamps and
		// plates lie only millimetres above the paint, which then came through them in patches. Here
		// all that is at one place moves the same way.
		bool Press(Engine::ProceduralMeshes::MeshData& mesh, const Dent& dent)
		{
			const float depth = glm::length(dent.Push);

			if (depth < 1e-5f)
			{
				return false;
			}

			const glm::vec3 axis = dent.Push / depth;
			const glm::vec3 across = glm::normalize(glm::cross(axis, std::abs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
			bool moved = false;

			for (auto& v : mesh.Vertices)
			{
				const glm::vec3 p = P(v);
				const float d = glm::length(p - dent.Point);

				if (d >= dent.Radius)
				{
					continue;
				}

				const float t = 1.0f - d / dent.Radius;
				const float w = t * t * (3.0f - 2.0f * t);
				const glm::vec3 to = p + dent.Push * (w * (1.0f + dent.Crumple * Folds(p, 0.85f, dent.Seed))) +
									 across * (depth * 0.25f * dent.Crumple * w * Folds(p, 0.85f, dent.Seed + 17u));
				v.Position = { to.x, to.y, to.z };
				moved = true;
			}

			return moved;
		}

		// One mesh for each material again.
		std::map<int, Engine::ProceduralMeshes::MeshData> SplitParts(const Engine::ProceduralMeshes::MeshData& mesh)
		{
			constexpr std::uint32_t none = 0xffffffffu;
			std::map<int, Engine::ProceduralMeshes::MeshData> parts;
			std::map<int, std::vector<std::uint32_t>> moved;

			for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
			{
				const auto& corner = mesh.Vertices[mesh.Indices[i]];
				const int swatch = CarPartOf(SwatchAt({ corner.TexCoord0[0], corner.TexCoord0[1] }));
				Engine::ProceduralMeshes::MeshData& part = parts[swatch];
				std::vector<std::uint32_t>& places = moved[swatch];
				places.resize(mesh.Vertices.size(), none);

				for (std::size_t k = i; k < i + 3; ++k)
				{
					std::uint32_t& place = places[mesh.Indices[k]];

					if (place == none)
					{
						place = static_cast<std::uint32_t>(part.Vertices.size());
						part.Vertices.push_back(mesh.Vertices[mesh.Indices[k]]);
					}

					part.Indices.push_back(place);
				}
			}

			return parts;
		}

	} // namespace

	void DentedBody::BreakGlass(const glm::vec3& towards, float spread, const glm::vec3& point, std::uint32_t seed, std::vector<GlassBit>& bits)
	{
		struct Pane
		{
			std::array<glm::vec3, 3> Corners;
			glm::vec3 Normal;
		};

		std::vector<Pane> panes;
		const glm::vec3 centre = (Lo + Hi) * 0.5f;
		Engine::MeshDeform::RemoveTriangles(Mesh,
			[&](const Swim::Render::StandardVertex& a, const Swim::Render::StandardVertex& b, const Swim::Render::StandardVertex& c)
			{
				if (!InCell(a, SwGlass) || !InCell(b, SwGlass) || !InCell(c, SwGlass) || (IsRim(a) && IsRim(b) && IsRim(c)))
				{
					return false;
				}

				glm::vec3 n = glm::cross(P(b) - P(a), P(c) - P(a));

				if (glm::length(n) < 1e-9f)
				{
					return false;
				}

				n = glm::normalize(n);
				const glm::vec3 middle = (P(a) + P(b) + P(c)) / 3.0f;
				const glm::vec3 out = glm::normalize(middle - centre + glm::vec3(1e-4f));

				if (glm::dot(n, out) < 0.0f)
				{
					n = -n; // Face outward.
				}

				const bool facing = glm::dot(n, towards) > 1.0f - spread;
				const bool near = glm::length(middle - point) < 0.9f;

				if (!facing && !near)
				{
					return false;
				}

				panes.push_back({ { P(a), P(b), P(c) }, n });
				return true;
			});

		const glm::vec2 rimUv = SwatchUv(SwGlass);
		const glm::vec2 holeUv = SwatchUv(SwInterior);
		std::uint32_t state = seed * 747796405u + 2891336453u;

		for (const Pane& pane : panes)
		{
			Engine::MeshDeform::ShatterDesc shatter;
			// Struck near the hit if it was on this pane, otherwise somewhere off centre.
			const glm::vec3 middle = (pane.Corners[0] + pane.Corners[1] + pane.Corners[2]) / 3.0f;
			const float w0 = 0.2f + Unit(state);
			const float w1 = 0.2f + Unit(state);
			const float w2 = 0.2f + Unit(state);
			const glm::vec3 somewhere = (pane.Corners[0] * w0 + pane.Corners[1] * w1 + pane.Corners[2] * w2) / (w0 + w1 + w2);
			shatter.Impact = glm::length(middle - point) < 0.9f ? point : somewhere;
			shatter.Spokes = 6;
			shatter.Rings = 2;
			shatter.Seed = state;
			const std::vector<Engine::MeshDeform::GlassShard> shards = Engine::MeshDeform::ShatterPane(pane.Corners, shatter);

			for (const Engine::MeshDeform::GlassShard& shard : shards)
			{
				if (shard.Ring == shatter.Rings - 1)
				{
					// Crazed glass left round the frame.
					Engine::MeshDeform::AppendShard(Mesh, shard, pane.Normal, rimUv, 0.0f);
					continue;
				}

				// The hole: dark cabin behind.
				Engine::MeshDeform::AppendShard(Mesh, shard, pane.Normal, holeUv, -0.004f);

				if (bits.size() < 96)
				{
					GlassBit bit;
					bit.Position = shard.Centroid;
					bit.Velocity = pane.Normal * (1.0f + 2.5f * Unit(state)) + glm::vec3(0.0f, 1.5f + Unit(state), 0.0f);
					bit.Size = std::clamp(std::sqrt(shard.Area) * 0.35f, 0.025f, 0.1f);
					bits.push_back(bit);
				}
			}
		}

		if (!panes.empty())
		{
			Changed = true;
		}
	}

	void DentedBody::Hit(const glm::vec3& point, const glm::vec3& push, bool breakGlass, std::uint32_t seed, std::vector<GlassBit>& bits)
	{
		if (Mesh.Vertices.empty())
		{
			return;
		}

		const float depth = glm::length(push);
		Dent dent;
		dent.Point = point;
		dent.Push = push;
		dent.Radius = 0.55f + depth * 2.5f;
		dent.Seed = seed;

		if (depth > 0.005f && Press(Mesh, dent))
		{
			Changed = true;
		}

		if (breakGlass && depth > 1e-5f)
		{
			BreakGlass(-push / depth, 0.45f, point, seed, bits);
		}
	}

	void DentedBody::Wreck(const glm::vec3& direction, float strength, std::uint32_t seed, std::vector<GlassBit>& bits)
	{
		if (Mesh.Vertices.empty())
		{
			return;
		}

		const float s = std::clamp(strength, 0.2f, 1.0f);
		glm::vec3 shove = glm::length(direction) > 1e-4f ? glm::normalize(direction) : glm::vec3(0.0f, 0.0f, 1.0f);
		const glm::vec3 half = (Hi - Lo) * 0.5f;
		const glm::vec3 centre = (Lo + Hi) * 0.5f;
		// The struck face: where a ray from the centre against the shove leaves the box.
		const glm::vec3 a = glm::abs(shove) / glm::max(half, glm::vec3(0.05f));
		const float t = 1.0f / std::max({ a.x, a.y, a.z, 1e-4f });
		const glm::vec3 struck = centre - shove * t;
		std::uint32_t state = seed * 2654435761u + 7u;
		Dent dent;
		dent.Point = struck;
		dent.Push = shove * (0.18f + 0.3f * s);
		dent.Radius = 0.9f + 0.6f * s;
		dent.Crumple = 0.6f;
		dent.Seed = seed;
		Press(Mesh, dent);

		// Lesser creases round the body and a sagging roof.
		for (int i = 0; i < 4; ++i)
		{
			const glm::vec3 at = Lo + (Hi - Lo) * glm::vec3(Unit(state), 0.35f + 0.6f * Unit(state), Unit(state));
			const glm::vec3 in = glm::normalize(centre - at + glm::vec3(0.0f, 0.001f, 0.0f));
			dent.Point = at;
			dent.Push = in * (0.06f + 0.1f * s * Unit(state));
			dent.Radius = 0.5f + 0.4f * Unit(state);
			dent.Seed = seed + 101u * static_cast<std::uint32_t>(i + 1);
			Press(Mesh, dent);
		}

		dent.Point = glm::vec3(centre.x, Hi.y, centre.z);
		dent.Push = glm::vec3(0.0f, -(0.05f + 0.12f * s), 0.0f);
		dent.Radius = 1.1f;
		dent.Seed = seed + 999u;
		Press(Mesh, dent);

		BreakGlass(-shove, 2.5f, struck, seed, bits); // Every pane.
		Changed = true;
	}

	std::shared_ptr<const DentedBody> WholeBody(Engine::Scene& scene, BodyStyle style)
	{
		struct Made
		{
			CarGeometry From;
			std::shared_ptr<const DentedBody> Body;
		};

		static std::array<Made, static_cast<std::size_t>(BodyStyle::Count)> bodies;
		Made& made = bodies[static_cast<std::size_t>(style)];
		const CarGeometry& geometry = GetCarModel(scene, style).Geometry;

		if (!made.Body || made.From != geometry)
		{
			// Its parts in one mesh: a dent runs across all of them.
			auto fresh = std::make_shared<DentedBody>();
			fresh->Lo = glm::vec3(1e30f);
			fresh->Hi = glm::vec3(-1e30f);

			for (const auto& part : geometry)
			{
				const auto first = static_cast<std::uint32_t>(fresh->Mesh.Vertices.size());
				fresh->Mesh.Vertices.insert(fresh->Mesh.Vertices.end(), part->Vertices.begin(), part->Vertices.end());
				std::transform(part->Indices.begin(), part->Indices.end(), std::back_inserter(fresh->Mesh.Indices), [first](std::uint32_t index) { return index + first; });
			}

			for (const auto& v : fresh->Mesh.Vertices)
			{
				fresh->Lo = glm::min(fresh->Lo, P(v));
				fresh->Hi = glm::max(fresh->Hi, P(v));
			}

			made = { geometry, std::move(fresh) };
		}

		return made.Body;
	}

	void CarDamage::Begin(Engine::Scene& scene, BodyStyle style, const std::string& key)
	{
		name = "Racing/CarDent/" + key;
		whole = WholeBody(scene, style);
		lo = whole->Lo;
		hi = whole->Hi;
		Reset();
	}

	void CarDamage::Reset()
	{
		current = {};
		knocks.clear();
		shown.clear();
		knocked = false;
		++life;
	}

	void CarDamage::Hit(const glm::vec3& point, const glm::vec3& push, bool breakGlass, std::uint32_t seed)
	{
		knocks.push_back({ point, push, 0.0f, seed, breakGlass });
		knocked = true;
	}

	void CarDamage::Wreck(const glm::vec3& direction, float strength, std::uint32_t seed)
	{
		knocks.push_back({ glm::vec3(0.0f), direction, std::max(strength, 0.01f), seed, true });
		knocked = true;
	}

	bool CarDamage::Update(Engine::RenderServices* render, std::vector<GlassBit>& bits)
	{
		bool fresh = false;

		if (work && work->IsReady())
		{
			Dented done = work->Take();

			if (done.Life == life)
			{
				current = std::move(done.Body);
				bits = std::move(done.Bits);

				if (current.Changed && render && render->Meshes)
				{
					shown.clear();

					for (auto& [swatch, asset] : done.Parts)
					{
						shown.push_back({ render->Meshes->Register(name + "/" + std::to_string(swatch), std::move(asset)), swatch });
					}

					current.Changed = false;
					fresh = true;
				}
			}
		}

		// One at a time; what comes in meanwhile is worked in together afterwards.
		if (whole && !knocks.empty() && !(work && work->IsActive()))
		{
			if (!work)
			{
				work = std::make_unique<Swim::Jobs::BackgroundTask<Dented>>();
			}

			work->Start("Car damage",
				[whole = whole, body = std::move(current), todo = std::move(knocks), life = life](const std::atomic<bool>& cancelled) mutable
				{
					Dented out;
					out.Life = life;
					out.Body = body.Mesh.Vertices.empty() ? *whole : std::move(body);

					for (const Knock& knock : todo)
					{
						if (cancelled)
						{
							return out;
						}

						if (knock.Strength > 0.0f)
						{
							out.Body.Wreck(knock.Push, knock.Strength, knock.Seed, out.Bits);
						}
						else
						{
							out.Body.Hit(knock.Point, knock.Push, knock.Glass, knock.Seed, out.Bits);
						}
					}

					if (out.Body.Changed)
					{
						Engine::MeshDeform::RecomputeCreaseNormals(out.Body.Mesh, 30.0f);
						Engine::ProceduralMeshes::GenerateTangents(out.Body.Mesh);

						for (const auto& [swatch, part] : SplitParts(out.Body.Mesh))
						{
							out.Parts.emplace_back(swatch, Engine::ProceduralMeshes::ToMeshAsset(part));
						}
					}

					return out;
				});
			current = {};
			knocks.clear();
		}

		return fresh;
	}

} // namespace TakedownRush
