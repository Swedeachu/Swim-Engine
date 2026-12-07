#include "Game/Racing/Track.h"

#include <algorithm>

namespace Game::Racing
{

	namespace
	{

		// Name, region, scenery, layout, seed, radius, control points, roughness, hills, lanes
		// per side, lane width, shortcuts, tunnels, jumps, night, sky zenith, sky horizon, sun
		// colour, sun elevation, sun azimuth, fog, fog density, ground, wall, accent, exposure,
		// saturation, temperature.
		const TrackTheme Themes[TrackCount] = {
			{ "Sunset Boulevard", "Downtown", Scenery::City, Layout::Blocks, 11u, 420.0f, 10, 0.55f, 6.0f, 2, 4.2f, 2, 1, 1, false,
				{ 0.16f, 0.22f, 0.55f }, { 1.0f, 0.55f, 0.28f }, { 11.0f, 7.2f, 4.2f }, 11.0f, 250.0f, { 0.95f, 0.6f, 0.38f }, 0.0028f,
				{ 0.34f, 0.32f, 0.3f }, { 0.75f, 0.72f, 0.66f }, { 1.0f, 0.55f, 0.1f }, 2.4f, 1.3f, 18.0f },
			{ "Storm Harbor", "Docklands", Scenery::Harbor, Layout::Flowing, 23u, 480.0f, 18, 0.55f, 2.5f, 2, 4.2f, 2, 0, 2, false,
				{ 0.3f, 0.34f, 0.4f }, { 0.55f, 0.6f, 0.66f }, { 4.2f, 4.4f, 4.9f }, 40.0f, 120.0f, { 0.46f, 0.5f, 0.56f }, 0.0055f,
				{ 0.26f, 0.27f, 0.27f }, { 0.85f, 0.72f, 0.2f }, { 0.1f, 0.6f, 1.0f }, 2.9f, 0.95f, -8.0f, 0.85f, 0.0f },
			{ "Red Rock Canyon", "Badlands", Scenery::Canyon, Layout::Switchback, 37u, 520.0f, 13, 0.6f, 14.0f, 2, 4.3f, 2, 1, 2, false,
				{ 0.12f, 0.36f, 0.85f }, { 0.95f, 0.75f, 0.55f }, { 12.0f, 10.0f, 7.5f }, 48.0f, 200.0f, { 0.95f, 0.72f, 0.5f }, 0.002f,
				{ 0.72f, 0.38f, 0.2f }, { 0.62f, 0.4f, 0.28f }, { 1.0f, 0.85f, 0.2f }, 2.6f, 1.25f, 14.0f },
			{ "Glacier Pass", "High Alps", Scenery::Alpine, Layout::Switchback, 41u, 460.0f, 12, 0.5f, 22.0f, 2, 4.0f, 1, 2, 1, false,
				{ 0.1f, 0.3f, 0.9f }, { 0.75f, 0.86f, 1.0f }, { 11.0f, 11.0f, 10.5f }, 34.0f, 60.0f, { 0.8f, 0.88f, 1.0f }, 0.0026f,
				{ 0.92f, 0.94f, 0.98f }, { 0.55f, 0.58f, 0.62f }, { 0.95f, 0.1f, 0.1f }, 2.2f, 1.15f, -12.0f, 0.0f, 0.25f },
			{ "Lantern Gate", "Eastern Quarter", Scenery::Eastern, Layout::Blocks, 53u, 400.0f, 11, 0.6f, 4.0f, 2, 4.2f, 2, 1, 1, true,
				{ 0.02f, 0.02f, 0.07f }, { 0.26f, 0.1f, 0.2f }, { 1.4f, 1.5f, 2.2f }, 30.0f, 300.0f, { 0.28f, 0.12f, 0.24f }, 0.0032f,
				{ 0.14f, 0.13f, 0.13f }, { 0.42f, 0.12f, 0.1f }, { 1.0f, 0.18f, 0.12f }, 1.2f, 1.45f, -4.0f },
			{ "Palm Coast Highway", "Riviera", Scenery::Tropical, Layout::Flowing, 67u, 600.0f, 20, 0.6f, 10.0f, 2, 4.3f, 1, 1, 1, false,
				{ 0.25f, 0.22f, 0.62f }, { 1.0f, 0.5f, 0.45f }, { 11.5f, 6.5f, 5.0f }, 9.0f, 280.0f, { 0.95f, 0.55f, 0.55f }, 0.0024f,
				{ 0.8f, 0.72f, 0.5f }, { 0.92f, 0.92f, 0.88f }, { 0.1f, 0.85f, 0.85f }, 2.4f, 1.35f, 10.0f },
			{ "Rust Basin", "Oil Fields", Scenery::Refinery, Layout::Blocks, 71u, 440.0f, 10, 0.5f, 3.0f, 2, 4.2f, 2, 1, 2, false,
				{ 0.32f, 0.27f, 0.25f }, { 0.95f, 0.6f, 0.32f }, { 10.0f, 6.8f, 4.0f }, 16.0f, 160.0f, { 0.78f, 0.56f, 0.38f }, 0.0036f,
				{ 0.42f, 0.33f, 0.24f }, { 0.55f, 0.32f, 0.18f }, { 1.0f, 0.75f, 0.05f }, 2.3f, 1.15f, 24.0f },
			{ "Timber Valley", "Pine Ridge", Scenery::Forest, Layout::Flowing, 83u, 500.0f, 18, 0.65f, 16.0f, 2, 4.1f, 2, 0, 2, false,
				{ 0.14f, 0.38f, 0.88f }, { 0.72f, 0.85f, 0.95f }, { 11.0f, 10.4f, 8.5f }, 26.0f, 30.0f, { 0.62f, 0.74f, 0.78f }, 0.003f,
				{ 0.22f, 0.42f, 0.14f }, { 0.48f, 0.36f, 0.24f }, { 1.0f, 0.95f, 0.2f }, 2.6f, 1.3f, 4.0f },
			{ "Tuscan Hills", "Toscana", Scenery::Italian, Layout::Flowing, 97u, 520.0f, 16, 0.6f, 14.0f, 2, 4.0f, 2, 1, 2, false,
				{ 0.18f, 0.4f, 0.85f }, { 0.98f, 0.84f, 0.62f }, { 11.5f, 9.6f, 7.0f }, 24.0f, 230.0f, { 0.92f, 0.82f, 0.66f }, 0.0022f,
				{ 0.5f, 0.56f, 0.28f }, { 0.86f, 0.76f, 0.6f }, { 0.85f, 0.35f, 0.15f }, 2.6f, 1.3f, 14.0f },
			{ "Midnight Freeway", "Interstate 9", Scenery::Freeway, Layout::Flowing, 107u, 620.0f, 16, 0.55f, 8.0f, 3, 4.2f, 1, 2, 1, true,
				{ 0.01f, 0.015f, 0.05f }, { 0.08f, 0.1f, 0.22f }, { 1.2f, 1.3f, 1.9f }, 40.0f, 20.0f, { 0.08f, 0.1f, 0.18f }, 0.0028f,
				{ 0.1f, 0.12f, 0.1f }, { 0.6f, 0.6f, 0.62f }, { 1.0f, 0.65f, 0.1f }, 1.4f, 1.3f, -6.0f },
		};

	} // namespace

	const TrackTheme& GetTrackTheme(int index)
	{
		return Themes[std::clamp(index, 0, TrackCount - 1)];
	}

} // namespace Game::Racing
