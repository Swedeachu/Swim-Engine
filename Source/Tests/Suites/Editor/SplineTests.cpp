#include "Tests/Framework/Test.h"

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Editor/Core/SplineEdit.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <cmath>

using namespace Engine;
using namespace SwimEditor;

namespace
{

	bool Near(const glm::vec3& a, const glm::vec3& b, float slack = 1.0e-3f)
	{
		return glm::length(a - b) <= slack;
	}

	Spline MakeSquare(SplineShape shape)
	{
		Spline spline;
		spline.Shape = shape;
		spline.Closed = true;
		spline.Points = { { 0, 0, 0 }, { 100, 0, 0 }, { 100, 0, 100 }, { 0, 0, 100 } };
		return spline;
	}

	// How far the points of one line are from the other, at most.
	float Apart(const SplineCurve& a, const SplineCurve& b)
	{
		float most = 0.0f;

		for (const auto& sample : a.GetSamples())
		{
			most = std::max(most, glm::length(sample.Position - b.At(b.FindNearest(sample.Position)).Position));
		}

		return most;
	}

} // namespace

SWIM_TEST("Editor.Spline", "CornersAreRoundedWithTheirRadius")
{
	Spline spline = MakeSquare(SplineShape::Corners);
	SWIM_CHECK(std::abs(SplineCurve(spline, 0.5f).GetLength() - 400.0f) < 0.01f);
	spline.Radii = { 20, 20, 20, 20 };
	const SplineCurve curve(spline, 0.25f);
	SWIM_CHECK(std::abs(curve.GetLength() - (400.0f - 8 * 20.0f + 2.0f * 3.14159265f * 20.0f)) < 0.2f);

	for (const auto& sample : curve.GetSamples())
	{
		// Never outside of the square, and on the circle where it bends.
		SWIM_CHECK(sample.Position.x > -0.01f && sample.Position.x < 100.01f);

		if (sample.Position.x < 20.0f && sample.Position.z < 20.0f)
		{
			SWIM_CHECK(std::abs(glm::length(sample.Position - glm::vec3(20, 0, 20)) - 20.0f) < 0.05f);
		}
	}
}

SWIM_TEST("Editor.Spline", "RunsThroughItsPoints")
{
	for (const SplineShape shape : { SplineShape::Smooth, SplineShape::Handles })
	{
		for (const bool closed : { false, true })
		{
			Spline spline = MakeSquare(shape);
			spline.Closed = closed;

			if (shape == SplineShape::Handles)
			{
				spline.MakeHandles();
			}

			const SplineCurve curve(spline, 0.5f);

			for (std::size_t i = 0; i < spline.Points.size(); ++i)
			{
				const float place = static_cast<float>(i);
				SWIM_CHECK(Near(curve.At(curve.ToDistance(place)).Position, spline.Points[i], 0.01f));
				SWIM_CHECK(std::abs(curve.ToPlace(curve.ToDistance(place + 0.25f * static_cast<float>(closed || i + 1 < spline.Points.size()))) -
							   (place + 0.25f * static_cast<float>(closed || i + 1 < spline.Points.size()))) < 0.01f);
			}
		}
	}
}

SWIM_TEST("Editor.Spline", "InsertKeepsTheLine")
{
	Spline handles = MakeSquare(SplineShape::Handles);
	handles.MakeHandles();
	Spline next = handles;
	SWIM_CHECK(next.Insert(3, 0.3f) == 4); // Between the last and the first.
	SWIM_CHECK(next.Points.size() == 5);
	SWIM_CHECK(Apart(SplineCurve(handles, 0.5f), SplineCurve(next, 0.5f)) < 0.05f);

	Spline corners = MakeSquare(SplineShape::Corners);
	corners.Widths = { 10, 20, 0, 0 };
	corners.Banks = { 0, 8, 0, 0 };
	next = corners;
	next.Insert(0, 0.5f);
	SWIM_CHECK(Near(next.Points[1], { 50, 0, 0 }));
	SWIM_CHECK(std::abs(next.Widths[1] - 15.0f) < 0.001f);
	SWIM_CHECK(std::abs(next.Banks[1] - 4.0f) < 0.001f);
	SWIM_CHECK(next.Banks[2] == 8.0f);
	next = corners;
	next.Insert(1, 0.5f);
	SWIM_CHECK(next.Widths[2] == 0.0f); // One of its neighbours is as wide as the line.
	next = corners;
	next.Remove(1);
	SWIM_CHECK(next.Points.size() == 3 && next.Banks.empty() && next.Widths.size() == 3);

	Spline empty;
	SWIM_CHECK(empty.Insert(0, 0.5f) == 0);
	SWIM_CHECK(empty.Insert(0, 0.5f) == 1);
	SWIM_CHECK(empty.Points.size() == 2);
}

