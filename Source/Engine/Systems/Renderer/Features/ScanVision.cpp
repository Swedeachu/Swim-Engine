#include "Engine/Systems/Renderer/Features/ScanVision.h"

#include <algorithm>
#include <span>

namespace Engine
{

	void ScanVision::Record(RenderFeatureContext& context)
	{
		const auto& view = context.View();

		if (Settings.Amount <= 0.001f || view.Width == 0 || view.Height == 0)
		{
			return;
		}

		using Float4 = std::array<float, 4>;

		struct FrameData
		{
			Float4 Forward, Right, Up, Camera;
			Float4 DepthRow, ClipRow; // The view-projection's z and w rows: depth to distance.
			Float4 Tint;			  // rgb, w: amount.
			Float4 Edge;			  // rgb, w: strength.
			Float4 Origin;			  // xyz, w: pulse radius.
			Float4 Pulse;			  // rgb, w: strength.
			Float4 Params;			  // x: edge range, y: pulse width, z: grid spacing, w: time.
			std::uint32_t Size[4];
		} frame{};

		const auto& vp = view.ViewProjection;
		const auto& s = Settings;
		frame.Forward = { view.Forward[0], view.Forward[1], view.Forward[2], view.TanHalfFovX };
		frame.Right = { view.Right[0], view.Right[1], view.Right[2], view.TanHalfFovY };
		frame.Up = { view.Up[0], view.Up[1], view.Up[2], 0.0f };
		frame.Camera = { view.Position[0], view.Position[1], view.Position[2], 1.0f };
		frame.DepthRow = { vp[8], vp[9], vp[10], vp[11] };
		frame.ClipRow = { vp[12], vp[13], vp[14], vp[15] };
		frame.Tint = { s.Tint[0], s.Tint[1], s.Tint[2], std::clamp(s.Amount, 0.0f, 1.0f) };
		frame.Edge = { s.EdgeColor[0], s.EdgeColor[1], s.EdgeColor[2], std::max(s.EdgeStrength, 0.0f) };
		frame.Origin = { s.Origin[0], s.Origin[1], s.Origin[2], s.PulseRadius };
		frame.Pulse = { s.PulseColor[0], s.PulseColor[1], s.PulseColor[2], std::max(s.PulseStrength, 0.0f) };
		frame.Params = { std::max(s.EdgeRange, 1.0f), std::max(s.PulseWidth, 0.05f), std::max(s.GridSpacing, 0.0f), view.Time };
		frame.Size[0] = view.Width;
		frame.Size[1] = view.Height;

		const auto buffer = context.Graph().CreateUpload(std::as_bytes(std::span(&frame, 1)), "Scan vision frame", Swim::Rhi::BufferUsage::Storage, 16);
		const auto output = context.CreateColorTarget("Scan vision");
		context.Compute("ScanVision")
			.Buffer("Frame", buffer)
			.Texture("Color", context.Color())
			.Texture("Depth", context.Depth())
			.Storage("Output", output)
			.Dispatch(view.Width, view.Height);
		context.SetColor(output);
	}

} // namespace Engine
