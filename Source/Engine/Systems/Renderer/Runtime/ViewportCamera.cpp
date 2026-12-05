#include "Engine/Systems/Renderer/Runtime/ViewportCamera.h"
#include "Engine/Systems/Renderer/Visibility/RenderViewDesc.h"

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{

		constexpr float Radians = 3.14159265358979f / 180.0f;

		struct Basis
		{
			std::array<float, 3> Right;
			std::array<float, 3> Up;
			std::array<float, 3> Forward;
		};

		Basis MakeBasis(float yawDegrees, float pitchDegrees)
		{
			const float yaw = yawDegrees * Radians;
			const float pitch = pitchDegrees * Radians;
			const std::array<float, 3> forward{ -std::sin(yaw) * std::cos(pitch), -std::sin(pitch), -std::cos(yaw) * std::cos(pitch) };
			const std::array<float, 3> right{ std::cos(yaw), 0.0f, -std::sin(yaw) };
			const std::array<float, 3> up{ right[1] * forward[2] - right[2] * forward[1], right[2] * forward[0] - right[0] * forward[2],
				right[0] * forward[1] - right[1] * forward[0] };
			return { right, up, forward };
		}

		float Dot(const std::array<float, 3>& a, const std::array<float, 3>& b)
		{
			return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		}

	} // namespace

	std::array<float, 3> OrbitCamera::Eye() const
	{
		const Basis basis = MakeBasis(Yaw, Pitch);
		const float back = Orthographic ? Far * 0.5f : std::max(Distance, Near * 2.0f);
		return { Target[0] - basis.Forward[0] * back, Target[1] - basis.Forward[1] * back, Target[2] - basis.Forward[2] * back };
	}

	OverlayView OrbitCamera::Build(float width, float height) const
	{
		const Basis basis = MakeBasis(Yaw, Pitch);
		const auto eye = Eye();
		OverlayView view;
		view.Width = std::max(width, 1.0f);
		view.Height = std::max(height, 1.0f);
		view.View = { basis.Right[0], basis.Right[1], basis.Right[2], -Dot(basis.Right, eye), basis.Up[0], basis.Up[1], basis.Up[2],
			-Dot(basis.Up, eye), -basis.Forward[0], -basis.Forward[1], -basis.Forward[2], Dot(basis.Forward, eye), 0.0f, 0.0f, 0.0f, 1.0f };
		const float aspect = view.Width / view.Height;
		const float nearPlane = std::max(Near, 1.0e-4f);

		if (Orthographic)
		{
			const float halfHeight = std::max(OrthographicHeight, 1.0e-4f) * 0.5f;
			view.Projection = Swim::Render::OrthographicReverseZRowMajor(
				-halfHeight * aspect, halfHeight * aspect, -halfHeight, halfHeight, nearPlane, std::max(Far, nearPlane * 2.0f));
		}
		else
		{
			view.Projection = Swim::Render::PerspectiveReverseZRowMajor(std::clamp(FieldOfView, 1.0f, 170.0f) * Radians, aspect, nearPlane);
		}

		return view;
	}

	void OrbitCamera::Orbit(float deltaXPixels, float deltaYPixels, float degreesPerPixel)
	{
		Yaw = std::fmod(Yaw - deltaXPixels * degreesPerPixel, 360.0f);
		Pitch = std::clamp(Pitch + deltaYPixels * degreesPerPixel, -90.0f, 90.0f);
	}

	void OrbitCamera::Pan(float deltaXPixels, float deltaYPixels, float viewHeightPixels)
	{
		const Basis basis = MakeBasis(Yaw, Pitch);
		const float visible =
			Orthographic ? OrthographicHeight : 2.0f * Distance * std::tan(std::clamp(FieldOfView, 1.0f, 170.0f) * Radians * 0.5f);
		const float perPixel = visible / std::max(viewHeightPixels, 1.0f);

		for (std::size_t i = 0; i < 3; ++i)
		{
			Target[i] += (-deltaXPixels * basis.Right[i] + deltaYPixels * basis.Up[i]) * perPixel;
		}
	}

	void OrbitCamera::Zoom(float steps, float factorPerStep)
	{
		const float scale = std::pow(std::max(factorPerStep, 1.0001f), -steps);
		Distance = std::clamp(Distance * scale, Near * 2.0f, Far * 0.5f);
		OrthographicHeight = std::clamp(OrthographicHeight * scale, 1.0e-3f, Far);
	}

	void OrbitCamera::SetTopDown()
	{
		Orthographic = true;
		Yaw = 0.0f;
		Pitch = 90.0f;
	}

	void OrbitCamera::Frame(const std::array<float, 3>& center, float radius)
	{
		Target = center;
		const float r = std::max(radius, 1.0e-3f);
		Distance = r / std::sin(std::clamp(FieldOfView, 1.0f, 170.0f) * Radians * 0.5f);
		OrthographicHeight = r * 2.0f;
	}

} // namespace Engine
