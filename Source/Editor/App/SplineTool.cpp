#include "Editor/App/Editor.h"
#include "Editor/Core/SplineEdit.h"
#include "Engine/Math/Ray.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

// Lines through points in the scene view: showing them, and changing their points with the
// pointer. Also the places other things have along them (FieldFlags::Place).
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::OverlayColor;
	using Engine::SceneOverlay;
	using Engine::Spline;
	using Engine::Value;
	using Swim::Platform::KeyCode;

	namespace
	{

		const OverlayColor LineColor{ 0.05f, 0.45f, 1.0f, 1.0f };
		const OverlayColor FaintColor{ 0.25f, 0.45f, 0.7f, 0.45f };
		const OverlayColor EdgeColor{ 0.1f, 0.5f, 1.0f, 0.55f };
		constexpr float NearPoint = 9.0f; // Pixels, in units of the interface.
		constexpr float NearLine = 6.0f;

		float Away(Point a, Point b)
		{
			return std::hypot(a.X - b.X, a.Y - b.Y);
		}

		glm::vec3 Turned(const glm::mat4& matrix, const glm::vec3& direction)
		{
			return glm::vec3(glm::inverse(matrix) * glm::vec4(direction, 0.0f));
		}

	} // namespace

	// --- What there is ----------------------------------------------------------------

	void Editor::UpdateCurves()
	{
		if (curvesRevision == session.GetRevision())
		{
			return;
		}

		curvesRevision = session.GetRevision();
		const auto& document = session.GetDocument();
		std::map<std::uint64_t, Curve> next;

		for (const EntityRecord& record : document.GetEntities())
		{
			auto spline = ReadSpline(types, record);

			if (!spline)
			{
				continue;
			}

			const glm::mat4 world = GetWorldMatrix(document, record.Id);

			// Most stay as they were while one of them is dragged.
			if (const auto found = curves.find(record.Id); found != curves.end() && found->second.Source == *spline && found->second.World == world)
			{
				next.emplace(record.Id, std::move(found->second));
				continue;
			}

			Curve curve;
			curve.World = world;
			curve.Source = std::move(*spline);
			const Spline placed = ToWorld(curve.Source, world);
			float about = 0.0f;

			for (std::size_t i = 0; i < placed.GetSegmentCount(); ++i)
			{
				about += glm::length(placed.Points[(i + 1) % placed.Points.size()] - placed.Points[i]);
			}

			curve.Line = Engine::SplineCurve(placed, std::clamp(about / 1500.0f, 0.1f, 8.0f));
			next.emplace(record.Id, std::move(curve));
		}

		curves = std::move(next);
	}

	const Editor::Curve* Editor::GetCurve(std::uint64_t id)
	{
		UpdateCurves();
		const auto found = curves.find(id);
		return found == curves.end() ? nullptr : &found->second;
	}

	// The one spline whose points can be taken hold of.
	std::uint64_t Editor::GetEditedSpline()
	{
		const std::uint64_t id = !playing && selection.size() == 1 && GetCurve(selection.front()) ? selection.front() : 0;

		if (id != splineEntity)
		{
			splineEntity = id;
			splinePoints.clear();
			splineGrab = {};
			splineHover = {};
			shownFrame.reset();
		}

		if (id != 0)
		{
			const std::size_t count = curves.at(id).Source.Points.size();

			if (std::erase_if(splinePoints, [count](std::size_t point) { return point >= count; }) > 0)
			{
				shownFrame.reset();
			}
		}

		return id;
	}

	void Editor::SelectPoints(PointIds points)
	{
		splinePoints = std::move(points);
		shownFrame.reset();
	}

	float Editor::GetSplineWidth(std::uint64_t id, std::size_t point)
	{
		const Curve* curve = GetCurve(id);
		const float own = curve ? curve->Source.GetWidth(point) : 0.0f;

		if (own > 0.0f)
		{
			return own;
		}

		for (const auto& builder : builders)
		{
			if (const float width = builder->GetSplineWidth(id); width > 0.0f)
			{
				return width;
			}
		}

		return 0.0f;
	}

	// The places the fields of an entity stand for along the spline above it.
	std::vector<Editor::PlaceMark> Editor::GetPlaceMarks(std::uint64_t id)
	{
		std::vector<PlaceMark> marks;
		const auto& document = session.GetDocument();
		const EntityRecord* record = document.Find(id);
		std::uint64_t owner = 0;

		for (const Engine::ComponentRecord& component : record ? record->Components : std::vector<Engine::ComponentRecord>())
		{
			const Engine::TypeDesc* type = types.Find(component.Type);

			for (const Engine::FieldDesc& field : type ? type->Fields : std::vector<Engine::FieldDesc>())
			{
				if (!Engine::HasFlag(field.Options.Flags, Engine::FieldFlags::Place))
				{
					continue;
				}

				owner = owner ? owner : FindSplineAbove(document, id);
				const Curve* curve = owner ? GetCurve(owner) : nullptr;

				if (!curve || curve->Line.GetSamples().empty())
				{
					return marks;
				}

				const Value* value = Engine::FindField(component.Fields, field.Name);
				value = value ? value : Engine::FindField(type->GetDefaults(), field.Name);
				PlaceMark mark;
				mark.Entity = id;
				mark.Spline = owner;
				mark.Type = type->Name;
				mark.Field = field.Name;
				mark.Place = static_cast<float>(value->AsNumber());
				mark.At = curve->Line.At(curve->Line.ToDistance(mark.Place));
				marks.push_back(std::move(mark));
			}
		}

		return marks;
	}

	// Where an entity is shown: things that lie along a line, or are one, have their Transform
	// somewhere else.
	glm::vec3 Editor::GetMarkPosition(const EntityRecord& record)
	{
		if (markRevision != session.GetRevision())
		{
			markRevision = session.GetRevision();
			markPositions.clear();
			UpdateCurves();

			if (!curves.empty())
			{
				for (const EntityRecord& each : session.GetDocument().GetEntities())
				{
					const auto marks = GetPlaceMarks(each.Id);

					if (!marks.empty())
					{
						markPositions[each.Id] = marks.front().At.Position;
					}
					else if (const Curve* curve = GetCurve(each.Id); curve && !curve->Line.GetSamples().empty())
					{
						markPositions[each.Id] = curve->Source.Closed ? curve->Line.At(0.0f).Position : curve->Line.At(curve->Line.GetLength() * 0.5f).Position;
					}
				}
			}
		}

		const auto found = playing ? markPositions.end() : markPositions.find(record.Id);
		return found == markPositions.end() ? glm::vec3(LiveMatrix(record.Id)[3]) : found->second;
	}

	std::optional<float> Editor::GetGroundAt(const glm::vec3& at, std::uint64_t except)
	{
		std::vector<float> found;

		for (const auto& builder : builders)
		{
			if (const auto height = builder->GetGround(at.x, at.z))
			{
				found.push_back(*height);
			}
		}

		// What stands there, from a little above the point down, else from high up.
		for (const float above : { at.y + 1.0f, 10000.0f })
		{
			float distance = 0.0f;

			if (PickBody({ { at.x, above, at.z }, { 0.0f, -1.0f, 0.0f } }, distance, except) != 0)
			{
				found.push_back(above - distance);
				break;
			}
		}

		if (found.empty())
		{
			return std::nullopt;
		}

		// The highest one that is not over the point.
		std::sort(found.begin(), found.end());
		const auto over = std::upper_bound(found.begin(), found.end(), at.y + 1.001f);
		return over == found.begin() ? found.front() : *(over - 1);
	}

	void Editor::PutOnGround()
	{
		if (playing)
		{
			return;
		}

		if (const std::uint64_t id = GetEditedSpline(); id != 0)
		{
			const Curve& curve = curves.at(id);
			Spline next = curve.Source;
			PointIds points = splinePoints;

			for (std::size_t i = 0; points.empty() && i < next.Points.size(); ++i)
			{
				points.push_back(i); // None is chosen: all of them.
			}

			GroundPoints(next, points, curve.World, id);
			PutSpline(session, types, id, std::move(next), "Put Points on Ground");
			return;
		}

		const EditScope scope(session, "Put on Ground");

		for (const std::uint64_t id : TopmostOf(session.GetDocument(), selection))
		{
			const EntityRecord* record = session.GetDocument().Find(id);
			const glm::mat4 matrix = GetWorldMatrix(session.GetDocument(), id);
			const glm::vec3 position(matrix[3]);
			const auto ground = record ? GetGroundAt(position, id) : std::nullopt;

			if (!ground)
			{
				continue;
			}

			// The lowest corner of what is seen stands on it.
			float low = position.y;
			const entt::entity entity = spawner ? spawner->Find(id) : entt::entity(entt::null);

			if (const auto bounds = scene && scene->IsValid(entity) ? Engine::GetShapeBounds(*scene, entity, &content) : std::nullopt)
			{
				for (int i = 0; i < 8; ++i)
				{
					const glm::vec3 corner(i & 1 ? bounds->second.x : bounds->first.x, i & 2 ? bounds->second.y : bounds->first.y,
						i & 4 ? bounds->second.z : bounds->first.z);
					const float y = (matrix * glm::vec4(corner, 1.0f)).y;
					low = i == 0 ? y : std::min(low, y);
				}
			}

			Placement next = GetPlacement(*record);
			next.Position += Turned(record->Parent ? GetWorldMatrix(session.GetDocument(), record->Parent) : glm::mat4(1.0f), { 0.0f, *ground - low, 0.0f });
			EntityRecord copy = *record;
			SetPlacement(copy, next);
			session.Put(std::move(copy));
		}
	}

	void Editor::GroundPoints(Spline& spline, const PointIds& points, const glm::mat4& world, std::uint64_t id)
	{
		const glm::mat4 inverse = glm::inverse(world);

		for (const std::size_t point : points)
		{
			if (point < spline.Points.size())
			{
				glm::vec3 place(world * glm::vec4(spline.Points[point], 1.0f));

				if (const auto ground = GetGroundAt(place, id))
				{
					place.y = *ground;
					spline.Points[point] = glm::vec3(inverse * glm::vec4(place, 1.0f));
				}
			}
		}
	}

	// --- The pointer ------------------------------------------------------------------

	std::optional<std::pair<float, float>> Editor::PickCurve(const Curve& curve, Point at)
	{
		// In the picture: what looks near is near.
		const auto& samples = curve.Line.GetSamples();
		float best = NearLine;
		std::optional<std::pair<float, float>> result; // How far along, and how far from the camera.
		bool lastVisible = false;
		Point last;
		const std::size_t count = samples.size() + (curve.Line.IsClosed() ? 1 : 0);

		for (std::size_t i = 0; i < count; ++i)
		{
			const auto& sample = samples[i % samples.size()];
			bool visible = false;
			const Point point = Project(sample.Position, visible);

			if (i > 0 && visible && lastVisible)
			{
				const float x = point.X - last.X;
				const float y = point.Y - last.Y;
				const float t = std::clamp(((at.X - last.X) * x + (at.Y - last.Y) * y) / std::max(x * x + y * y, 1.0e-6f), 0.0f, 1.0f);
				const float away = Away(at, { last.X + x * t, last.Y + y * t });

				if (away < best)
				{
					best = away;
					const float from = samples[i - 1].Distance;
					const float to = i < samples.size() ? sample.Distance : curve.Line.GetLength();
					result = { from + (to - from) * t, glm::length(sample.Position - view.Position) };
				}
			}

			last = point;
			lastVisible = visible;
		}

		return result;
	}

	Editor::SplineGrab Editor::FindSplineGrab(Point at)
	{
		SplineGrab grab;
		float best = NearPoint;
		const auto offer = [&](const glm::vec3& place, SplineGrab what)
		{
			bool visible = false;
			const Point point = Project(place, visible);
			const float away = Away(point, at);

			if (visible && away < best)
			{
				best = away;
				what.Start = place;
				grab = std::move(what);
			}
		};

		if (playing || selection.size() != 1)
		{
			return grab;
		}

		for (const PlaceMark& mark : GetPlaceMarks(selection.front()))
		{
			SplineGrab what;
			what.What = SplineGrab::Kind::Place;
			what.Entity = mark.Spline;
			what.Mark = mark;
			offer(mark.At.Position, std::move(what));
		}

		const std::uint64_t id = GetEditedSpline();

		if (grab.What != SplineGrab::Kind::None || id == 0)
		{
			return grab;
		}

		const Curve& curve = curves.at(id);
		const auto world = [&](const glm::vec3& p)
		{
			return glm::vec3(curve.World * glm::vec4(p, 1.0f));
		};
		const auto make = [&](SplineGrab::Kind kind, std::size_t point)
		{
			SplineGrab what;
			what.What = kind;
			what.Entity = id;
			what.Point = point;
			return what;
		};

		for (const std::size_t point : splinePoints)
		{
			const glm::vec3 place = curve.Source.Points[point];

			if (curve.Source.Shape == Engine::SplineShape::Handles)
			{
				offer(world(place + curve.Source.GetIn(point)), make(SplineGrab::Kind::In, point));
				offer(world(place + curve.Source.GetOut(point)), make(SplineGrab::Kind::Out, point));
			}

			if (const float width = GetSplineWidth(id, point); width > 0.0f)
			{
				const auto sample = curve.Line.At(curve.Line.ToDistance(static_cast<float>(point)));

				for (const float side : { -0.5f, 0.5f })
				{
					offer(sample.Position + sample.GetRight() * width * side, make(SplineGrab::Kind::Width, point));
				}
			}
		}

		// A point lies over its handles when they are drawn in.
		best = grab.What == SplineGrab::Kind::None ? NearPoint : std::min(best, NearPoint * 0.5f);

		for (std::size_t point = 0; point < curve.Source.Points.size(); ++point)
		{
			offer(world(curve.Source.Points[point]), make(SplineGrab::Kind::Point, point));
		}

		if (grab.What != SplineGrab::Kind::None)
		{
			return grab;
		}

		if (const auto hit = PickCurve(curve, at))
		{
			grab = make(SplineGrab::Kind::Line, 0);
			grab.Along = hit->first;
			grab.Start = curve.Line.At(hit->first).Position;
		}

		return grab;
	}

	// The pointer on the points of the selected spline, or a place along one. True: it is taken.
	bool Editor::IsOverSplineDot(Point at)
	{
		const SplineGrab grab = FindSplineGrab(at);

		if (grab.What == SplineGrab::Kind::None || grab.What == SplineGrab::Kind::Line)
		{
			return false;
		}

		// The arrows stand on the chosen points: those are moved with them.
		return grab.What != SplineGrab::Kind::Point || std::find(splinePoints.begin(), splinePoints.end(), grab.Point) == splinePoints.end();
	}

	bool Editor::UseSplineTool(const Interaction& it, bool free)
	{
		using Kind = SplineGrab::Kind;
		const std::uint64_t id = GetEditedSpline();
		const Point mouse = gui.GetMouse();

		if (splineGrab.What == Kind::None)
		{
			splineHover = free && !it.Dragging && !marquee ? FindSplineGrab(mouse) : SplineGrab();

			if (splineHover.What == Kind::None)
			{
				return false;
			}

			gui.SetCursor(splineHover.What == Kind::Line ? Swim::Platform::CursorShape::Crosshair : Swim::Platform::CursorShape::Move);

			if (splineHover.What == Kind::Line)
			{
				if (it.DoubleClicked)
				{
					Defer([this, id, along = splineHover.Along] { InsertPoint(id, along); });
				}

				return it.Pressed || it.Clicked;
			}

			if (!it.Pressed)
			{
				return it.Clicked || it.Dragging;
			}

			activePanel = "Scene";

			if (splineHover.What == Kind::Point)
			{
				const auto found = std::find(splinePoints.begin(), splinePoints.end(), splineHover.Point);

				if (gui.IsShift() || gui.IsControl())
				{
					PointIds next = splinePoints;
					found == splinePoints.end() ? next.push_back(splineHover.Point) : (void)next.erase(next.begin() + (found - splinePoints.begin()));
					SelectPoints(std::move(next));
					return true;
				}

				if (found == splinePoints.end())
				{
					SelectPoints({ splineHover.Point });
				}
			}

			splineGrab = splineHover;
			splineGrab.Moved = false;
			splineGrab.From = mouse;
			splineStart = id ? curves.at(id).Source : Spline();
			Defer([this] { session.Seal(); });
			return true;
		}

		// Dragging.
		if (gui.KeyPressed(KeyCode::Escape) || (splineGrab.What != Kind::Place && id == 0))
		{
			const bool moved = splineGrab.Moved;
			splineGrab = {};

			if (moved)
			{
				Defer([this] { session.Abandon("spline"); });
			}

			return true;
		}

		splineGrab.Moved = splineGrab.Moved || Away(mouse, splineGrab.From) > 3.0f;

		if (splineGrab.Moved)
		{
			DragSpline(mouse);
		}

		if (it.Released || !gui.IsMouseDown())
		{
			splineGrab = {};
			Defer([this] { session.Seal(); });
		}

		return true;
	}

	void Editor::DragSpline(Point mouse)
	{
		using Kind = SplineGrab::Kind;

		if (splineGrab.What == Kind::Place)
		{
			const Curve* curve = GetCurve(splineGrab.Entity);

			if (!curve)
			{
				return;
			}

			// The spot of the line that is nearest to the pointer in the picture.
			float best = 1.0e30f;
			float along = -1.0f;

			for (const auto& sample : curve->Line.GetSamples())
			{
				bool visible = false;
				const float away = Away(Project(sample.Position, visible), mouse);

				if (visible && away < best)
				{
					best = away;
					along = sample.Distance;
				}
			}

			if (along >= 0.0f)
			{
				const double place = std::round(static_cast<double>(curve->Line.ToPlace(along)) * 1000.0) / 1000.0;
				Defer(
					[this, mark = splineGrab.Mark, place]
					{
						const std::array<std::uint64_t, 1> ids{ mark.Entity };
						const EditScope scope(session, "Move along the Line", "spline");
						SetComponentField(session, types, ids, mark.Type, mark.Field, Value::MakeFloat(place), false);
					});
			}

			return;
		}

		const Curve& curve = curves.at(splineEntity);
		const glm::vec3 up(0.0f, 1.0f, 0.0f);
		const auto on = [&](Point at) -> std::optional<glm::vec3>
		{
			// Across the level it is at; from straight ahead that says nothing, so then upright.
			const Engine::Ray ray = PointerRay(at);
			const glm::vec3 normal = std::abs(ray.Direction.y) > 0.04f ? up : glm::vec3(ray.Direction.x, 0.0f, ray.Direction.z);
			const auto hit = Engine::RayQueries::Plane(ray, splineGrab.Start, normal);
			return hit && hit->T < 20000.0f ? std::optional(hit->Point) : std::nullopt;
		};
		const auto from = on(splineGrab.From);
		const auto to = on(mouse);

		if (!from || !to)
		{
			return;
		}

		glm::vec3 by = *to - *from;

		if (settings.SnapOn != gui.IsControl())
		{
			by = glm::round(by / static_cast<float>(settings.SnapMove)) * static_cast<float>(settings.SnapMove);
		}

		Spline next = splineStart;
		std::string label = "Move Point";
		const std::size_t point = splineGrab.Point;

		if (splineGrab.What == Kind::Point)
		{
			MovePoints(next, splinePoints, Turned(curve.World, by));
			label = splinePoints.size() == 1 ? "Move Point" : "Move " + std::to_string(splinePoints.size()) + " Points";

			if (settings.SnapGround)
			{
				GroundPoints(next, splinePoints, curve.World, splineEntity);
			}
		}
		else if (splineGrab.What == Kind::Width)
		{
			const glm::vec3 center(curve.World * glm::vec4(splineStart.Points[point], 1.0f));
			const auto sample = curve.Line.At(curve.Line.ToDistance(static_cast<float>(point)));
			const float width = 2.0f * std::abs(glm::dot(splineGrab.Start + by - center, glm::normalize(glm::cross(sample.Forward, up))));
			SetWidths(next, splinePoints, std::max(std::round(width * 100.0f) / 100.0f, 0.01f));
			label = "Change Width";
		}
		else
		{
			const bool out = splineGrab.What == Kind::Out;
			const glm::vec3 handle = (out ? splineStart.GetOut(point) : splineStart.GetIn(point)) + Turned(curve.World, by);
			SetHandle(next, point, out, handle, !gui.IsShift());
			label = "Bend Line";
		}

		Defer(
			[this, id = splineEntity, next = std::move(next), label]
			{
				PutSpline(session, types, id, next, label, "spline");
			});
	}

	// A drag of the handles in the middle of the chosen points.
	void Editor::TurnSpline(const Gizmo::Change& change)
	{
		const Curve* curve = GetCurve(splineEntity);

		if (!curve)
		{
			return;
		}

		Spline next = splineStart;
		char text[96];
		std::string label;

		if (tool == Tool::Move)
		{
			MovePoints(next, splinePoints, Turned(curve->World, change.Move));

			if (settings.SnapGround && std::abs(change.Move.y) < 1.0e-4f)
			{
				GroundPoints(next, splinePoints, curve->World, splineEntity);
			}

			label = splinePoints.size() == 1 ? "Move Point" : "Move " + std::to_string(splinePoints.size()) + " Points";
			std::snprintf(text, sizeof(text), "%.2f   %.2f   %.2f m", change.Move.x, change.Move.y, change.Move.z);
		}
		else if (tool == Tool::Rotate)
		{
			const float along = glm::dot(change.Axis, -gizmoFrame.Axes[2]);

			if (std::abs(along) > 0.99f)
			{
				// About the way the line runs: that is its banking.
				const float degrees = change.Degrees * (along > 0.0f ? 1.0f : -1.0f);

				for (const std::size_t point : splinePoints)
				{
					SetBanks(next, std::array{ point }, splineStart.GetBank(point) + degrees);
				}

				label = "Change Banking";
				std::snprintf(text, sizeof(text), "Bank %+.1f\xC2\xB0", degrees);
			}
			else
			{
				const glm::vec3 pivot(glm::inverse(curve->World) * glm::vec4(gizmoFrame.Origin, 1.0f));
				TurnPoints(next, splinePoints, pivot, glm::normalize(Turned(curve->World, change.Axis)), change.Degrees);
				label = "Rotate Points";
				std::snprintf(text, sizeof(text), "%.1f\xC2\xB0", change.Degrees);
			}
		}
		else
		{
			for (const std::size_t point : splinePoints)
			{
				if (splineWidths[point] > 0.0f)
				{
					SetWidths(next, std::array{ point }, std::round(splineWidths[point] * std::abs(change.Scale.x) * 100.0f) / 100.0f);
				}
			}

			label = "Change Width";
			std::snprintf(text, sizeof(text), "Width x %.2f", std::abs(change.Scale.x));
		}

		gizmoReadout = text;
		Defer(
			[this, id = splineEntity, next = std::move(next), label]
			{
				if (gizmo.IsDragging() || gizmoEnding)
				{
					PutSpline(session, types, id, next, label, "gizmo");
				}
			});
	}

	std::optional<Gizmo::Frame> Editor::GetPointsFrame()
	{
		const std::uint64_t id = GetEditedSpline();

		if (id == 0 || splinePoints.empty())
		{
			return std::nullopt;
		}

		const Curve& curve = curves.at(id);
		Gizmo::Frame frame;

		for (const std::size_t point : splinePoints)
		{
			frame.Origin += glm::vec3(curve.World * glm::vec4(curve.Source.Points[point], 1.0f));
		}

		frame.Origin /= static_cast<float>(splinePoints.size());

		// Banking is about the line, widths are across it, whatever axes are chosen.
		if (tool != Tool::Move || !worldAxes)
		{
			const auto sample = curve.Line.At(curve.Line.ToDistance(static_cast<float>(splinePoints.back())));
			const glm::vec3 level = glm::cross(sample.Forward, glm::vec3(0.0f, 1.0f, 0.0f));

			if (glm::length(level) > 1.0e-4f)
			{
				frame.Axes[0] = glm::normalize(level);
				frame.Axes[2] = -sample.Forward;
				frame.Axes[1] = glm::cross(frame.Axes[2], frame.Axes[0]);
			}
		}

		return frame;
	}

	void Editor::InsertPoint(std::uint64_t id, float along)
	{
		const Curve* curve = GetCurve(id);

		if (!curve)
		{
			return;
		}

		Spline next = curve->Source;
		const float place = curve->Line.ToPlace(along);
		const std::size_t segments = std::max<std::size_t>(next.GetSegmentCount(), 1);
		const std::size_t segment = std::min(static_cast<std::size_t>(place), segments - 1);
		const std::size_t point = next.Insert(segment, place - static_cast<float>(segment));
		PutSpline(session, types, id, std::move(next), "Add Point");
		SelectPoints({ point });
	}

	void Editor::DeletePoints()
	{
		const Curve* curve = GetCurve(splineEntity);

		if (!curve || splinePoints.empty())
		{
			return;
		}

		Spline next = curve->Source;
		RemovePoints(next, splinePoints);
		PutSpline(session, types, splineEntity, std::move(next), splinePoints.size() == 1 ? "Delete Point" : "Delete Points");
		SelectPoints({});
	}

	// --- Drawing ----------------------------------------------------------------------

	void Editor::DrawSplines(SceneOverlay& overlay)
	{
		if (playing)
		{
			return;
		}

		UpdateCurves();
		const std::uint64_t edited = GetEditedSpline();
		const float thick = interfaceScale;
		std::unordered_set<std::uint64_t> used; // By what is selected.

		for (const std::uint64_t id : selection)
		{
			if (!GetPlaceMarks(id).empty())
			{
				used.insert(FindSplineAbove(session.GetDocument(), id));
			}
		}

		for (const auto& [id, curve] : curves)
		{
			const auto& samples = curve.Line.GetSamples();

			if (samples.size() < 2 || !session.GetDocument().IsEnabled(id))
			{
				continue;
			}

			const bool selected = IsSelected(id);

			if (!selected && !used.contains(id) && !settings.ShowIcons)
			{
				continue;
			}

			const std::size_t count = samples.size() - (curve.Line.IsClosed() ? 0 : 1);

			for (std::size_t i = 0; i < count; ++i)
			{
				overlay.Line(ToOverlay(samples[i].Position), ToOverlay(samples[(i + 1) % samples.size()].Position), selected ? LineColor : FaintColor,
					(selected ? 2.5f : 1.5f) * thick);
			}

			if (id != edited)
			{
				continue;
			}

			// Its edges, as wide and as tilted as it is there.
			std::vector<float> widths;

			for (std::size_t point = 0; point < curve.Source.Points.size(); ++point)
			{
				widths.push_back(GetSplineWidth(id, point));
			}

			const auto widthAt = [&](float distance)
			{
				const float place = curve.Line.ToPlace(distance);
				const std::size_t a = std::min(static_cast<std::size_t>(place), widths.size() - 1);
				const std::size_t b = curve.Line.IsClosed() ? (a + 1) % widths.size() : std::min(a + 1, widths.size() - 1);
				return glm::mix(widths[a], widths[b], glm::smoothstep(0.0f, 1.0f, place - static_cast<float>(a)));
			};

			if (std::any_of(widths.begin(), widths.end(), [](float width) { return width > 0.0f; }))
			{
				const std::size_t step = std::max<std::size_t>(1, samples.size() / 700);
				glm::vec3 last[2]{};

				for (std::size_t i = 0; i <= count; i += step)
				{
					const auto& sample = samples[i % samples.size()];
					const glm::vec3 half = sample.GetRight() * widthAt(sample.Distance) * 0.5f;

					for (int side = 0; side < 2; ++side)
					{
						const glm::vec3 edge = sample.Position + half * (side == 0 ? -1.0f : 1.0f);

						if (i > 0)
						{
							overlay.Line(ToOverlay(last[side]), ToOverlay(edge), EdgeColor, 1.2f * thick);
						}

						last[side] = edge;
					}
				}
			}

			for (const std::size_t point : splinePoints)
			{
				const auto sample = curve.Line.At(curve.Line.ToDistance(static_cast<float>(point)));
				const glm::vec3 half = sample.GetRight() * widths[point] * 0.5f;
				overlay.Line(ToOverlay(sample.Position - half), ToOverlay(sample.Position + half), LineColor, 2.0f * thick);

				if (curve.Source.Shape == Engine::SplineShape::Handles)
				{
					const glm::vec3 place = curve.Source.Points[point];
					overlay.Line(ToOverlay(glm::vec3(curve.World * glm::vec4(place + curve.Source.GetIn(point), 1.0f))),
						ToOverlay(glm::vec3(curve.World * glm::vec4(place + curve.Source.GetOut(point), 1.0f))), EdgeColor, 1.5f * thick);
				}
			}
		}
	}

	void Editor::DrawSplinePoints()
	{
		if (playing || selection.size() != 1)
		{
			return;
		}

		const auto dot = [&](const glm::vec3& place, float radius, const Color& fill, const Color& line, bool square = false)
		{
			bool visible = false;
			const Point point = Project(place, visible);

			if (visible && sceneArea.Contains(point))
			{
				gui.Box({ point.X - radius, point.Y - radius, radius * 2, radius * 2 }, fill, line, square ? 1.5f : radius, 1.5f);
			}

			return point;
		};
		const auto hovered = [&](SplineGrab::Kind kind, std::size_t point)
		{
			const SplineGrab& grab = splineGrab.What != SplineGrab::Kind::None ? splineGrab : splineHover;
			return grab.What == kind && grab.Point == point;
		};

		if (const std::uint64_t id = GetEditedSpline(); id != 0)
		{
			const Curve& curve = curves.at(id);
			const auto world = [&](const glm::vec3& p)
			{
				return glm::vec3(curve.World * glm::vec4(p, 1.0f));
			};

			for (const std::size_t point : splinePoints)
			{
				if (curve.Source.Shape == Engine::SplineShape::Handles)
				{
					dot(world(curve.Source.Points[point] + curve.Source.GetIn(point)), hovered(SplineGrab::Kind::In, point) ? 5.0f : 4.0f, Style::AccentBright, Hex(0x000000));
					dot(world(curve.Source.Points[point] + curve.Source.GetOut(point)), hovered(SplineGrab::Kind::Out, point) ? 5.0f : 4.0f, Style::AccentBright, Hex(0x000000));
				}

				if (const float width = GetSplineWidth(id, point); width > 0.0f)
				{
					const auto sample = curve.Line.At(curve.Line.ToDistance(static_cast<float>(point)));
					const float size = hovered(SplineGrab::Kind::Width, point) ? 5.0f : 4.0f;
					dot(sample.Position + sample.GetRight() * width * 0.5f, size, Style::Accent, Style::TextStrong, true);
					dot(sample.Position - sample.GetRight() * width * 0.5f, size, Style::Accent, Style::TextStrong, true);
				}
			}

			for (std::size_t point = 0; point < curve.Source.Points.size(); ++point)
			{
				const bool chosen = std::find(splinePoints.begin(), splinePoints.end(), point) != splinePoints.end();
				const bool over = hovered(SplineGrab::Kind::Point, point);
				const Point at = dot(world(curve.Source.Points[point]), over ? 7.0f : 5.5f, chosen ? Style::Accent : Hex(0x05070b), over ? Style::TextStrong : Style::AccentBright);

				if (over || chosen)
				{
					const std::string number = std::to_string(point);
					gui.Text(number, { at.X + 9, at.Y - 20, 60, 16 }, Style::TextStrong, Align::Left, Style::SmallSize);
				}
			}

			if (splineHover.What == SplineGrab::Kind::Line && splineGrab.What == SplineGrab::Kind::None)
			{
				const Point at = dot(splineHover.Start, 4.0f, WithAlpha(Style::Accent, 0.5f), Style::TextStrong);
				const std::string hint = "Double-click to add a point";
				const Rect tag{ at.X + 14, at.Y + 12, gui.MeasureText(hint) + 14, 20 };
				gui.Fill(tag, Hex(0x000000, 0.75f), Style::Radius);
				gui.Text(hint, tag, Style::Text, Align::Center);
			}
		}

		for (const PlaceMark& mark : GetPlaceMarks(selection.front()))
		{
			const SplineGrab& grab = splineGrab.What != SplineGrab::Kind::None ? splineGrab : splineHover;
			const bool over = grab.What == SplineGrab::Kind::Place && grab.Mark.Type == mark.Type && grab.Mark.Field == mark.Field;
			const Point at = dot(mark.At.Position, over ? 8.0f : 6.5f, Style::Accent, Style::TextStrong, true);
			const Engine::TypeDesc* type = types.Find(mark.Type);
			const Engine::FieldDesc* field = type ? type->FindField(mark.Field) : nullptr;
			char number[32];
			std::snprintf(number, sizeof(number), " %.2f", mark.Place);
			const std::string text = (field ? type->GetFieldLabel(*field) : mark.Field) + (over ? std::string(number) : std::string());
			const Rect tag{ at.X + 12, at.Y - 10, gui.MeasureText(text) + 12, 20 };
			gui.Fill(tag, Hex(0x000000, 0.7f), Style::Radius);
			gui.Text(text, tag, over ? Style::TextStrong : Style::Text, Align::Center);
		}
	}

	// --- In the inspector -------------------------------------------------------------

	void Editor::InspectSpline(Rect& area)
	{
		const std::uint64_t id = GetEditedSpline();

		if (id == 0)
		{
			return;
		}

		const Curve& curve = curves.at(id);
		const Spline& spline = curve.Source;
		gui.PushId("Points");
		const auto row = [&](std::string_view label, std::string_view tip = {})
		{
			Rect line = area.CutTop(24).Inset(0, 1.5f);
			const Rect left = line.CutLeft(std::clamp(area.W * 0.4f, 70.0f, 170.0f));
			gui.Text(label, left, Style::Text);

			if (!tip.empty())
			{
				gui.Tooltip(left, tip);
			}

			return line;
		};
		char text[96];
		std::snprintf(text, sizeof(text), "%zu, %.1f m of line", spline.Points.size(), curve.Line.GetLength());
		gui.Text(text, row("Points"), Style::TextDim);
		const auto change = [&](Spline next, const std::string& label, const std::string& key)
		{
			Defer(
				[this, id, next = std::move(next), label, key]
				{
					PutSpline(session, types, id, next, label, key);
				});
		};

		// The numbers of the chosen points.
		if (splinePoints.empty())
		{
			area.CutTop(gui.TextBlock("Click a point in the scene to change it, or the line twice to add one. Shift takes several.", area, Style::TextDim, Style::SmallSize) + 4);
		}
		else
		{
			std::string which;

			for (std::size_t i = 0; i < splinePoints.size() && i < 8; ++i)
			{
				which += (i ? ", " : "") + std::to_string(splinePoints[i]);
			}

			gui.Text(which + (splinePoints.size() > 8 ? ", ..." : ""), row("Chosen"), Style::AccentBright);
			const auto number = [&](const char* label, const char* tip, float least, float most, const auto& get, const auto& set)
			{
				const Rect line = row(label, tip);
				double value = get(splinePoints.front());
				Gui::NumberOptions options{ .Min = least, .Max = most, .Step = 0.05 };
				options.Mixed = std::any_of(splinePoints.begin(), splinePoints.end(), [&](std::size_t point) { return static_cast<double>(get(point)) != value; });
				const EditResult result = gui.Number(label, line, value, options);

				if (result.Changed)
				{
					Spline next = spline;
					set(next, static_cast<float>(value));
					change(std::move(next), std::string("Change ") + label, std::string("SplinePoint.") + label);
				}

				if (result.Committed)
				{
					Defer([this] { session.Seal(); });
				}
			};

			if (splinePoints.size() == 1)
			{
				const std::size_t point = splinePoints.front();
				Rect line = row("Position");
				const float each = line.W / 3.0f;
				const Color* marks[3] = { &Style::AxisX, &Style::AxisY, &Style::AxisZ };
				constexpr const char* names[3] = { "X", "Y", "Z" };

				for (int axis = 0; axis < 3; ++axis)
				{
					double value = spline.Points[point][axis];
					const EditResult result = gui.Number(names[axis], line.CutLeft(each).Inset(axis > 0 ? 1.5f : 0.0f, 0), value, { .Step = 0.05, .Mark = marks[axis] });

					if (result.Changed)
					{
						Spline next = spline;
						next.Points[point][axis] = static_cast<float>(value);
						change(std::move(next), "Move Point", "SplinePoint.Position");
					}

					if (result.Committed)
					{
						Defer([this] { session.Seal(); });
					}
				}
			}

			if (spline.Shape == Engine::SplineShape::Corners)
			{
				number("Radius", "How widely the corner is rounded, in metres.", 0.0f, 100000.0f, [&](std::size_t point) { return spline.GetRadius(point); },
					[&](Spline& next, float value) { SetRadii(next, splinePoints, value); });
			}

			number("Width", "Edge to edge. 0: as wide as the whole line is.", 0.0f, 10000.0f,
				[&](std::size_t point) { return point < spline.Widths.size() ? spline.Widths[point] : 0.0f; },
				[&](Spline& next, float value) { SetWidths(next, splinePoints, value); });
			number("Bank", "Degrees, the right side down.", -80.0f, 80.0f, [&](std::size_t point) { return spline.GetBank(point); },
				[&](Spline& next, float value) { SetBanks(next, splinePoints, value); });
		}

		area.CutTop(3);
		Rect buttons = area.CutTop(24);
		const float each = (buttons.W - 8.0f) / 3.0f;
		const auto button = [&](const char* label, const char* tip, bool enabled, auto action)
		{
			const Rect place = buttons.CutLeft(each);
			buttons.CutLeft(4);

			if (gui.Button(label, place, enabled))
			{
				Defer(action);
			}

			gui.Tooltip(place, tip);
		};
		button("Add", "After the last chosen point, or at the end", true,
			[this, id]
			{
				const Curve& now = curves.at(id);
				Spline next = now.Source;
				const std::size_t point = next.Insert(splinePoints.empty() ? next.GetSegmentCount() : splinePoints.back(), 0.5f);
				PutSpline(session, types, id, std::move(next), "Add Point");
				SelectPoints({ point });
			});
		button("Delete", "The chosen points (Del in the scene)", !splinePoints.empty(), [this] { DeletePoints(); });
		button("Choose All", "All points", !spline.Points.empty(), [this] { ChooseAllPoints(); });
		area.CutTop(4);
		buttons = area.CutTop(24);
		button("On Ground", "Puts the chosen points, or all, on what is under them (End)", !spline.Points.empty(), [this] { PutOnGround(); });
		button("Reverse", "The line runs the other way", spline.Points.size() > 1,
			[this, id]
			{
				Spline next = curves.at(id).Source;
				next.Reverse();
				PutSpline(session, types, id, std::move(next), "Reverse Line");
				SelectPoints({});
			});
		button("Smooth", "Handles that make a smooth line", spline.Shape == Engine::SplineShape::Handles && spline.Points.size() > 1,
			[this, id]
			{
				Spline next = curves.at(id).Source;
				next.MakeHandles();
				PutSpline(session, types, id, std::move(next), "Smooth Line");
			});
		gui.PopId();
	}

	void Editor::ChooseAllPoints()
	{
		PointIds all(curves.contains(splineEntity) ? curves.at(splineEntity).Source.Points.size() : 0);

		for (std::size_t i = 0; i < all.size(); ++i)
		{
			all[i] = i;
		}

		SelectPoints(std::move(all));
	}

	// For scripts: "point:3", "line:3.5", "width:3", "in:3", "out:3" of the selected spline, or
	// "place:Jump.At".
	std::optional<Point> Editor::FindSplinePoint(const std::string& what)
	{
		const std::size_t colon = what.find(':');
		const std::string kind = what.substr(0, colon);
		const std::string rest = colon == std::string::npos ? std::string() : what.substr(colon + 1);
		std::optional<glm::vec3> place;

		if (kind == "place" && selection.size() == 1)
		{
			for (const PlaceMark& mark : GetPlaceMarks(selection.front()))
			{
				if (mark.Type + "." + mark.Field == rest)
				{
					place = mark.At.Position;
				}
			}
		}
		else if (const std::uint64_t id = GetEditedSpline(); id != 0 && !rest.empty())
		{
			const Curve& curve = curves.at(id);
			const float number = std::stof(rest);
			const auto point = static_cast<std::size_t>(number);

			if (kind == "line")
			{
				place = curve.Line.At(curve.Line.ToDistance(number)).Position;
			}
			// The handles beside a point are there only while it is chosen.
			else if (point < curve.Source.Points.size() &&
				(kind == "point" || std::find(splinePoints.begin(), splinePoints.end(), point) != splinePoints.end()))
			{
				const auto sample = curve.Line.At(curve.Line.ToDistance(number));
				const glm::vec3 own = curve.Source.Points[point] +
					(kind == "in" ? curve.Source.GetIn(point) : kind == "out" ? curve.Source.GetOut(point) : glm::vec3(0.0f));
				place = kind == "width" ? sample.Position + sample.GetRight() * GetSplineWidth(id, point) * 0.5f : glm::vec3(curve.World * glm::vec4(own, 1.0f));
			}
		}

		bool visible = false;
		const Point point = place ? Project(*place, visible) : Point();
		return visible ? std::optional(point) : std::nullopt;
	}

} // namespace SwimEditor
