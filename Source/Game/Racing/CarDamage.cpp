#include "Game/Racing/CarDamage.h"

#include "Engine/Systems/Renderer/Runtime/MeshDeform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace Game::Racing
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
		Engine::MeshDeform::DentDesc dent;
		dent.Point = point;
		dent.Push = push;
		dent.Radius = 0.55f + depth * 2.5f;
		dent.Crumple = 0.45f;
		dent.Seed = seed;
		dent.Keep = 0.08f;

		if (depth > 0.005f && Engine::MeshDeform::Dent(Mesh, dent) > 0)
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
		Engine::MeshDeform::DentDesc dent;
		dent.Point = struck;
		dent.Push = shove * (0.18f + 0.3f * s);
		dent.Radius = 0.9f + 0.6f * s;
		dent.Crumple = 0.6f;
		dent.Seed = seed;
		dent.Keep = 0.1f;
		Engine::MeshDeform::Dent(Mesh, dent);

		// Lesser creases round the body and a sagging roof.
		for (int i = 0; i < 4; ++i)
		{
			const glm::vec3 at = Lo + (Hi - Lo) * glm::vec3(Unit(state), 0.35f + 0.6f * Unit(state), Unit(state));
			const glm::vec3 in = glm::normalize(centre - at + glm::vec3(0.0f, 0.001f, 0.0f));
			dent.Point = at;
			dent.Push = in * (0.06f + 0.1f * s * Unit(state));
			dent.Radius = 0.5f + 0.4f * Unit(state);
			dent.Seed = seed + 101u * static_cast<std::uint32_t>(i + 1);
			Engine::MeshDeform::Dent(Mesh, dent);
		}

		dent.Point = glm::vec3(centre.x, Hi.y, centre.z);
		dent.Push = glm::vec3(0.0f, -(0.05f + 0.12f * s), 0.0f);
		dent.Radius = 1.1f;
		dent.Seed = seed + 999u;
		Engine::MeshDeform::Dent(Mesh, dent);

		BreakGlass(-shove, 2.5f, struck, seed, bits); // Every pane.
		Changed = true;
	}

	std::shared_ptr<const DentedBody> WholeBody(BodyStyle style)
	{
		struct Made
		{
			std::once_flag Once;
			std::shared_ptr<const DentedBody> Body;
		};

		static std::array<Made, static_cast<std::size_t>(BodyStyle::Count)> bodies;
		Made& made = bodies[static_cast<std::size_t>(style)];
		std::call_once(made.Once,
			[&]
			{
				auto fresh = std::make_shared<DentedBody>();
				fresh->Mesh = BuildCarBody(style, false).ToMeshData(1.2f);
				fresh->Lo = glm::vec3(1e30f);
				fresh->Hi = glm::vec3(-1e30f);

				for (const auto& v : fresh->Mesh.Vertices)
				{
					fresh->Lo = glm::min(fresh->Lo, P(v));
					fresh->Hi = glm::max(fresh->Hi, P(v));
				}

				made.Body = std::move(fresh);
			});
		return made.Body;
	}

	void CarDamage::Begin(BodyStyle style, const std::string& key)
	{
		name = "Racing/CarDent/" + key;
		whole = WholeBody(style);
		lo = whole->Lo;
		hi = whole->Hi;
		Reset();
	}

	void CarDamage::Reset()
	{
		current = {};
		knocks.clear();
		shown = {};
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
					shown = render->Meshes->Register(name, std::move(done.Asset));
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
						out.Asset = Engine::ProceduralMeshes::ToMeshAsset(out.Body.Mesh);
					}

					return out;
				});
			current = {};
			knocks.clear();
		}

		return fresh;
	}

} // namespace Game::Racing
