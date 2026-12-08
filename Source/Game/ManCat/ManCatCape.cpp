#include "Game/ManCat/ManCatCape.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace Game::ManCat
{

	namespace
	{

		constexpr float Step = 1.0f / 120.0f;
		constexpr int Iterations = 8;

		float Smooth01(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		glm::vec3 BindPosition(int row, int column)
		{
			// The top row sits on the shoulder guards and across the collar; below it the cloth falls
			// away over the back.
			const float t = float(row) / float(Cape::Rows - 1);
			const float f = float(column) / float(Cape::Columns - 1) * 2.0f - 1.0f;
			const float drape = std::sqrt(std::min(1.0f, t / 0.22f));
			return { f * (0.25f + 0.22f * t), 1.54f - 0.025f * f * f - 1.4f * t, 0.05f + 0.035f * (1.0f - f * f) + 0.13f * drape + 0.04f * t };
		}

		// What carries each column of the top row: the collar rides on the chest, the ends on the
		// collarbones (so the cape sits on the shoulders as they move, not on the arms' swing).
		Joint Anchor(int column)
		{
			const float f = float(column) / float(Cape::Columns - 1) * 2.0f - 1.0f;
			return f < -0.4f ? ShoulderL : (f > 0.4f ? ShoulderR : Chest);
		}

		int Index(int row, int column)
		{
			return row * Cape::Columns + column;
		}

		glm::vec3 Point(const glm::mat4& m, const glm::vec3& p)
		{
			return glm::vec3(m * glm::vec4(p, 1.0f));
		}

		// The cloth's frame at a particle: across, up, and out of its back.
		glm::mat3 Frame(const std::array<glm::vec3, Cape::Count>& p, int row, int column)
		{
			const int l = std::max(column - 1, 0);
			const int r = std::min(column + 1, Cape::Columns - 1);
			const int u = std::max(row - 1, 0);
			const int d = std::min(row + 1, Cape::Rows - 1);
			glm::vec3 x = p[Index(row, r)] - p[Index(row, l)];
			glm::vec3 y = p[Index(u, column)] - p[Index(d, column)];
			const float lx = glm::length(x);
			const float ly = glm::length(y);
			x = lx > 1e-5f ? x / lx : glm::vec3(1, 0, 0);
			y = ly > 1e-5f ? y / ly : glm::vec3(0, 1, 0);
			glm::vec3 n = glm::cross(x, y);
			const float ln = glm::length(n);
			n = ln > 1e-5f ? n / ln : glm::vec3(0, 0, 1);
			y = glm::normalize(glm::cross(n, x));
			return glm::mat3(x, y, n);
		}

	} // namespace

	Engine::ProceduralMeshes::SkinnedMeshData Cape::BuildMesh()
	{
		Engine::ProceduralMeshes::SkinnedMeshData data;

		for (int r = 0; r < Rows; ++r)
		{
			for (int c = 0; c < Columns; ++c)
			{
				const glm::vec3 p = BindPosition(r, c);
				data.Mesh.AddVertex({ p.x, p.y, p.z }, { 0.0f, 0.0f, 1.0f }, { float(c) / float(Columns - 1), float(r) / float(Rows - 1) });
				Swim::Render::SkinInfluence influence;
				influence.Joints = { static_cast<std::uint16_t>(Index(r, c)), 0, 0, 0 };
				influence.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
				data.Influences.push_back(influence);
			}
		}

		for (int r = 0; r + 1 < Rows; ++r)
		{
			for (int c = 0; c + 1 < Columns; ++c)
			{
				const auto a = static_cast<std::uint32_t>(Index(r, c));
				const auto b = static_cast<std::uint32_t>(Index(r, c + 1));
				const auto d = static_cast<std::uint32_t>(Index(r + 1, c));
				const auto e = static_cast<std::uint32_t>(Index(r + 1, c + 1));
				// Facing +Z (out of the wearer's back).
				data.Mesh.AddTriangle(a, d, b);
				data.Mesh.AddTriangle(b, d, e);
			}
		}

		Engine::ProceduralMeshes::GenerateTangents(data.Mesh);
		data.JointCount = Count;
		data.Height = 1.5f;
		return data;
	}

	glm::vec3 Cape::Pin(int column, const JointMatrices& joints, const glm::mat4& world) const
	{
		const glm::vec3 bind = BindPosition(0, column);
		const Joint anchor = Anchor(column);
		return Point(world * joints[anchor], bind - BindPositions()[anchor]);
	}

	void Cape::Reset(const JointMatrices& joints, const glm::mat4& world)
	{
		for (int r = 0; r < Rows; ++r)
		{
			for (int c = 0; c < Columns; ++c)
			{
				const Joint anchor = Anchor(c);
				const glm::vec3 p = Point(world * joints[anchor], BindPosition(r, c) - BindPositions()[anchor]);
				position[Index(r, c)] = previous[Index(r, c)] = p;
			}
		}

		accumulator = 0.0f;
		ready = true;
		limbsReady = false;
	}

	void Cape::Update(float dt, const JointMatrices& joints, const glm::mat4& world, const Motion& motion)
	{
		if (!ready || motion.Teleported || glm::length(Pin(Columns / 2, joints, world) - position[Index(0, Columns / 2)]) > 2.0f)
		{
			Reset(joints, world);
		}

		time += dt;
		accumulator = std::min(accumulator + dt, Step * 8.0f);
		const int steps = int(accumulator / Step);

		const auto restAcross = [&](int r) { return glm::length(BindPosition(r, 1) - BindPosition(r, 0)); };
		const float down = glm::length(BindPosition(1, 0) - BindPosition(0, 0)) * 0.98f;

		struct Sphere
		{
			glm::vec3 Centre;
			float Radius;
		};

		const auto at = [&](Joint joint, const glm::vec3& local) { return Point(world * joints[joint], local); };
		// The torso: chest, shoulder blades, the spine and the seat.
		const std::array<Sphere, 7> torso = { {
			{ at(Chest, { 0.0f, 0.04f, -0.02f }), 0.18f },
			{ at(Chest, { 0.0f, 0.16f, 0.0f }), 0.16f },
			{ at(Chest, { -0.13f, 0.1f, 0.0f }), 0.12f },
			{ at(Chest, { 0.13f, 0.1f, 0.0f }), 0.12f },
			{ at(Spine, { 0.0f, 0.0f, -0.01f }), 0.16f },
			{ at(Pelvis, { 0.0f, -0.02f, 0.0f }), 0.18f },
			{ at(Pelvis, { 0.0f, -0.12f, 0.03f }), 0.15f },
		} };

		// The limbs as capsules: thighs, shins, feet, upper arms, forearms.
		constexpr int Limbs = 9;
		const std::array<std::pair<Joint, Joint>, Limbs> bones = { {
			{ ThighL, ShinL },
			{ ShinL, FootL },
			{ ThighR, ShinR },
			{ ShinR, FootR },
			{ ArmL, ForearmL },
			{ ForearmL, HandL },
			{ ArmR, ForearmR },
			{ ForearmR, HandR },
			{ Pelvis, Neck },
		} };
		constexpr std::array<float, Limbs> radii = { 0.105f, 0.08f, 0.105f, 0.08f, 0.085f, 0.07f, 0.085f, 0.07f, 0.1f };
		std::array<glm::vec3, Limbs * 2> limbs{};

		for (int i = 0; i < Limbs; ++i)
		{
			limbs[std::size_t(i * 2)] = at(bones[std::size_t(i)].first, glm::vec3(0.0f));
			limbs[std::size_t(i * 2 + 1)] = at(bones[std::size_t(i)].second, glm::vec3(0.0f));
		}

		// The feet a little past the ankle joint (the toes).
		const glm::vec3 forward = -glm::normalize(glm::vec3((world * joints[Pelvis])[2]));
		limbs[3] += forward * 0.08f;
		limbs[7] += forward * 0.08f;

		const glm::vec3 collar = Pin(Columns / 2, joints, world);

		if (!limbsReady)
		{
			limbsBefore = limbs;
			collarBefore = collar;
			limbsReady = true;
		}

		// The body's own speed (the air the caller gives is relative to it).
		const glm::vec3 bodyVelocity = dt > 1e-4f ? (collar - collarBefore) / dt : glm::vec3(0.0f);
		const glm::vec3 air = motion.Wind + bodyVelocity;

		// The wing shape gliding: from the neck down the spine, out to the wrists and the ankles.
		const glm::vec3 shoulderL = at(ArmL, glm::vec3(0.0f));
		const glm::vec3 shoulderR = at(ArmR, glm::vec3(0.0f));
		const glm::vec3 handL = at(HandL, { 0.0f, -0.06f, 0.0f });
		const glm::vec3 handR = at(HandR, { 0.0f, -0.06f, 0.0f });
		const glm::vec3 footL = at(FootL, glm::vec3(0.0f));
		const glm::vec3 footR = at(FootR, glm::vec3(0.0f));
		const glm::vec3 neck = 0.5f * (shoulderL + shoulderR);
		const glm::vec3 feet = 0.5f * (footL + footR);
		const glm::vec3 back = glm::normalize(glm::vec3((world * joints[Chest])[2]));
		const glm::vec3 side = glm::normalize(glm::vec3((world * joints[Chest])[0]));
		const glm::vec3 hips = at(Pelvis, glm::vec3(0.0f));
		const glm::vec3 nape = at(Chest, { 0.0f, 0.2f, 0.0f });
		const glm::vec3 lowerBack = glm::normalize(glm::vec3((world * joints[Pelvis])[2]));
		const float airSpeed = glm::length(motion.Wind);

		// Where the rows under the pins lie on the body as posed (the yoke over the shoulders).
		std::array<glm::vec3, Columns * 2> yoke{};

		for (int r = 1; r <= 2; ++r)
		{
			for (int c = 0; c < Columns; ++c)
			{
				yoke[std::size_t((r - 1) * Columns + c)] = Point(world * joints[Chest], BindPosition(r, c) - BindPositions()[Chest]);
			}
		}

		// The cloth's normal at a particle (out of the wearer's back), from its neighbours.
		const auto normalAt = [&](int r, int c)
		{
			const glm::vec3 x = position[Index(r, std::min(c + 1, Columns - 1))] - position[Index(r, std::max(c - 1, 0))];
			const glm::vec3 y = position[Index(std::max(r - 1, 0), c)] - position[Index(std::min(r + 1, Rows - 1), c)];
			const glm::vec3 n = glm::cross(x, y);
			const float l = glm::length(n);
			return l > 1e-6f ? n / l : back;
		};

		for (int step = 0; step < steps; ++step)
		{
			accumulator -= Step;
			const float blend = float(step + 1) / float(std::max(steps, 1));
			const float clock = time - dt * (1.0f - blend);
			const glm::vec3 gravity(0.0f, -9.8f, 0.0f);

			for (int r = 1; r < Rows; ++r)
			{
				const float t = float(r) / float(Rows - 1);

				for (int c = 0; c < Columns; ++c)
				{
					const int i = Index(r, c);
					const float f = float(c) / float(Columns - 1);
					const glm::vec3 velocity = (position[i] - previous[i]) / Step;
					// Gusts travelling down the cloth and across it, stronger toward the hem and the
					// faster the air; two scales of them, so it snaps as well as billows.
					const float wave = std::sin(clock * 8.5f - t * 7.0f + f * 2.3f) + 0.55f * std::sin(clock * 17.0f - t * 13.0f - f * 4.1f) +
									   0.3f * std::sin(clock * 3.1f + f * 1.7f);
					const float lift = std::sin(clock * 6.3f - t * 5.0f + f * 3.7f);
					const glm::vec3 gust = (back * wave * 0.55f + side * lift * 0.3f + glm::vec3(0.0f, 0.25f * lift, 0.0f)) * (0.6f + 0.8f * t) * (1.0f + 0.12f * airSpeed);
					const glm::vec3 relative = air + gust - velocity;
					const glm::vec3 n = normalAt(r, c);
					// Pressure where the air meets the cloth square on, a little skin drag along it.
					const glm::vec3 pressure = n * glm::dot(n, relative) * (1.5f + 0.7f * t);
					const glm::vec3 drag = relative * 0.35f;
					const glm::vec3 acceleration = gravity + pressure + drag;
					const glm::vec3 next = position[i] + (position[i] - previous[i]) * 0.99f + acceleration * Step * Step;
					previous[i] = position[i];
					position[i] = next;
				}
			}

			const std::array<glm::vec3, Limbs * 2> swept = [&]
			{
				std::array<glm::vec3, Limbs * 2> out{};

				for (std::size_t k = 0; k < out.size(); ++k)
				{
					out[k] = glm::mix(limbsBefore[k], limbs[k], blend);
				}

				return out;
			}();

			for (int c = 0; c < Columns; ++c)
			{
				position[Index(0, c)] = previous[Index(0, c)] = Pin(c, joints, world);
			}

			for (int iteration = 0; iteration < Iterations; ++iteration)
			{
				const auto keep = [&](int a, int b, float rest, float stiffness)
				{
					glm::vec3 delta = position[b] - position[a];
					const float length = glm::length(delta);

					if (length < 1e-6f)
					{
						return;
					}

					const float error = (length - rest) / length * stiffness;
					const bool pinnedA = a < Columns;
					const bool pinnedB = b < Columns;

					if (pinnedA && pinnedB)
					{
						return;
					}

					if (pinnedA)
					{
						position[b] -= delta * error;
					}
					else if (pinnedB)
					{
						position[a] += delta * error;
					}
					else
					{
						position[a] += delta * error * 0.5f;
						position[b] -= delta * error * 0.5f;
					}
				};

				for (int r = 0; r < Rows; ++r)
				{
					const float rest = restAcross(r);

					for (int c = 0; c < Columns; ++c)
					{
						if (c + 1 < Columns)
						{
							keep(Index(r, c), Index(r, c + 1), rest, 1.0f);
						}

						if (r + 1 < Rows)
						{
							keep(Index(r, c), Index(r + 1, c), down, 1.0f);

							if (c + 1 < Columns)
							{
								const float diagonal = std::sqrt(down * down + rest * rest);
								keep(Index(r, c), Index(r + 1, c + 1), diagonal, 0.4f);
								keep(Index(r, c + 1), Index(r + 1, c), diagonal, 0.4f);
							}
						}

						// Bending, down and across: soft, so it folds and ripples but never creases
						// back over itself and twists.
						if (r + 2 < Rows)
						{
							keep(Index(r, c), Index(r + 2, c), down * 2.0f, 0.18f);
						}

						if (c + 2 < Columns)
						{
							keep(Index(r, c), Index(r, c + 2), rest * 2.0f, 0.22f);
						}
					}
				}

				for (int r = 1; r < Rows; ++r)
				{
					const float t = float(r) / float(Rows - 1);

					for (int c = 0; c < Columns; ++c)
					{
						glm::vec3& p = position[Index(r, c)];

						if (motion.Glide > 0.01f)
						{
							const float f = float(c) / float(Columns - 1) * 2.0f - 1.0f;
							const float a = std::abs(f);
							const glm::vec3 shoulder = f < 0.0f ? shoulderL : shoulderR;
							const glm::vec3 hand = f < 0.0f ? handL : handR;
							const glm::vec3 foot = f < 0.0f ? footL : footR;
							const glm::vec3 edge = t < 0.45f ? glm::mix(shoulder, hand, t / 0.45f) : glm::mix(hand, foot, (t - 0.45f) / 0.55f);
							const glm::vec3 centre = glm::mix(neck, feet, t);
							// The membrane bellies with the air under it and the trailing edge
							// ripples; the leading edge (shoulder to wrist) holds firm.
							const float speed = std::clamp(airSpeed / 18.0f, 0.3f, 1.3f);
							const float ripple = std::sin(time * 19.0f - t * 11.0f + f * 3.0f) * 0.03f * t * t * speed + std::sin(time * 11.0f - t * 6.0f) * 0.015f * t;
							// Clear of the legs: toward the feet the membrane rides above them by more
							// than a leg's thickness (pulled onto them, the legs push it off again
							// every step and the hem thrashes).
							const float clear = 0.05f + 0.16f * Smooth01((t - 0.35f) / 0.4f) * (1.0f - 0.6f * a);
							const glm::vec3 target =
								glm::mix(centre, edge, a) + back * (0.12f * (1.0f - a * a) * std::sin(3.14159f * t) * speed + clear + ripple);
							const float hold = 0.28f * (1.0f - 0.55f * std::clamp((t - 0.55f) / 0.45f, 0.0f, 1.0f) * (1.0f - 0.5f * a));
							p += (target - p) * (hold * motion.Glide);
						}

						for (const Sphere& sphere : torso)
						{
							const glm::vec3 offset = p - sphere.Centre;
							const float distance = glm::length(offset);
							const float radius = sphere.Radius + 0.025f;

							if (distance < radius && distance > 1e-5f)
							{
								p = sphere.Centre + offset / distance * radius;
							}
						}

						const glm::vec3 beforeLimbs = p;

						for (int k = 0; k < Limbs; ++k)
						{
							const glm::vec3 a = swept[std::size_t(k * 2)];
							const glm::vec3 b = swept[std::size_t(k * 2 + 1)];
							const glm::vec3 ab = b - a;
							const float s = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
							const glm::vec3 closest = a + ab * s;
							glm::vec3 offset = p - closest;
							float distance = glm::length(offset);
							const float radius = radii[std::size_t(k)] + 0.03f;

							if (distance < radius)
							{
								// Out the back of the limb when the cloth sits right on its axis.
								if (distance < 1e-4f)
								{
									offset = back;
									distance = 1.0f;
								}

								p = closest + offset / distance * radius;
							}
						}

						// Friction on the limbs: a push out of a leg moves the cloth, it does not
						// fling it (Verlet would keep the push as speed).
						if (p != beforeLimbs)
						{
							previous[Index(r, c)] += (p - beforeLimbs) * 0.7f;
						}

						// The yoke: the rows under the pins lie over the shoulders and upper back.
						if (r <= 2)
						{
							const float pull = (r == 1 ? 0.6f : 0.25f) * (1.0f - 0.7f * motion.Glide);
							p += (yoke[std::size_t((r - 1) * Columns + c)] - p) * pull;
						}

						// Never through the body: behind the line from the hips to the nape, by the
						// body's half depth across its width, wrapping a little round the sides.
						const glm::vec3 axis = nape - hips;
						const float span = std::max(glm::dot(axis, axis), 1e-4f);
						const float along = std::clamp(glm::dot(p - hips, axis) / span, -0.6f, 1.0f);
						const glm::vec3 spine = hips + axis * std::max(along, 0.0f);
						const glm::vec3 behind = along < 0.0f ? lowerBack : back; // Below the hips: behind the legs.
						const glm::vec3 offset = p - spine;
						const float lateral = std::abs(glm::dot(offset, side));
						const float depth = glm::dot(offset, behind);
						const float need = lateral < 0.26f ? 0.13f : std::max(-0.12f, 0.13f - (lateral - 0.26f) * 1.1f);

						if (depth < need && lateral < 0.5f)
						{
							p += behind * (need - depth);
						}
					}
				}
			}
		}

		limbsBefore = limbs;
		collarBefore = collar;
	}

	void Cape::ComputePalette(Palette& palette, const glm::mat4& world) const
	{
		palette.resize(Count);
		std::array<glm::vec3, Count> bind;

		for (int r = 0; r < Rows; ++r)
		{
			for (int c = 0; c < Columns; ++c)
			{
				bind[Index(r, c)] = BindPosition(r, c);
			}
		}

		const glm::mat4 toLocal = glm::inverse(world);

		for (int r = 0; r < Rows; ++r)
		{
			for (int c = 0; c < Columns; ++c)
			{
				const int i = Index(r, c);
				const glm::mat3 current = Frame(position, r, c);
				const glm::mat3 rest = Frame(bind, r, c);
				glm::mat4 m(current * glm::transpose(rest));
				m[3] = glm::vec4(position[i], 1.0f);
				m = toLocal * m * glm::translate(glm::mat4(1.0f), -bind[i]);

				for (int row = 0; row < 3; ++row)
				{
					for (int col = 0; col < 4; ++col)
					{
						palette[i][static_cast<std::size_t>(row * 4 + col)] = m[col][row];
					}
				}
			}
		}
	}

} // namespace Game::ManCat
