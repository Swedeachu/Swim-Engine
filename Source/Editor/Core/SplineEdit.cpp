#include "Editor/Core/SplineEdit.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <functional>

namespace SwimEditor
{

	namespace
	{

		constexpr std::string_view SplineType = "Spline";

		template <typename T> void SetEach(Engine::Spline& spline, std::vector<T>& list, std::span<const std::size_t> points, const T& value)
		{
			list.resize(spline.Points.size(), T(0.0f));

			for (const std::size_t point : points)
			{
				if (point < list.size())
				{
					list[point] = value;
				}
			}
		}

	} // namespace

	std::optional<Engine::Spline> ReadSpline(const Engine::TypeRegistry& types, const Engine::EntityRecord& record)
	{
		const Engine::ComponentRecord* component = record.Find(SplineType);
		const Engine::TypeDesc* type = types.Find(SplineType);

		if (!component || !type)
		{
			return std::nullopt;
		}

		Engine::Spline spline;
		type->Write(&spline, component->Fields);
		return spline;
	}

	void WriteSpline(const Engine::TypeRegistry& types, Engine::EntityRecord& record, Engine::Spline spline)
	{
		const Engine::TypeDesc& type = *types.Find(SplineType);

		if (!record.Find(SplineType))
		{
			record.Components.push_back(MakeComponent(type));
		}

		spline.Trim();
		auto& fields = record.Find(SplineType)->Fields;

		for (Engine::ValueField& field : type.Read(&spline))
		{
			Engine::SetField(fields, field.Name, std::move(field.Item));
		}
	}

	void PutSpline(EditSession& session, const Engine::TypeRegistry& types, std::uint64_t id, Engine::Spline spline, const std::string& label,
		const std::string& mergeKey)
	{
		const Engine::EntityRecord* record = session.GetDocument().Find(id);

		if (!record)
		{
			return;
		}

		Engine::EntityRecord next = *record;
		WriteSpline(types, next, std::move(spline));
		const EditScope scope(session, label + " of " + record->Name, mergeKey);
		session.Put(std::move(next));
	}

	std::uint64_t FindSplineAbove(const Engine::SceneDocument& document, std::uint64_t id)
	{
		const Engine::EntityRecord* record = document.Find(id);
		std::size_t left = document.GetCount(); // A file may have a circle in it.

		while (record && record->Parent != 0 && left-- > 0)
		{
			record = document.Find(record->Parent);

			if (record && record->Find(SplineType))
			{
				return record->Id;
			}
		}

		return 0;
	}

	void MovePoints(Engine::Spline& spline, std::span<const std::size_t> points, const glm::vec3& by)
	{
		for (const std::size_t point : points)
		{
			if (point < spline.Points.size())
			{
				spline.Points[point] += by;
			}
		}
	}

	void TurnPoints(Engine::Spline& spline, std::span<const std::size_t> points, const glm::vec3& pivot, const glm::vec3& axis, float degrees)
	{
		const glm::mat3 turn(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), axis));

		for (const std::size_t point : points)
		{
			if (point >= spline.Points.size())
			{
				continue;
			}

			if (points.size() > 1)
			{
				spline.Points[point] = pivot + turn * (spline.Points[point] - pivot);
			}

			if (point < spline.In.size())
			{
				spline.In[point] = turn * spline.In[point];
			}

			if (point < spline.Out.size())
			{
				spline.Out[point] = turn * spline.Out[point];
			}
		}
	}

	void SetRadii(Engine::Spline& spline, std::span<const std::size_t> points, float radius)
	{
		SetEach(spline, spline.Radii, points, std::max(radius, 0.0f));
	}

	void SetWidths(Engine::Spline& spline, std::span<const std::size_t> points, float width)
	{
		SetEach(spline, spline.Widths, points, std::max(width, 0.0f));
	}

	void SetBanks(Engine::Spline& spline, std::span<const std::size_t> points, float degrees)
	{
		SetEach(spline, spline.Banks, points, std::clamp(degrees, -80.0f, 80.0f));
	}

	void SetHandle(Engine::Spline& spline, std::size_t point, bool out, const glm::vec3& handle, bool both)
	{
		if (point >= spline.Points.size())
		{
			return;
		}

		spline.In.resize(spline.Points.size(), glm::vec3(0.0f));
		spline.Out.resize(spline.Points.size(), glm::vec3(0.0f));
		(out ? spline.Out : spline.In)[point] = handle;
		glm::vec3& other = (out ? spline.In : spline.Out)[point];
		const float length = glm::length(handle);

		if (both && length > 1.0e-5f)
		{
			other = -handle / length * glm::length(other);
		}
	}

	void RemovePoints(Engine::Spline& spline, std::span<const std::size_t> points)
	{
		PointIds sorted(points.begin(), points.end());
		std::sort(sorted.begin(), sorted.end(), std::greater<>());
		sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

		for (const std::size_t point : sorted)
		{
			if (point < spline.Points.size())
			{
				spline.Remove(point);
			}
		}
	}

	Engine::Spline ToWorld(Engine::Spline spline, const glm::mat4& matrix)
	{
		for (glm::vec3& point : spline.Points)
		{
			point = glm::vec3(matrix * glm::vec4(point, 1.0f));
		}

		for (auto* handles : { &spline.In, &spline.Out })
		{
			for (glm::vec3& handle : *handles)
			{
				handle = glm::vec3(matrix * glm::vec4(handle, 0.0f));
			}
		}

		return spline;
	}

} // namespace SwimEditor
