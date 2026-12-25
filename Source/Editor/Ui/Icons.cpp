#include "Editor/Ui/Icons.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace SwimEditor
{

	namespace
	{

		// Icons are drawn on a 16 by 16 board as distances to strokes and shapes.
		struct Board
		{
			float X = 0.0f;
			float Y = 0.0f;
			float Pixel = 1.0f; // Board units per pixel: strokes keep at least one.
			float Alpha = 0.0f;

			void Add(float distance) { Alpha = std::max(Alpha, std::clamp(0.5f - distance / Pixel, 0.0f, 1.0f)); }

			void Cut(float distance) { Alpha = std::min(Alpha, 1.0f - std::clamp(0.5f - distance / Pixel, 0.0f, 1.0f)); }

			static float Segment(float px, float py, float ax, float ay, float bx, float by)
			{
				const float dx = bx - ax;
				const float dy = by - ay;
				const float length = dx * dx + dy * dy;
				const float t = length > 0.0f ? std::clamp(((px - ax) * dx + (py - ay) * dy) / length, 0.0f, 1.0f) : 0.0f;
				return std::hypot(px - ax - t * dx, py - ay - t * dy);
			}

			float Half(float width) const { return std::max(width, Pixel) * 0.5f; }

			// Points as x, y pairs.
			void Stroke(std::initializer_list<float> points, float width = 1.3f, bool closed = false)
			{
				const float* p = points.begin();
				const std::size_t count = points.size() / 2;
				float distance = 1.0e9f;

				for (std::size_t i = 0; i + 1 < count + (closed ? 1 : 0); ++i)
				{
					const std::size_t a = i * 2;
					const std::size_t b = ((i + 1) % count) * 2;
					distance = std::min(distance, Segment(X, Y, p[a], p[a + 1], p[b], p[b + 1]));
				}

				Add(distance - Half(width));
			}

			float Polygon(std::initializer_list<float> points) const
			{
				const float* p = points.begin();
				const std::size_t count = points.size() / 2;
				float distance = 1.0e9f;
				bool inside = false;

				for (std::size_t i = 0, j = count - 1; i < count; j = i++)
				{
					const float ax = p[i * 2];
					const float ay = p[i * 2 + 1];
					const float bx = p[j * 2];
					const float by = p[j * 2 + 1];
					distance = std::min(distance, Segment(X, Y, ax, ay, bx, by));

					if ((ay > Y) != (by > Y) && X < (bx - ax) * (Y - ay) / (by - ay) + ax)
					{
						inside = !inside;
					}
				}

				return inside ? -distance : distance;
			}

			void Shape(std::initializer_list<float> points) { Add(Polygon(points)); }

			void Ring(float cx, float cy, float radius, float width = 1.3f)
			{
				Add(std::abs(std::hypot(X - cx, Y - cy) - radius) - Half(width));
			}

			void Disc(float cx, float cy, float radius) { Add(std::hypot(X - cx, Y - cy) - radius); }

			// Angles in degrees, clockwise from the right.
			void Arc(float cx, float cy, float radius, float from, float to, float width = 1.3f)
			{
				float angle = std::atan2(Y - cy, X - cx) * 57.29578f;

				while (angle < from)
				{
					angle += 360.0f;
				}

				if (angle <= to)
				{
					Add(std::abs(std::hypot(X - cx, Y - cy) - radius) - Half(width));
				}
			}

			void Box(float x0, float y0, float x1, float y1, float radius = 0.0f)
			{
				Add(BoxDistance(x0, y0, x1, y1, radius));
			}

			void BoxLine(float x0, float y0, float x1, float y1, float radius = 1.0f, float width = 1.3f)
			{
				Add(std::abs(BoxDistance(x0, y0, x1, y1, radius)) - Half(width));
			}

			float BoxDistance(float x0, float y0, float x1, float y1, float radius) const
			{
				const float qx = std::abs(X - (x0 + x1) * 0.5f) - (x1 - x0) * 0.5f + radius;
				const float qy = std::abs(Y - (y0 + y1) * 0.5f) - (y1 - y0) * 0.5f + radius;
				return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - radius;
			}
		};

		void Cube(Board& b)
		{
			b.Stroke({ 8, 1.8f, 13.5f, 4.8f, 13.5f, 11.2f, 8, 14.2f, 2.5f, 11.2f, 2.5f, 4.8f }, 1.3f, true);
			b.Stroke({ 2.5f, 4.8f, 8, 7.9f, 13.5f, 4.8f });
			b.Stroke({ 8, 7.9f, 8, 14.2f });
		}

		void Eye(Board& b)
		{
			const float upper = std::hypot(b.X - 8.0f, b.Y - 12.0f) - 8.0f;
			const float lower = std::hypot(b.X - 8.0f, b.Y - 4.0f) - 8.0f;
			b.Add(std::abs(std::max(upper, lower)) - b.Half(1.3f));
			b.Disc(8, 8, 2.1f);
		}

		void DrawIcon(Icon icon, Board& b)
		{
			switch (icon)
			{
			case Icon::Entity:
			case Icon::Mesh:
				Cube(b);
				break;
			case Icon::Model:
				Cube(b);
				b.Stroke({ 5.2f, 3.3f, 10.8f, 6.4f });
				break;
			case Icon::Folder:
				b.Shape({ 1.5f, 3, 6.3f, 3, 7.8f, 4.7f, 14.5f, 4.7f, 14.5f, 13, 1.5f, 13 });
				break;
			case Icon::FolderOpen:
				b.Shape({ 1.5f, 3, 6.3f, 3, 7.8f, 4.7f, 13, 4.7f, 13, 6.3f, 4.2f, 6.3f, 1.5f, 11.5f });
				b.Shape({ 4.8f, 7.3f, 15.5f, 7.3f, 12.7f, 13, 1.9f, 13 });
				break;
			case Icon::File:
				b.Stroke({ 3.5f, 1.8f, 9.3f, 1.8f, 12.5f, 5, 12.5f, 14.2f, 3.5f, 14.2f }, 1.3f, true);
				b.Stroke({ 9.2f, 2, 9.2f, 5.2f, 12.4f, 5.2f });
				break;
			case Icon::Scene:
				b.Stroke({ 1.8f, 12.8f, 6, 5.5f, 8.8f, 10.2f, 10.6f, 7.6f, 14.2f, 12.8f }, 1.3f, true);
				b.Disc(11.4f, 4.2f, 1.7f);
				break;
			case Icon::Material:
				b.Ring(8, 8, 5.9f);
				b.Arc(8, 8, 3.4f, 180, 270);
				break;
			case Icon::Code:
				b.Stroke({ 5.2f, 4, 1.5f, 8, 5.2f, 12 });
				b.Stroke({ 10.8f, 4, 14.5f, 8, 10.8f, 12 });
				b.Stroke({ 9.2f, 3, 6.8f, 13 });
				break;
			case Icon::Light:
				b.Arc(8, 6.3f, 4.3f, 130, 410);
				b.Stroke({ 5.7f, 10, 6.2f, 12, 9.8f, 12, 10.3f, 10 });
				b.Stroke({ 6.7f, 14.2f, 9.3f, 14.2f });
				break;
			case Icon::Sun:
				b.Ring(8, 8, 2.9f);

				for (int i = 0; i < 8; ++i)
				{
					const float a = static_cast<float>(i) * 0.7853982f;
					const float c = std::cos(a);
					const float s = std::sin(a);
					b.Stroke({ 8 + c * 5, 8 + s * 5, 8 + c * 6.9f, 8 + s * 6.9f });
				}

				break;
			case Icon::Camera:
				b.BoxLine(1.6f, 4.5f, 10.2f, 12, 1.4f);
				b.Shape({ 11.2f, 7.4f, 14.7f, 5, 14.7f, 11.5f, 11.2f, 9.1f });
				break;
			case Icon::Particles:
				b.Disc(8, 12.4f, 1.7f);
				b.Disc(4.6f, 8.6f, 1.4f);
				b.Disc(10.6f, 7.8f, 1.4f);
				b.Disc(7.2f, 4.5f, 1.1f);
				b.Disc(12.6f, 3.6f, 1.0f);
				b.Disc(3, 3.4f, 0.9f);
				break;
			case Icon::Physics:
				b.Ring(8, 5.8f, 3.6f);
				b.Stroke({ 2, 14, 14, 14 });
				b.Stroke({ 8, 9.8f, 8, 12.2f });
				break;
			case Icon::Search:
				b.Ring(6.8f, 6.8f, 4.3f);
				b.Stroke({ 10, 10, 14, 14 }, 1.6f);
				break;
			case Icon::Close:
				b.Stroke({ 4, 4, 12, 12 });
				b.Stroke({ 12, 4, 4, 12 });
				break;
			case Icon::Plus:
				b.Stroke({ 8, 3, 8, 13 }, 1.5f);
				b.Stroke({ 3, 8, 13, 8 }, 1.5f);
				break;
			case Icon::Trash:
				b.Stroke({ 2.5f, 4, 13.5f, 4 });
				b.Stroke({ 6, 4, 6, 2, 10, 2, 10, 4 });
				b.Stroke({ 3.8f, 4, 4.5f, 14, 11.5f, 14, 12.2f, 4 });
				b.Stroke({ 6.6f, 6.5f, 6.8f, 11.5f }, 1.0f);
				b.Stroke({ 9.4f, 6.5f, 9.2f, 11.5f }, 1.0f);
				break;
			case Icon::Play:
				b.Shape({ 4, 2.4f, 13.4f, 8, 4, 13.6f });
				break;
			case Icon::Pause:
				b.Box(3.6f, 2.8f, 6.7f, 13.2f, 0.6f);
				b.Box(9.3f, 2.8f, 12.4f, 13.2f, 0.6f);
				break;
			case Icon::Stop:
				b.Box(3.2f, 3.2f, 12.8f, 12.8f, 1);
				break;
			case Icon::Step:
				b.Shape({ 3, 2.8f, 10.2f, 8, 3, 13.2f });
				b.Box(10.8f, 2.8f, 13, 13.2f, 0.4f);
				break;
			case Icon::Select:
				b.Shape({ 3.5f, 1.5f, 13, 9, 8.8f, 9.5f, 11, 13.8f, 9, 14.7f, 7, 10.4f, 3.7f, 13 });
				break;
			case Icon::Move:
				b.Stroke({ 8, 2.5f, 8, 13.5f });
				b.Stroke({ 2.5f, 8, 13.5f, 8 });
				b.Shape({ 8, 0.6f, 10.2f, 3.6f, 5.8f, 3.6f });
				b.Shape({ 8, 15.4f, 10.2f, 12.4f, 5.8f, 12.4f });
				b.Shape({ 0.6f, 8, 3.6f, 5.8f, 3.6f, 10.2f });
				b.Shape({ 15.4f, 8, 12.4f, 5.8f, 12.4f, 10.2f });
				break;
			case Icon::Rotate:
			case Icon::Refresh:
				b.Arc(8, 8, 5.4f, -20, 250, 1.4f);
				b.Shape({ 3.2f, 1.6f, 9.2f, 2.2f, 5.2f, 6.3f });
				break;
			case Icon::Agent: // A four-pointed star and a small one.
				b.Shape({ 6.5f, 2.0f, 8.0f, 7.0f, 6.5f, 14.0f, 5.0f, 7.0f });
				b.Shape({ 0.8f, 8.0f, 6.5f, 6.5f, 12.2f, 8.0f, 6.5f, 9.5f });
				b.Shape({ 13.0f, 1.0f, 13.8f, 3.4f, 13.0f, 5.8f, 12.2f, 3.4f });
				break;
			case Icon::Build: // A hammer.
				b.Stroke({ 9.2f, 6.8f, 3.2f, 12.8f }, 2.0f);
				b.Shape({ 6.4f, 4.4f, 9.2f, 1.6f, 14.4f, 6.8f, 11.6f, 9.6f });
				break;
			case Icon::Scale:
				b.BoxLine(2, 7, 9, 14, 0.8f);
				b.Stroke({ 7.5f, 8.5f, 13, 3 });
				b.Shape({ 14.4f, 1.6f, 14.4f, 6.4f, 9.6f, 1.6f });
				break;
			case Icon::World:
				b.Ring(8, 8, 6);
				b.Stroke({ 2, 8, 14, 8 }, 1.0f);
				b.Add(std::abs(std::hypot((b.X - 8) * 2.1f, b.Y - 8) - 6) * 0.62f - b.Half(1.0f));
				break;
			case Icon::Local:
				b.Stroke({ 4, 12, 4, 2.5f });
				b.Stroke({ 4, 12, 13.5f, 12 });
				b.Stroke({ 4, 12, 10, 6 });
				b.Disc(4, 12, 1.9f);
				break;
			case Icon::Snap:
				b.Arc(8, 7.5f, 4.6f, 180, 360, 3.0f);
				b.Stroke({ 3.4f, 7.5f, 3.4f, 13 }, 3.0f);
				b.Stroke({ 12.6f, 7.5f, 12.6f, 13 }, 3.0f);
				b.Cut(b.BoxDistance(0, 10.4f, 16, 11.4f, 0));
				break;
			case Icon::Grid:
				b.BoxLine(2, 2, 14, 14, 0.8f, 1.2f);
				b.Stroke({ 6, 2, 6, 14 }, 1.0f);
				b.Stroke({ 10, 2, 10, 14 }, 1.0f);
				b.Stroke({ 2, 6, 14, 6 }, 1.0f);
				b.Stroke({ 2, 10, 14, 10 }, 1.0f);
				break;
			case Icon::Undo:
				b.Arc(8.6f, 9.4f, 4.3f, 200, 420, 1.5f);
				b.Shape({ 1.4f, 7.6f, 7.4f, 4, 7, 10 });
				break;
			case Icon::Redo:
				b.X = 16 - b.X;
				b.Arc(8.6f, 9.4f, 4.3f, 200, 420, 1.5f);
				b.Shape({ 1.4f, 7.6f, 7.4f, 4, 7, 10 });
				break;
			case Icon::Save:
				b.Stroke({ 2.2f, 2.2f, 11.2f, 2.2f, 13.8f, 4.8f, 13.8f, 13.8f, 2.2f, 13.8f }, 1.3f, true);
				b.Stroke({ 5, 2.4f, 5, 5.8f, 10, 5.8f, 10, 2.4f });
				b.Stroke({ 4.6f, 13.6f, 4.6f, 9, 11.4f, 9, 11.4f, 13.6f });
				break;
			case Icon::Eye:
				Eye(b);
				break;
			case Icon::EyeOff:
				Eye(b);
				b.Cut(Board::Segment(b.X, b.Y, 3.8f, 14.4f, 13.4f, 3) - 1.1f);
				b.Stroke({ 2.8f, 13.6f, 13, 2.2f });
				break;
			case Icon::ChevronRight:
				b.Stroke({ 6, 3.8f, 10.2f, 8, 6, 12.2f }, 1.5f);
				break;
			case Icon::ChevronDown:
				b.Stroke({ 3.8f, 6, 8, 10.2f, 12.2f, 6 }, 1.5f);
				break;
			case Icon::ChevronUp:
				b.Stroke({ 3.8f, 10, 8, 5.8f, 12.2f, 10 }, 1.5f);
				break;
			case Icon::Back:
				b.Stroke({ 13.5f, 8, 3, 8 }, 1.5f);
				b.Stroke({ 7, 3.8f, 2.8f, 8, 7, 12.2f }, 1.5f);
				break;
			case Icon::Check:
				b.Stroke({ 3, 8.4f, 6.5f, 11.8f, 13, 4.4f }, 1.9f);
				break;
			case Icon::Info:
				b.Ring(8, 8, 6);
				b.Disc(8, 4.9f, 0.95f);
				b.Stroke({ 8, 7.4f, 8, 11.4f }, 1.6f);
				break;
			case Icon::Warning:
				b.Stroke({ 8, 2, 14.4f, 13.4f, 1.6f, 13.4f }, 1.3f, true);
				b.Stroke({ 8, 6.2f, 8, 9.4f }, 1.5f);
				b.Disc(8, 11.5f, 0.9f);
				break;
			case Icon::Error:
				b.Disc(8, 8, 6.6f);
				b.Cut(Board::Segment(b.X, b.Y, 5.6f, 5.6f, 10.4f, 10.4f) - 0.85f);
				b.Cut(Board::Segment(b.X, b.Y, 10.4f, 5.6f, 5.6f, 10.4f) - 0.85f);
				break;
			case Icon::Settings:
			{
				const float angle = std::atan2(b.Y - 8, b.X - 8);
				const float tooth = std::clamp(std::cos(angle * 8) * 3.0f, -1.0f, 1.0f) * 0.85f;
				b.Add(std::hypot(b.X - 8, b.Y - 8) - (5.7f + tooth));
				b.Cut(std::hypot(b.X - 8, b.Y - 8) - 2.4f);
				break;
			}
			case Icon::Console:
				b.BoxLine(1.7f, 2.6f, 14.3f, 13.4f, 1.4f);
				b.Stroke({ 4.3f, 6, 6.6f, 8.1f, 4.3f, 10.2f });
				b.Stroke({ 8, 10.4f, 11.4f, 10.4f });
				break;
			case Icon::Inspector:
				b.Stroke({ 2, 4, 14, 4 });
				b.Stroke({ 2, 8, 14, 8 });
				b.Stroke({ 2, 12, 14, 12 });
				b.Disc(10.6f, 4, 1.9f);
				b.Disc(5, 8, 1.9f);
				b.Disc(9, 12, 1.9f);
				break;
			case Icon::History:
				b.Ring(8, 8, 6);
				b.Stroke({ 8, 4.2f, 8, 8.2f, 10.9f, 9.9f });
				break;
			case Icon::More:
				b.Disc(3.4f, 8, 1.3f);
				b.Disc(8, 8, 1.3f);
				b.Disc(12.6f, 8, 1.3f);
				break;
			case Icon::Orbit:
				b.Disc(8, 8, 2.2f);
				b.Add(std::abs(std::hypot(b.X - 8, (b.Y - 8) * 2.3f) - 6.6f) * 0.62f - b.Half(1.1f));
				break;
			case Icon::Wave:
				b.Add(std::abs(b.Y - 8 - 3.4f * std::sin((b.X - 1.5f) * 0.966f)) * 0.5f - (b.X > 1.5f && b.X < 14.5f ? b.Half(1.1f) : -9.0f));
				break;
			case Icon::Spline:
				b.Arc(5.2f, 8, 3.2f, 90, 270, 1.4f);
				b.Arc(10.8f, 8, 3.2f, 270, 450, 1.4f);
				b.Disc(5.2f, 4.8f, 1.9f);
				b.Disc(10.8f, 11.2f, 1.9f);
				break;
			case Icon::Ground:
				b.Stroke({ 8, 2, 8, 9.4f }, 1.5f);
				b.Stroke({ 4.8f, 6.4f, 8, 9.6f }, 1.5f);
				b.Stroke({ 11.2f, 6.4f, 8, 9.6f }, 1.5f);
				b.Stroke({ 2, 13, 14, 13 }, 1.6f);
				break;
			case Icon::Circle:
				b.Disc(8, 8, 7.3f);
				break;
			case Icon::Data: // A card with a name and its values.
				b.BoxLine(2, 2.2f, 14, 13.8f, 1.6f);
				b.Shape({ 4.2f, 4.4f, 7.2f, 4.4f, 7.2f, 7.4f, 4.2f, 7.4f });
				b.Stroke({ 9, 5.9f, 11.8f, 5.9f });
				b.Stroke({ 4.6f, 9.4f, 11.6f, 9.4f });
				b.Stroke({ 4.6f, 11.6f, 9.6f, 11.6f });
				break;
			default:
				break;
			}
		}

	} // namespace

	int IconAtlas::SizeIndex(float logicalSize)
	{
		int best = 0;

		for (int i = 1; i < 4; ++i)
		{
			if (std::abs(static_cast<float>(Sizes[i]) - logicalSize) < std::abs(static_cast<float>(Sizes[best]) - logicalSize))
			{
				best = i;
			}
		}

		return best;
	}

	IconAtlas DrawIcons(float scale)
	{
		IconAtlas atlas;
		atlas.Scale = scale;
		atlas.Width = 1024;
		int x = 1;
		int y = 1;

		for (int size = 0; size < 4; ++size)
		{
			const int pixels = std::max(8, static_cast<int>(std::lround(static_cast<float>(IconAtlas::Sizes[size]) * scale)));

			for (int icon = 0; icon < static_cast<int>(Icon::Count); ++icon)
			{
				if (x + pixels + 1 > atlas.Width)
				{
					x = 1;
					y += pixels + 1;
				}

				atlas.Places[icon][size] = { x, y, pixels };
				x += pixels + 1;
			}

			x = 1;
			y += pixels + 1;
		}

		atlas.Height = (y + 3) / 4 * 4;
		atlas.Rgba.assign(static_cast<std::size_t>(atlas.Width) * static_cast<std::size_t>(atlas.Height) * 4, 0);

		for (int icon = 1; icon < static_cast<int>(Icon::Count); ++icon)
		{
			for (int size = 0; size < 4; ++size)
			{
				const IconAtlas::Place place = atlas.Places[icon][size];

				for (int py = 0; py < place.Size; ++py)
				{
					for (int px = 0; px < place.Size; ++px)
					{
						Board board;
						board.Pixel = 16.0f / static_cast<float>(place.Size);
						board.X = (static_cast<float>(px) + 0.5f) * board.Pixel;
						board.Y = (static_cast<float>(py) + 0.5f) * board.Pixel;
						DrawIcon(static_cast<Icon>(icon), board);
						// Premultiplied, as the UI renderer takes images.
						const auto alpha = static_cast<std::uint8_t>(board.Alpha * 255.0f + 0.5f);
						std::uint8_t* out = atlas.Rgba.data() +
							(static_cast<std::size_t>(place.Y + py) * static_cast<std::size_t>(atlas.Width) + static_cast<std::size_t>(place.X + px)) * 4;
						out[0] = out[1] = out[2] = out[3] = alpha;
					}
				}
			}
		}

		return atlas;
	}

} // namespace SwimEditor
