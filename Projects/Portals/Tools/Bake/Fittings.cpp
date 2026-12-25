#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Shape.h"

#include "Chambers/PortalArt.h"
#include "Scenes/PortalEndlessShared.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Models/Fittings, a file for each part. Every part is as large as it is in a chamber, unless it says otherwise, and
// keeps to the collider that code gives it. "Signal" is what takes on a signal's colour.
namespace Portals::Bake
{

	using namespace PortalEndlessDetail;

	namespace
	{

		constexpr float Sides[] = { -1.0f, 1.0f };

		// Four bars around a square in the XZ plane.
		void AddFrame(Shape& shape, const std::string& material, float inner, float outer, float low, float high, float bevel)
		{
			for (const float side : Sides)
			{
				const float middle = side * (inner + outer) * 0.5f;
				const float half = (outer - inner) * 0.5f;
				shape.Box(material, { middle - half, low, -outer }, { middle + half, high, outer }, bevel);
				shape.Box(material, { -inner, low, middle - half }, { inner, high, middle + half }, bevel);
			}
		}

		// --- On the floor ---

		// A housing that the plate is sunk into.
		Shape PlateHousing()
		{
			constexpr float Outer = 1.24f;
			constexpr float Inner = 1.03f;
			constexpr float Middle = (Outer + Inner) * 0.5f;
			Shape shape;
			shape.Box("Plate Bed", { -Inner, 0.0f, -Inner }, { Inner, 0.012f, Inner }, 0.002f);

			for (const float side : Sides)
			{
				for (const float half : Sides)
				{
					// Two bars to a side, with a seam between them.
					const glm::vec3 size(0.198f, 0.068f, Inner - 0.012f);
					const glm::vec3 middle(side * Middle, 0.034f, half * (Inner * 0.5f + 0.004f));
					shape.Box("Steel", middle, size, 0.016f, glm::mat3(1.0f));
					shape.Box("Steel", { middle.z, middle.y, middle.x }, { size.z, size.y, size.x }, 0.016f, glm::mat3(1.0f));

					for (const float along : { 0.14f, 0.9f })
					{
						shape.Bolt("Chamber Door", { side * Middle, 0.069f, half * along }, 0.02f);
						shape.Bolt("Chamber Door", { half * along, 0.069f, side * Middle }, 0.02f);
					}

					// Corners with a light in each.
					const glm::vec3 corner(side * Middle, 0.0f, half * Middle);
					shape.Box("Steel", corner + glm::vec3(0.0f, 0.036f, 0.0f), { 0.21f, 0.072f, 0.21f }, 0.02f, glm::mat3(1.0f));
					shape.Box("Signal", corner + glm::vec3(0.0f, 0.06f, 0.0f), { 0.125f, 0.044f, 0.125f }, 0.014f, glm::mat3(1.0f));
				}

				shape.Box("Plate Bed", { side * Middle - 0.09f, 0.0f, -0.02f }, { side * Middle + 0.09f, 0.055f, 0.02f }, 0.002f);
				shape.Box("Plate Bed", { -0.02f, 0.0f, side * Middle - 0.09f }, { 0.02f, 0.055f, side * Middle + 0.09f }, 0.002f);
			}

			return shape;
		}

		// What sinks: around its middle.
		Shape PlateTop()
		{
			constexpr float Low = -0.06f;
			Shape shape;
			shape.Disc("Plate Bed", 0.9f, Low, 0.036f, 0.004f);
			shape.Hoop("Steel", 0.875f, PlateHalf, Low, 0.06f, 0.016f);
			shape.Disc("Signal", 0.5f, Low, 0.054f, 0.014f);
			shape.Hoop("Signal", 0.55f, 0.85f, Low, 0.054f, 0.014f);

			for (int i = 0; i < 24; ++i)
			{
				const float angle = glm::two_pi<float>() * float(i) / 24.0f;
				shape.Disc("Steel", 0.026f, 0.04f, 0.06f, 0.005f, { std::cos(angle) * 0.7f, 0.0f, std::sin(angle) * 0.7f }, 14);
			}

			shape.Hoop("Steel", 0.2f, 0.23f, 0.04f, 0.06f, 0.005f);
			return shape;
		}

