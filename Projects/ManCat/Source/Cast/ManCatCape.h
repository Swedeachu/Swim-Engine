#pragma once

#include "Cast/ManCatRig.h"

#include <array>

namespace ManCat
{

	// The cape: a verlet cloth pinned across the shoulders, kept off the body by spheres on the
	// torso and capsules on the limbs (swept through each frame, so a fast stride can't pass
	// through it). The air pushes on each patch of cloth by how squarely it meets it, with
	// gusts that travel down to the hem, so it billows and snaps. Gliding pulls it into wings
	// from the wrists to the ankles, loosely enough that the trailing edge still ripples. Drawn as a skinned grid with one joint per particle, so the GPU
	// skinning path does the deforming (and the normals follow the cloth's frame).
	class Cape
	{

	  public:

		static constexpr int Columns = 11;
		static constexpr int Rows = 16;
		static constexpr int Count = Columns * Rows;

		struct Motion
		{
			float Glide = 0.0f; // 0..1: how far into the wing shape.
			glm::vec3 Wind{ 0.0f };
			bool Teleported = false;
		};

		// Where the model of the cape has the joint of a point of the cloth.
		static glm::vec3 GetBindPosition(int row, int column);

		static int GetIndex(int row, int column) { return row * Columns + column; }

		// `joints`: the wearer's model-space joints; `world`: its entity transform.
		void Update(float dt, const JointMatrices& joints, const glm::mat4& world, const Motion& motion);

		// Relative to `world` (the entity that draws the cape).
		void ComputePalette(Palette& palette, const glm::mat4& world) const;

		bool IsReady() const { return ready; }

	  private:

		void Reset(const JointMatrices& joints, const glm::mat4& world);

		glm::vec3 Pin(int column, const JointMatrices& joints, const glm::mat4& world) const;

		std::array<glm::vec3, Count> position{};
		std::array<glm::vec3, Count> previous{};
		float accumulator = 0.0f;
		float time = 0.0f;
		bool ready = false;
		// Last frame's limb capsule ends and collar, to sweep the limbs and know the body's speed.
		std::array<glm::vec3, 18> limbsBefore{};
		glm::vec3 collarBefore{ 0.0f };
		bool limbsReady = false;

	};

} // namespace ManCat
