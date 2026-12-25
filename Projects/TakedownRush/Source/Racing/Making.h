#pragma once

#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Runtime/Procedural/FlatMesh.h"
#include "Engine/Runtime/Procedural/PreparedContent.h"
#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Runtime/Procedural/UvMesh.h"

#include <cstdint>

// The engine's tools for meshes, textures and materials made in code, and what the racer's
// cars, props and roadsides are painted with.
namespace TakedownRush
{

	using namespace Engine::Procedural;
	using Swim::Jobs::AtShutdown;
	using Swim::Jobs::ForEachTask;

	// Swatches of the vehicle palette (CarModel.cpp paints them).
	enum Swatch : std::uint8_t
	{
		SwPaint = 0,
		SwPaintDark,
		SwGlass,
		SwChrome,
		SwTrim,
		SwTire,
		SwRim,
		SwHeadlight,
		SwTaillight,
		SwIndicator,
		SwInterior,
		SwGrille,
		SwStripe,
		SwMetalDark,
		SwLightRed,
		SwLightBlue,
		SwGold,
		SwSilver,
		SwBronze,
		SwWood,
		SwTaxiSign,
		SwTrailer,
		SwPlate,
		SwAccent,
		SwCarbon,
		SwFlame,
		SwDuo,		 // The second colour of a car that always has two (the Interceptor's doors).
		SwBadge,	 // Its shield.
		SwLivery,	 // Body panels under accents: SwLivery + (LiveryBits - 1) says which patterns run over them.
		SwCount = SwLivery + 15
	};

	// The accent patterns cut into a car's paint; the palette shows some and not others (CarAccents).
	enum LiveryBits : std::uint8_t
	{
		LiveryFactory = 1,
		LiveryStripes = 2,
		LiveryFlash = 4,
		LiveryTwoTone = 8,
	};

} // namespace TakedownRush
