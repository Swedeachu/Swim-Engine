#pragma once

#include "Engine/Systems/Renderer/Features/PictureLayers.h"
#include "Engine/Systems/Replay/EditPlayer.h"

namespace Engine
{

	// A clip transform as a screen placement (ScreenTransition, PictureLayers, TitleLayers).
	ScreenTransition::Placement ToPlacement(const Swim::Replay::TransformState& transform);

	// Shows an edit's picture clips (EditView::Pictures, bottom to top) on the layers: each
	// clip's image, keyed transform, opacity and blend, beneath the video when its track is
	// below the video's (around the video placed by EditView::Transform). Call every frame.
	void ApplySequencePictures(const Swim::Replay::EditView& view, PictureLayers& layers);

} // namespace Engine
