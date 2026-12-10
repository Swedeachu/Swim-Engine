#pragma once
#include "Engine/Systems/Renderer/Visibility/DepthConvention.h"
#include "Engine/Systems/Renderer/Visibility/GpuViewRecord.h"

#include <array>

namespace Swim::Render
{

	// Inputs for BuildGpuViewRecord. ViewProjection is row-major (clip = M * p) and
	// maps visible depth to [0, 1], which holds for both conventional and reverse-Z
	// projections; an infinite far plane yields an always-passing far plane.
	struct RenderViewDesc
	{
		std::array<float, 16> ViewProjection{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		std::array<float, 3> CameraPosition{};
		float LodScale = 1.0f;
		float LodPixelError = 1.0f;
		float LodHysteresis = 0.25f;
		std::uint32_t Flags = 0; // GpuViewFlags.
		// Size culling (GpuViewRecord::MinSizeSquared); 0 leaves it off. Perspective views: drop
		// objects whose bounding-sphere radius is under this fraction of their distance from
		// CameraPosition. Orthographic views: drop objects whose radius is under MinWorldRadius.
		// MinRadiusRatio wins when both are set.
		float MinRadiusRatio = 0.0f;
		float MinWorldRadius = 0.0f;
		// How ViewProjection maps depth; Forward sets GpuViewFlags::ForwardDepth.
		DepthConvention Depth = CanonicalDepthConvention;
	};

	GpuViewRecord BuildGpuViewRecord(const RenderViewDesc& desc);

	// Row-major multiply helpers for building view-projection matrices on the CPU.
	std::array<float, 16> MultiplyRowMajor(const std::array<float, 16>& a, const std::array<float, 16>& b);
	// Orthographic projection (right-handed view looking down -Z) to clip depth [0, 1].
	std::array<float, 16> OrthographicRowMajor(float left, float right, float bottom, float top, float nearPlane, float farPlane);
	// Perspective projection (right-handed, looking down -Z) to clip depth [0, 1].
	std::array<float, 16> PerspectiveRowMajor(float verticalFov, float aspect, float nearPlane, float farPlane);
	// Canonical reverse-Z projections: near -> depth 1, far -> depth 0.
	std::array<float, 16> OrthographicReverseZRowMajor(float left, float right, float bottom, float top, float nearPlane, float farPlane);
	// Infinite far plane: depth = near / distance, which tends to 0.
	std::array<float, 16> PerspectiveReverseZRowMajor(float verticalFov, float aspect, float nearPlane);

} // namespace Swim::Render