SWIM_TEST("Editor.Spline", "WidthAndBankEaseBetweenPoints")
{
	Spline spline;
	spline.Shape = SplineShape::Corners;
	spline.Width = 12.0f;
	spline.Points = { { 0, 0, 0 }, { 0, 0, -100 }, { 0, 0, -200 } };
	spline.Widths = { 0, 30, 0 };
	spline.Banks = { 0, 10, 0 };
	const SplineCurve curve(spline, 1.0f);
	SWIM_CHECK(std::abs(curve.At(0).Width - 12.0f) < 0.01f);
	SWIM_CHECK(std::abs(curve.At(50).Width - 21.0f) < 0.1f);
	SWIM_CHECK(std::abs(curve.At(100).Width - 30.0f) < 0.01f);
	SWIM_CHECK(std::abs(curve.At(200).Width - 12.0f) < 0.01f);
	// Towards -Z right is +X, and the right side goes down.
	const glm::vec3 right = curve.At(100).GetRight();
	SWIM_CHECK(right.x > 0.9f && right.y < -0.1f);
	SWIM_CHECK(std::abs(curve.At(150).GetRight().y) < std::abs(right.y));
}

SWIM_TEST("Editor.Spline", "EditsAreOneStepEachAndSurviveTheFile")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	EditSession session;
	session.Open({});
	EntityRecord record = MakeEntity("Road", {});
	record.Components.push_back(MakeComponent(*types.Find("Spline")));
	record.Components.back().Fields.push_back({ "ZFromLater", Value::MakeInt(7) }); // A newer version's.
	const std::uint64_t id = AddEntity(session, std::move(record));
	const SceneDocument before = session.GetDocument();
	Spline spline = MakeSquare(SplineShape::Corners);
	SetWidths(spline, std::array<std::size_t, 2>{ 1, 3 }, 18.5f);
	SetBanks(spline, std::array<std::size_t, 1>{ 2 }, -7.25f);
	PutSpline(session, types, id, spline, "Draw");
	SWIM_CHECK(session.GetPosition() == 2);
	auto read = ReadSpline(types, *session.GetDocument().Find(id));
	spline.Trim();
	SWIM_REQUIRE(read.has_value());
	SWIM_CHECK(*read == spline);
	SWIM_CHECK(FindField(session.GetDocument().Find(id)->Find("Spline")->Fields, "ZFromLater") != nullptr);

	// A drag of many steps is one.
	for (int i = 1; i <= 10; ++i)
	{
		Spline next = spline;
		MovePoints(next, std::array<std::size_t, 2>{ 0, 1 }, { static_cast<float>(i), 0, 0 });
		PutSpline(session, types, id, next, "Move", "spline");
	}

	SWIM_CHECK(session.GetPosition() == 3);
	const auto file = ReadSceneFile(WriteSceneFile(session.GetDocument()));
	SWIM_REQUIRE(file.has_value());
	SWIM_CHECK(*file == session.GetDocument());
	SWIM_CHECK(Near(ReadSpline(types, *file->Find(id))->Points[1], { 110, 0, 0 }, 0.0f));
	session.Undo();
	session.Undo();
	SWIM_CHECK(session.GetDocument() == before);
}

SWIM_TEST("Editor.Spline", "HandlesTurnTogether")
{
	Spline spline = MakeSquare(SplineShape::Handles);
	spline.MakeHandles();
	const float length = glm::length(spline.In[1]);
	SetHandle(spline, 1, true, { 0, 0, 30 }, true);
	SWIM_CHECK(Near(spline.In[1], { 0, 0, -length }));
	SetHandle(spline, 1, true, { 5, 0, 0 }, false);
	SWIM_CHECK(Near(spline.In[1], { 0, 0, -length }));
	TurnPoints(spline, std::array<std::size_t, 1>{ 1 }, { 0, 0, 0 }, { 0, 1, 0 }, 90.0f);
	SWIM_CHECK(Near(spline.Points[1], { 100, 0, 0 })); // One point alone stays; its handles turn.
	SWIM_CHECK(Near(spline.Out[1], { 0, 0, -5 }));
	const Spline kept = spline;
	spline.Reverse();
	SWIM_CHECK(Near(spline.In[2], kept.Out[1]));
	RemovePoints(spline, std::array<std::size_t, 3>{ 0, 2, 0 });
	SWIM_CHECK(spline.Points.size() == 2);
}