		// Around its middle, as its collider.
		Shape Button()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.0f, 0.0f }, { 0.3f, 0.0f }, { 0.3f, 0.06f }, { 0.24f, 0.12f }, { 0.19f, 0.12f } }, 0.012f);
			shape.Disc("Plate Bed", 0.2f, 0.1f, 0.8f, 0.004f);

			for (int i = 0; i < 4; ++i)
			{
				const glm::mat3 turn = TurnY(90.0f * float(i));
				shape.Box("Steel", turn * glm::vec3(0.0f, 0.45f, 0.185f), { 0.27f, 0.62f, 0.09f }, 0.022f, turn);
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.45f, 0.228f), { 0.15f, 0.46f, 0.016f }, 0.006f, turn);
			}

			// A collar that the cap sinks into, with a line of light around it.
			shape.Lathe("Steel", { { 0.18f, 0.76f }, { 0.25f, 0.76f }, { 0.3f, 0.82f }, { 0.3f, 0.885f }, { 0.28f, 0.885f } }, 0.01f);
			shape.Hoop("Signal", 0.2f, 0.288f, 0.88f, 0.92f, 0.003f);
			shape.Lathe("Steel", { { 0.28f, 0.915f }, { 0.3f, 0.915f }, { 0.3f, 1.0f }, { 0.2f, 1.0f }, { 0.2f, 0.88f }, { 0.0f, 0.88f } }, 0.012f);
			shape.Bolts("Chamber Door", 6, 0.27f, 0.092f, 0.016f, 30.0f);
			shape.Move({ 0.0f, -ButtonHeight * 0.5f, 0.0f });
			return shape;
		}

		// Around its middle; it sinks into the button.
		Shape ButtonCap()
		{
			Shape shape;
			shape.Lathe("Signal", { { 0.18f, -0.07f }, { 0.18f, 0.03f }, { 0.165f, 0.052f }, { 0.13f, 0.064f }, { 0.07f, 0.07f }, { 0.0f, 0.07f } }, 0.02f);
			shape.Hoop("Steel", 0.17f, 0.188f, -0.07f, -0.02f, 0.005f);
			return shape;
		}

		// Hinged on +Z, thrown up around that side.
		Shape PadBase()
		{
			constexpr float Long = PadHalf * 1.1f;
			Shape shape;
			shape.Box("Plate Bed", { -PadHalf + 0.06f, 0.0f, -Long + 0.06f }, { PadHalf - 0.06f, 0.012f, Long - 0.06f }, 0.002f);

			for (const float side : Sides)
			{
				shape.Box("Steel", { side * (PadHalf - 0.07f) - 0.07f, 0.0f, -Long }, { side * (PadHalf - 0.07f) + 0.07f, 0.03f, Long }, 0.01f);
				shape.Box("Steel", { -PadHalf + 0.14f, 0.0f, side * (Long - 0.07f) - 0.07f }, { PadHalf - 0.14f, 0.03f, side * (Long - 0.07f) + 0.07f }, 0.01f);

				for (const float along : { -1.0f, -0.34f, 0.34f, 1.0f })
				{
					shape.Bolt("Chamber Door", { side * (PadHalf - 0.07f), 0.031f, along * (Long - 0.07f) }, 0.02f);
				}
			}

			return shape;
		}

		Shape PadFlap()
		{
			constexpr float Wide = PadHalf * 0.85f;
			constexpr float Long = PadHalf * 0.95f;
			Shape shape;
			shape.Box("Steel", { -Wide, -0.025f, -Long }, { Wide, 0.012f, Long }, 0.008f);
			shape.Box("Pad Flap", { -Wide + 0.25f, 0.0f, -Long + 0.02f }, { Wide - 0.25f, 0.025f, Long - 0.12f }, 0.01f);

			for (const float side : Sides)
			{
				const float middle = side * (Wide - 0.13f);
				shape.Box("Pad Flap", { middle - 0.11f, 0.0f, -Long + 0.02f }, { middle + 0.11f, 0.025f, -0.01f }, 0.01f);
				shape.Box("Pad Flap", { middle - 0.11f, 0.0f, 0.01f }, { middle + 0.11f, 0.025f, Long - 0.12f }, 0.01f);
				shape.Lathe("Chamber Door", { { 0.0f, -0.3f }, { 0.024f, -0.3f }, { 0.024f, 0.3f }, { 0.0f, 0.3f } }, 0.005f, 20,
					{ side * (Wide - 0.42f), 0.012f, Long - 0.055f }, TurnZ(90.0f));
			}

			return shape;
		}

		Shape UpdraftGrille()
		{
			constexpr float Outer = UpdraftRadius * 0.95f;
			Shape shape;
			shape.Disc("Emitter Inside", Outer - 0.02f, 0.0f, 0.007f, 0.001f);
			shape.Hoop("Steel", Outer - 0.09f, Outer, 0.0f, 0.02f, 0.006f);

			for (const float radius : { 0.38f, 0.62f, 0.86f, 1.1f })
			{
				shape.Hoop("Updraft Grille", radius - 0.018f, radius + 0.018f, 0.0f, 0.018f, 0.005f);
			}

			for (int i = 0; i < 16; ++i)
			{
				const glm::mat3 turn = TurnY(22.5f * float(i));
				shape.Box("Updraft Grille", turn * glm::vec3(0.0f, 0.008f, 0.77f), { 0.026f, 0.016f, 1.14f }, 0.004f, turn);
			}

			shape.Disc("Steel", 0.2f, 0.0f, 0.02f, 0.006f);
			shape.Bolts("Chamber Door", 16, Outer - 0.045f, 0.02f, 0.014f, 11.25f);
			return shape;
		}

		// A side of the basket along X, around its collider's middle. The other two fit between.
		Shape BasketWall(float length)
		{
			constexpr float Half = BasketHeight * 0.5f;
			const float end = length * 0.5f;
			Shape shape;
			shape.Box("Plate Bed", { -end + 0.02f, -Half, -0.035f }, { end - 0.02f, Half - 0.02f, 0.035f }, 0.004f);

			for (const float y : { -Half + 0.05f, Half - 0.05f })
			{
				shape.Box("Steel", { -end, y - 0.05f, -0.06f }, { end, y + 0.05f, 0.06f }, 0.014f);
			}

			for (int i = 0; i < 4; ++i)
			{
				const float x = (end - 0.05f) * (float(i) / 1.5f - 1.0f);
				shape.Box("Steel", { x - 0.05f, -Half + 0.09f, -0.058f }, { x + 0.05f, Half - 0.09f, 0.058f }, 0.014f);
			}

			for (int i = 0; i < 3; ++i)
			{
				const float x = (end - 0.05f) * (float(i) - 1.0f) / 1.5f;
				const float half = (end - 0.05f) / 3.0f - 0.085f;
				shape.Box("Chamber Door", { x - half, -Half + 0.14f, -0.047f }, { x + half, Half - 0.14f, 0.047f }, 0.012f);
			}

			shape.Box("Signal", { -end, Half - 0.004f, -0.06f }, { end, Half + 0.06f, 0.06f }, 0.018f);
			return shape;
		}

		Shape BasketFloor()
		{
			constexpr float Half = BasketHalf * 0.9f;
			constexpr float Each = Half * 2.0f / 3.0f;
			Shape shape;
			shape.Box("Plate Bed", { -Half, 0.0f, -Half }, { Half, 0.02f, Half }, 0.002f);

			for (int i = 0; i < 9; ++i)
			{
				const glm::vec3 middle(Each * float(i % 3 - 1), 0.02f, Each * float(i / 3 - 1));
				shape.Box("Signal", middle, { Each - 0.03f, 0.04f, Each - 0.03f }, 0.012f, glm::mat3(1.0f));
			}

			return shape;
		}

		// --- What carries one ---

		// Around its middle. It turns over as it comes up, so both faces are alike.
		Shape WalkwaySlab()
		{
			constexpr float Half = (SlabLength - SlabGap) * 0.5f;
			Shape shape;
			shape.Box("Plate Bed", { -WalkHalf + 0.05f, -0.07f, -Half + 0.03f }, { WalkHalf - 0.05f, 0.07f, Half - 0.03f }, 0.004f);

			for (const float side : Sides)
			{
				const float x = side * (WalkHalf - 0.09f);
				shape.Box("Steel", { x - 0.09f, -SlabHalfHeight, -Half }, { x + 0.09f, SlabHalfHeight, Half }, 0.02f);

				for (const float face : Sides)
				{
					for (const float along : Sides)
					{
						shape.Bolt("Chamber Door", { x, face * SlabHalfHeight, along * (Half - 0.12f) }, 0.022f, face < 0.0f ? TurnX(180.0f) : glm::mat3(1.0f));
					}
				}
			}

			// Three planks with a lip at both ends.
			constexpr float Wide = (WalkHalf - 0.18f) * 2.0f / 3.0f;

			for (int i = -1; i <= 1; ++i)
			{
				const float x = Wide * float(i);
				shape.Box("Walkway", { x - Wide * 0.5f + 0.01f, -SlabHalfHeight, -Half + 0.1f }, { x + Wide * 0.5f - 0.01f, SlabHalfHeight, Half - 0.1f }, 0.014f);
			}

			for (const float end : Sides)
			{
				shape.Box("Walkway", { -WalkHalf + 0.19f, -SlabHalfHeight, end * (Half - 0.045f) - 0.045f },
					{ WalkHalf - 0.19f, SlabHalfHeight, end * (Half - 0.045f) + 0.045f }, 0.014f);
			}

			return shape;
		}

		// Around its middle, as its light, which is only there while it works.
		Shape Platform()
		{
			constexpr float Half = PlatformHalf.x;
			constexpr float High = PlatformHalf.y;
			constexpr float Pane = Half * 0.9f;
			Shape shape;
			shape.Box("Plate Bed", { -Pane, -High + 0.05f, -Pane }, { Pane, High - 0.02f, Pane }, 0.004f);
			AddFrame(shape, "Steel", Pane, Half, -High, High, 0.03f);

			for (const float x : Sides)
			{
				for (const float z : Sides)
				{
					const glm::vec3 middle(x * Pane * 0.5f, High - 0.02f, z * Pane * 0.5f);
					shape.Box("Platform Pane", middle, { Pane - 0.02f, 0.056f, Pane - 0.02f }, 0.014f, glm::mat3(1.0f));
					shape.Bolt("Chamber Door", { x * (Half - 0.095f), High, z * (Half - 0.095f) }, 0.035f);

					// Ribs below, and what lifts it.
					shape.Box("Steel", { x * 0.95f - 0.06f, -High, -Pane }, { x * 0.95f + 0.06f, -High + 0.06f, Pane }, 0.01f);
				}
			}

			shape.Lathe("Steel", { { 0.0f, -High }, { 0.55f, -High }, { 0.62f, -High + 0.07f }, { 0.5f, -High + 0.07f } }, 0.012f);
			return shape;
		}

		Shape PlatformLight()
		{
			Shape shape;
			AddFrame(shape, "Signal", PlatformHalf.x - 0.03f, PlatformHalf.x * 1.01f, -0.03f, 0.03f, 0.008f);
			return shape;
		}

		// --- Doors and signs ---

		// The left one, around its middle: +X is where the two meet. The other is turned around.
		Shape DoorLeaf()
		{
			constexpr float Half = DoorHalf * 0.5f;
			constexpr float High = DoorHeight * 0.5f;
			Shape shape;
			shape.Box("Chamber Door", { -Half, -High, -0.15f }, { Half - 0.05f, High, 0.15f }, 0.01f);
			shape.Box("Plate Bed", { Half - 0.07f, -High, -0.11f }, { Half, High, 0.11f }, 0.004f);

			for (const float side : Sides)
			{
				// Rows of panels, a steel band across, and a stile along the gap.
				const auto panel = [&](const char* material, float fromX, float toX, float fromY, float toY, float out)
				{
					const float z = side * (out * 0.5f + 0.06f);
					const float half = out * 0.5f - 0.06f;
					shape.Box(material, { fromX, fromY, z - half }, { toX, toY, z + half }, 0.016f);
				};
				panel("Chamber Door", -Half, 0.74f, -High + 0.02f, -0.98f, 0.185f);
				panel("Chamber Door", -Half, 0.74f, -0.95f, -0.32f, 0.185f);
				panel("Chamber Door", -Half, 0.74f, 0.32f, 1.12f, 0.185f);
				panel("Chamber Door", -Half, 0.74f, 1.15f, High - 0.02f, 0.185f);
				panel("Steel", -Half, 0.74f, -0.29f, -0.12f, 0.2f);
				panel("Steel", -Half, 0.74f, 0.12f, 0.29f, 0.2f);
				panel("Plate Bed", -Half, 0.74f, -0.13f, 0.13f, 0.165f);
				panel("Steel", 0.77f, Half - 0.04f, -High, High, 0.2f);

				// A grip in the band.
				panel("Steel", 0.28f, 0.6f, -0.05f, 0.05f, 0.19f);

				for (const float y : { -1.8f, -1.0f, -0.2f, 0.2f, 1.0f, 1.8f })
				{
					shape.Bolt("Chamber Door", { 0.865f, y, side * 0.198f }, 0.026f, TurnX(side * 90.0f));
				}
			}

			return shape;
		}

		// On a wall whose way out is +Y, around the middle of its 5 cm.
		Shape SignRound()
		{
			Shape shape;
			shape.Hoop("Steel", 0.183f, 0.21f, -0.025f, 0.025f, 0.007f);
			shape.Disc("Signal", 0.186f, -0.025f, 0.017f, 0.012f);
			return shape;
		}

		Shape SignSquare(float half)
		{
			Shape shape;
			AddFrame(shape, "Steel", half - 0.026f, half, -0.025f, 0.025f, 0.007f);
			shape.Box("Signal", { -half + 0.025f, -0.025f, -half + 0.025f }, { half - 0.025f, 0.017f, half - 0.025f }, 0.012f);
			return shape;
		}

		Shape SignDiamond()
		{
			constexpr float Half = 0.21f * 0.78f;
			Shape shape;
			const glm::mat3 turn = TurnY(45.0f);

			for (int i = 0; i < 4; ++i)
			{
				const glm::mat3 side = turn * TurnY(90.0f * float(i));
				shape.Box("Steel", side * glm::vec3(0.0f, 0.0f, Half - 0.013f), { Half * 2.0f - 0.001f, 0.05f, 0.026f }, 0.007f, side);
			}

			shape.Box("Signal", { 0.0f, -0.004f, 0.0f }, { Half * 2.0f - 0.05f, 0.042f, Half * 2.0f - 0.05f }, 0.012f, turn);
			return shape;
		}

		// --- Cubes ---

		// 1 m each way: it is scaled. Two beams to a face, across those of the next one.
		Shape Cube()
		{
			Shape shape;
			shape.Box("Plate Bed", glm::vec3(-0.44f), glm::vec3(0.44f), 0.01f);

			for (int corner = 0; corner < 8; ++corner)
			{
				const glm::vec3 sign(corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f);
				shape.Box("Cube", sign * 0.405f, glm::vec3(0.19f), 0.02f, glm::mat3(1.0f));
			}

			for (int axis = 0; axis < 3; ++axis)
			{
				const int one = (axis + 1) % 3;
				const int two = (axis + 2) % 3;

				for (const float a : Sides)
				{
					// Edges, a little lower than the corners.
					for (const float b : Sides)
					{
						glm::vec3 middle(0.0f);
						middle[one] = a * 0.427f;
						middle[two] = b * 0.427f;
						glm::vec3 size(0.13f);
						size[axis] = 0.6f;
						shape.Box("Cube", middle, size, 0.022f, glm::mat3(1.0f));
					}

					// The face along `axis`.
					for (const float b : Sides)
					{
						glm::vec3 middle(0.0f);
						middle[axis] = a * 0.44f;
						middle[one] = b * 0.155f;
						glm::vec3 size(0.0f);
						size[axis] = 0.08f;
						size[one] = 0.27f;
						size[two] = 0.62f;
						shape.Box("Cube", middle, size, 0.022f, glm::mat3(1.0f));
					}
				}
			}

			return shape;
		}

		// The same size, for toys in any colour.
		Shape Block()
		{
			Shape shape;
			shape.Box("Signal", glm::vec3(-0.5f), glm::vec3(0.5f), 0.05f);

			for (int axis = 0; axis < 3; ++axis)
			{
				for (const float side : Sides)
				{
					glm::vec3 size(0.62f);
					size[axis] = 0.02f;
					glm::vec3 middle(0.0f);
					middle[axis] = side * 0.4925f;
					shape.Box("Signal", middle, size, 0.012f, glm::mat3(1.0f));
				}
			}

			return shape;
		}

		// Around the glass, from its lower end up; the pipe goes into its top.
		Shape Dispenser()
		{
			constexpr float Top = TubeLength;
			constexpr float Radius = TubeRadius;
			Shape shape;
			shape.Lathe("Steel", { { Radius - 0.02f, Top }, { Radius * 1.2f, Top }, { Radius * 1.2f, Top + 0.13f }, { Radius * 1.08f, Top + 0.19f },
				{ Radius, Top + 0.28f }, { 0.3f, Top + 0.28f } }, 0.02f, 80);
			shape.Disc("Emitter Inside", Radius, Top + 0.004f, Top + 0.02f, 0.002f);
			shape.Hoop("Chamber Door", 0.36f, 0.47f, Top + 0.26f, Top + 0.33f, 0.012f);

			for (int i = 0; i < 12; ++i)
			{
				const glm::mat3 turn = TurnY(30.0f * float(i));
				shape.Box("Plate Bed", turn * glm::vec3(0.0f, Top + 0.07f, Radius * 1.2f - 0.012f), { 0.2f, 0.05f, 0.03f }, 0.006f, turn);
			}

			shape.Bolts("Chamber Door", 12, 0.6f, Top + 0.281f, 0.024f);

			// Collars, three struts between them, and the hatch's hinges.
			shape.Hoop("Steel", Radius + 0.008f, Radius + 0.09f, -0.045f, 0.1f, 0.016f);
			shape.Hoop("Steel", Radius + 0.008f, Radius + 0.09f, Top - 0.1f, Top - 0.004f, 0.016f);

			for (int i = 0; i < 3; ++i)
			{
				const glm::mat3 turn = TurnY(120.0f * float(i) + 30.0f);
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, Top * 0.5f, Radius + 0.05f), { 0.09f, Top - 0.18f, 0.04f }, 0.012f, turn);
			}

			for (int i = 0; i < 6; ++i)
			{
				const glm::mat3 turn = TurnY(60.0f * float(i));
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.0f, Radius + 0.005f), { 0.16f, 0.06f, 0.15f }, 0.012f, turn);
			}

			return shape;
		}

		// --- Machines on walls: +Y is the way out ---

		Shape Receiver()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.0f, 0.0f }, { 0.575f, 0.0f }, { 0.575f, 0.05f }, { 0.53f, 0.12f }, { 0.4f, 0.12f }, { 0.34f, 0.06f }, { 0.0f, 0.06f } }, 0.014f);
			shape.Lathe("Signal", { { 0.3f, 0.05f }, { 0.3f, 0.13f }, { 0.27f, 0.152f }, { 0.0f, 0.158f } }, 0.012f);

			for (int i = 0; i < 8; ++i)
			{
				const glm::mat3 turn = TurnY(45.0f * float(i));
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.075f, 0.352f), { 0.05f, 0.05f, 0.09f }, 0.01f, turn);
			}

			shape.Bolts("Chamber Door", 8, 0.468f, 0.121f, 0.022f, 22.5f);
			return shape;
		}

		// 1 m across and tall: it grows as it is lit.
		Shape ReceiverLens()
		{
			Shape shape;
			shape.Lathe("Signal", { { 0.5f, -0.5f }, { 0.5f, 0.3f }, { 0.46f, 0.45f }, { 0.4f, 0.5f }, { 0.0f, 0.5f } }, 0.05f);
			return shape;
		}

		Shape RayEmitter()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.0f, 0.0f }, { 0.4f, 0.0f }, { 0.4f, 0.07f }, { 0.36f, 0.1f }, { 0.25f, 0.1f }, { 0.21f, 0.16f }, { 0.12f, 0.16f }, { 0.12f, 0.1f },
				{ 0.0f, 0.1f } }, 0.012f);
			shape.Lathe("Ray Lens", { { 0.1f, 0.08f }, { 0.1f, 0.17f }, { 0.08f, 0.19f }, { 0.045f, 0.2f }, { 0.0f, 0.2f } }, 0.01f, 40);

			for (int i = 0; i < 6; ++i)
			{
				const glm::mat3 turn = TurnY(60.0f * float(i));
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.105f, 0.285f), { 0.045f, 0.07f, 0.12f }, 0.01f, turn);
			}

			shape.Bolts("Chamber Door", 6, 0.345f, 0.099f, 0.018f, 0.0f);
			return shape;
		}

		Shape StreamEmitter()
		{
			constexpr float Outer = StreamRadius * 1.375f;
			constexpr float Inner = StreamRadius * 1.1f;
			Shape shape;
			shape.Lathe("Steel", { { Inner - 0.06f, 0.0f }, { Outer, 0.0f }, { Outer, 0.045f }, { Outer - 0.05f, 0.08f }, { Inner, 0.08f }, { Inner - 0.06f, 0.03f } }, 0.012f, 96);
			shape.Disc("Emitter Inside", Inner - 0.03f, 0.0f, 0.035f, 0.004f, glm::vec3(0.0f), 96);

			for (int i = 0; i < 9; ++i)
			{
				const glm::mat3 turn = TurnY(40.0f * float(i) + 20.0f);
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.07f, (Outer + Inner) * 0.5f - 0.01f), { 0.34f, 0.045f, 0.17f }, 0.012f, turn);
			}

			shape.Bolts("Chamber Door", 9, (Outer + Inner) * 0.5f - 0.01f, 0.08f, 0.026f, 10.0f);
			return shape;
		}

		// Along X, its light out of +Z: the only one on a wall whose up counts.
		Shape BridgeEmitter()
		{
			constexpr float Half = BridgeWidth * 0.5f;
			Shape shape;
			shape.Box("Bridge Slot", { -Half - 0.02f, -0.035f, 0.04f }, { Half + 0.02f, 0.035f, 0.16f }, 0.006f);
			shape.Box("Emitter Inside", { -Half - 0.15f, -0.31f, 0.0f }, { Half + 0.15f, 0.31f, 0.08f }, 0.01f);

			for (const float side : Sides)
			{
				shape.Box("Steel", { -Half - 0.08f, side * 0.13f - 0.05f, 0.0f }, { Half + 0.08f, side * 0.13f + 0.05f, 0.26f }, 0.016f);
				shape.Box("Steel", { -Half * 0.72f, side * 0.25f - 0.04f, 0.0f }, { Half * 0.72f, side * 0.25f + 0.04f, 0.18f }, 0.014f);

				for (const float x : { -0.66f, -0.22f, 0.22f, 0.66f })
				{
					shape.Box("Chamber Door", glm::vec3(x, side * 0.13f, 0.255f), { 0.3f, 0.05f, 0.02f }, 0.006f, glm::mat3(1.0f));
					shape.Bolt("Chamber Door", { x * 0.8f, side * 0.25f, 0.179f }, 0.018f, TurnX(90.0f));
				}

				for (int i = 0; i < 4; ++i)
				{
					const float high = 0.62f - 0.11f * float(i);
					const float deep = 0.3f - 0.03f * float(i);
					const glm::vec3 middle(side * (Half + 0.11f + 0.085f * float(i)), 0.0f, 0.15f);
					shape.Box(i == 1 ? "Bridge Light" : "Steel", middle, { i == 1 ? 0.03f : 0.065f, high, deep }, i == 1 ? 0.004f : 0.014f, glm::mat3(1.0f));
				}
			}

			return shape;
		}

		// --- What hangs or runs along a wall, as long as it takes ---

		// 1 m across and long, open at both ends: something always covers those. In any material.
		Shape Pipe()
		{
			Shape shape;
			shape.Lathe("Signal", { { 0.5f, -0.5f }, { 0.5f, 0.5f } }, 0.0f, 48);
			return shape;
		}

		// For a pipe that is 1 m across.
		Shape PipeFlange()
		{
			Shape shape;
			shape.Hoop("Steel", 0.48f, 0.64f, -0.07f, -0.006f, 0.014f);
			shape.Hoop("Steel", 0.48f, 0.64f, 0.006f, 0.07f, 0.014f);
			shape.Hoop("Plate Bed", 0.48f, 0.62f, -0.01f, 0.01f, 0.002f);

			for (int i = 0; i < 8; ++i)
			{
				const float angle = glm::two_pi<float>() * float(i) / 8.0f;
				shape.Disc("Chamber Door", 0.024f, -0.095f, 0.095f, 0.008f, { std::cos(angle) * 0.575f, 0.0f, std::sin(angle) * 0.575f }, 12);
			}

			return shape;
		}

		// The same, as tall as it is in a chamber.
		Shape PipeBand()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.49f, -0.07f }, { 0.625f, -0.07f }, { 0.625f, -0.02f }, { 0.58f, -0.012f }, { 0.58f, 0.012f }, { 0.625f, 0.02f }, { 0.625f, 0.07f },
				{ 0.49f, 0.07f } }, 0.01f, 40);
			return shape;
		}

		// 10 cm across, 1 m long, open like the pipe.
		Shape Rod()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.05f, -0.5f }, { 0.05f, 0.5f } }, 0.0f, 24);
			return shape;
		}

		// Hangs a rod: from the ceiling down.
		Shape RodFoot()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.05f, -0.1f }, { 0.07f, -0.1f }, { 0.085f, -0.045f }, { 0.14f, -0.035f }, { 0.14f, 0.0f } }, 0.006f, 32);

			for (int i = 0; i < 4; ++i)
			{
				const float angle = glm::half_pi<float>() * float(i);
				shape.Bolt("Chamber Door", { std::cos(angle) * 0.112f, -0.038f, std::sin(angle) * 0.112f }, 0.013f, TurnX(180.0f));
			}

			return shape;
		}

		// Its lower end, on top of a tube.
		Shape RodClamp()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.11f, -0.03f }, { 0.11f, 0.03f }, { 0.075f, 0.05f }, { 0.075f, 0.12f }, { 0.05f, 0.12f } }, 0.008f, 32);
			return shape;
		}

		// Holds a tube to a wall, which is on its +Y: around its middle.
		Shape VentArm()
		{
			Shape shape;
			shape.Box("Steel", { -0.055f, -0.13f, -0.055f }, { 0.055f, 0.1f, 0.055f }, 0.012f);
			shape.Box("Steel", { -0.13f, 0.09f, -0.13f }, { 0.13f, 0.145f, 0.13f }, 0.012f);
			shape.Box("Steel", { -0.1f, -0.145f, -0.1f }, { 0.1f, -0.095f, 0.1f }, 0.014f);

			for (const float x : Sides)
			{
				for (const float z : Sides)
				{
					shape.Bolt("Chamber Door", { x * 0.095f, 0.089f, z * 0.095f }, 0.016f, TurnX(180.0f));
				}

				shape.Box("Chamber Door", { x * 0.062f - 0.012f, -0.1f, -0.025f }, { x * 0.062f + 0.012f, 0.095f, 0.025f }, 0.006f);
			}

			return shape;
		}

		// The end of a suction tube widens like a trumpet, toward +Y.
		Shape VentFlare()
		{
			constexpr float Reach = 0.28f;
			constexpr float Thick = 0.016f;
			constexpr int Steps = 14;
			const auto radiusAt = [](float t) { return Arena::DuctRadius + 0.02f + 0.3f * t * t; };
			Shape shape;
			std::vector<glm::vec2> outline;

			for (int i = 0; i <= Steps; ++i)
			{
				const float t = float(i) / float(Steps);
				outline.push_back({ radiusAt(t), Reach * (2.0f * t - 1.0f) });
			}

			for (int i = Steps; i >= 0; --i)
			{
				const float t = float(i) / float(Steps);
				outline.push_back({ radiusAt(t) - Thick, Reach * (2.0f * t - 1.0f) + (i == Steps ? 0.006f : 0.0f) });
			}

			shape.Lathe("Steel", outline, 0.05f, 80);
			shape.Hoop("Chamber Door", radiusAt(0.4f) - 0.01f, radiusAt(0.55f) + 0.03f, -0.045f, 0.045f, 0.012f);
			shape.Bolts("Steel", 12, radiusAt(0.55f), 0.044f, 0.02f);
			return shape;
		}

		// Around where its light is, below the ceiling.
		Shape LampPanel()
		{
			Shape shape;

			for (const float side : Sides)
			{
				shape.Box("Steel", { -1.3f, -0.03f, side * 0.47f - 0.03f }, { 1.3f, 0.03f, side * 0.47f + 0.03f }, 0.01f);
				shape.Box("Steel", { side * 1.27f - 0.03f, -0.03f, -0.44f }, { side * 1.27f + 0.03f, 0.03f, 0.44f }, 0.01f);
				shape.Box("Steel", { side * 0.415f - 0.014f, -0.026f, -0.44f }, { side * 0.415f + 0.014f, 0.02f, 0.44f }, 0.006f);
			}

			shape.Box("Signal", { -1.245f, -0.018f, -0.445f }, { 1.245f, 0.02f, 0.445f }, 0.004f);
			return shape;
		}

		// The same, on a cable.
		Shape LampShade()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.5f, 0.035f }, { 0.5f, 0.02f }, { 0.55f, 0.02f }, { 0.55f, 0.09f }, { 0.5f, 0.15f }, { 0.4f, 0.21f }, { 0.27f, 0.25f }, { 0.12f, 0.265f },
				{ 0.12f, 0.3f }, { 0.0f, 0.3f } }, 0.012f);
			shape.Lathe("Signal", { { 0.0f, -0.04f }, { 0.36f, -0.034f }, { 0.44f, -0.015f }, { 0.475f, 0.03f }, { 0.505f, 0.04f } }, 0.03f);

			for (int i = 0; i < 8; ++i)
			{
				const glm::mat3 turn = TurnY(45.0f * float(i));
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.215f, 0.33f), { 0.022f, 0.07f, 0.26f }, 0.006f, turn * TurnX(24.0f));
			}

			return shape;
		}

		// A gel pipe's end: from the nozzle's opening up.
		Shape GelNozzle()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.42f, 0.09f }, { 0.42f, 0.05f }, { 0.54f, 0.05f }, { 0.625f, 0.13f }, { 0.625f, 0.34f }, { 0.55f, 0.44f }, { 0.52f, 0.55f }, { 0.44f, 0.55f } }, 0.014f, 80);
			shape.Lathe("Signal", { { 0.0f, 0.02f }, { 0.3f, 0.026f }, { 0.4f, 0.045f }, { 0.425f, 0.07f } }, 0.02f);

			for (int i = 0; i < 8; ++i)
			{
				const glm::mat3 turn = TurnY(45.0f * float(i));
				shape.Box("Chamber Door", turn * glm::vec3(0.0f, 0.235f, 0.622f), { 0.16f, 0.14f, 0.02f }, 0.008f, turn);
			}

			return shape;
		}

		// Holds a glowing rod's end: the rod goes up from it.
		Shape FuelSocket()
		{
			Shape shape;
			shape.Lathe("Steel", { { 0.0f, -0.1f }, { 0.15f, -0.1f }, { 0.17f, -0.07f }, { 0.17f, 0.05f }, { 0.13f, 0.09f }, { 0.1f, 0.09f } }, 0.01f, 40);
			return shape;
		}

		Shape FuelBand()
		{
			Shape shape;
			shape.Hoop("Steel", 0.1f, 0.21f, -0.15f, 0.15f, 0.014f);

			for (const float y : { -0.1f, 0.0f, 0.1f })
			{
				shape.Hoop("Steel", 0.2f, 0.25f, y - 0.025f, y + 0.025f, 0.008f);
			}

			return shape;
		}

		// In a lab behind glass, around its middle.
		Shape LabTank()
		{
			Shape shape;
			shape.Disc("Signal", 0.25f, -0.64f, 0.64f, 0.01f);
			shape.Lathe("Steel", { { 0.0f, 0.64f }, { 0.3f, 0.64f }, { 0.3f, 0.7f }, { 0.24f, 0.76f }, { 0.0f, 0.76f } }, 0.012f, 48);
			shape.Lathe("Steel", { { 0.0f, -0.7f }, { 0.3f, -0.7f }, { 0.3f, -0.63f }, { 0.26f, -0.6f }, { 0.0f, -0.6f } }, 0.012f, 48);

			for (int i = 0; i < 4; ++i)
			{
				const float angle = glm::half_pi<float>() * (float(i) + 0.5f);
				shape.Disc("Chamber Door", 0.014f, -0.62f, 0.66f, 0.002f, { std::cos(angle) * 0.275f, 0.0f, std::sin(angle) * 0.275f }, 12);
			}

			return shape;
		}

		// --- Sentries, and what is shot ---

		// Around its middle, looking along +Z; 1 m across, for it is scaled as it opens.
		Shape SentryEye()
		{
			Shape shape;
			const glm::mat3 ahead = TurnX(90.0f);
			shape.Lathe("Signal", { { 0.36f, -0.2f }, { 0.4f, 0.05f }, { 0.36f, 0.25f }, { 0.24f, 0.41f }, { 0.1f, 0.49f }, { 0.0f, 0.5f } }, 0.08f, 32, glm::vec3(0.0f), ahead);
			shape.Lathe("Steel", { { 0.0f, -0.4f }, { 0.36f, -0.4f }, { 0.5f, -0.2f }, { 0.5f, 0.1f }, { 0.4f, 0.14f }, { 0.36f, 0.0f } }, 0.03f, 32, glm::vec3(0.0f), ahead);
			return shape;
		}

		// Its muzzle toward +Z.
		Shape SentryArm()
		{
			Shape shape;
			const glm::mat3 ahead = TurnX(90.0f);
			shape.Box("Steel", { -0.04f, -0.04f, -0.21f }, { 0.04f, 0.04f, 0.03f }, 0.01f);
			shape.Box("Plate Bed", { -0.042f, -0.012f, -0.17f }, { 0.042f, 0.012f, -0.01f }, 0.003f);
			shape.Lathe("Steel", { { 0.03f, 0.02f }, { 0.03f, 0.05f }, { 0.02f, 0.06f }, { 0.02f, 0.15f }, { 0.031f, 0.155f }, { 0.031f, 0.21f }, { 0.017f, 0.21f }, { 0.017f, 0.16f },
				{ 0.0f, 0.16f } }, 0.004f, 24, glm::vec3(0.0f), ahead);
			shape.Box("Chamber Door", { -0.008f, 0.018f, 0.02f }, { 0.008f, 0.032f, 0.17f }, 0.003f);
			return shape;
		}

		// Where its ray ends.
		Shape SentryDot()
		{
			Shape shape;
			shape.Add("Signal", Engine::ProceduralMeshes::MakeSphere(0.5f, 20, 12));
			return shape;
		}

		// What the caster shoots, toward +Z, in a cube of 1 m: a drop with a long tail.
		Shape Bolt()
		{
			Shape shape;
			std::vector<glm::vec2> outline;
			constexpr int Steps = 24;

			for (int i = 0; i <= Steps; ++i)
			{
				const float t = float(i) / float(Steps);
				const float radius = 0.5f * std::pow(t, 0.8f) * std::sqrt(std::max(1.0f - std::pow(t, 5.0f), 0.0f)) * 1.12f;
				outline.push_back({ i == 0 || i == Steps ? 0.0f : std::min(radius, 0.5f), t - 0.5f });
			}

			shape.Lathe("Signal", outline, 0.02f, 32, glm::vec3(0.0f), TurnX(90.0f));
			return shape;
		}

	} // namespace

	void AddFittings(Swim::AssetBaker::Baker& baker)
	{
		baker.AddModelFolder(FittingsFolder,
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				PlateHousing().AddTo(model, "Plate Housing");
				PlateTop().AddTo(model, "Plate");
				Button().AddTo(model, "Button");
				ButtonCap().AddTo(model, "Button Cap");
				PadBase().AddTo(model, "Pad Base");
				PadFlap().AddTo(model, "Pad Flap");
				UpdraftGrille().AddTo(model, "Updraft Grille");
				BasketWall(BasketHalf * 2.0f + 0.12f).AddTo(model, "Basket Wall");
				BasketWall(BasketHalf * 2.0f - 0.12f).AddTo(model, "Basket Wall Between");
				BasketFloor().AddTo(model, "Basket Floor");
				WalkwaySlab().AddTo(model, "Walkway");
				Platform().AddTo(model, "Platform");
				PlatformLight().AddTo(model, "Platform Light");
				DoorLeaf().AddTo(model, "Door");
				SignRound().AddTo(model, "Sign Round");
				SignSquare(0.21f).AddTo(model, "Sign Square");
				SignDiamond().AddTo(model, "Sign Diamond");
				Cube().AddTo(model, "Cube");
				Block().AddTo(model, "Block");
				Dispenser().AddTo(model, "Dispenser");
				Receiver().AddTo(model, "Receiver");
				ReceiverLens().AddTo(model, "Receiver Lens");
				RayEmitter().AddTo(model, "Ray Emitter");
				StreamEmitter().AddTo(model, "Stream Emitter");
				BridgeEmitter().AddTo(model, "Bridge Emitter");
				Pipe().AddTo(model, "Pipe");
				PipeFlange().AddTo(model, "Pipe Flange");
				PipeBand().AddTo(model, "Pipe Band");
				Rod().AddTo(model, "Rod");
				RodFoot().AddTo(model, "Rod Foot");
				RodClamp().AddTo(model, "Rod Clamp");
				VentArm().AddTo(model, "Vent Arm");
				VentFlare().AddTo(model, "Vent Flare");
				LampPanel().AddTo(model, "Lamp Panel");
				LampShade().AddTo(model, "Lamp Shade");
				GelNozzle().AddTo(model, "Gel Nozzle");
				FuelSocket().AddTo(model, "Fuel Socket");
				FuelBand().AddTo(model, "Fuel Band");
				LabTank().AddTo(model, "Lab Tank");
				SentryEye().AddTo(model, "Sentry Eye");
				SentryArm().AddTo(model, "Sentry Arm");
				SentryDot().AddTo(model, "Sentry Dot");
				Bolt().AddTo(model, "Bolt");
			});
	}

} // namespace Portals::Bake
