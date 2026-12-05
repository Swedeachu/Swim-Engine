#include "Engine/Systems/Replay/Runtime/SequencePictures.h"

namespace Engine
{

	ScreenTransition::Placement ToPlacement(const Swim::Replay::TransformState& t)
	{
		ScreenTransition::Placement p;
		p.X = t.X;
		p.Y = t.Y;
		p.Scale = t.Scale;
		p.ScaleX = t.ScaleX;
		p.ScaleY = t.ScaleY;
		p.Rotation = t.Rotation;
		p.AnchorX = t.AnchorX;
		p.AnchorY = t.AnchorY;
		p.Opacity = t.Opacity;
		p.CropLeft = t.CropLeft;
		p.CropTop = t.CropTop;
		p.CropRight = t.CropRight;
		p.CropBottom = t.CropBottom;
		return p;
	}

	void ApplySequencePictures(const Swim::Replay::EditView& view, PictureLayers& layers)
	{
		layers.Layers.clear();
		layers.Scene = ToPlacement(view.Transform);

		for (const auto& picture : view.Pictures)
		{
			PictureLayers::Layer layer;
			layer.Image = picture.Path;
			layer.Place = ToPlacement(picture.Transform);
			layer.Mix = static_cast<PictureLayers::Blend>(picture.Blend);
			layer.Under = picture.Below;
			layers.Layers.push_back(std::move(layer));
		}
	}

} // namespace Engine
