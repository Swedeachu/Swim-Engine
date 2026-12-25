#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine
{

	class SceneDocument;
	struct TypeContext;

	// Code of a game that works on a scene as a whole. While a scene is edited it makes what the
	// scene's data stands for (a course from a spline and a few numbers), so that the view shows
	// the game's own picture of it; when a scene is played it may take the game from there. One
	// is made for each scene that is entered, by every factory registered with
	// TypeRegistry::Builder. Main thread; long work belongs on helper threads.
	class SceneBuilder
	{

	  public:

		virtual ~SceneBuilder() = default;

		// Once a frame. The document is the scene as data, with what was changed a moment ago;
		// the revision changes whenever it does.
		virtual void Update(const SceneDocument& document, std::uint64_t revision, double dt) = 0;

		// The scene is being left: what it made in there and with the renderer goes now.
		virtual void Leave() {}

		// Whether what it shows may move by itself. Off while a scene is only edited: then planes
		// stand where they are and flags do not wave, so that what is seen is what is set.
		void SetAnimated(bool value) { animated = value; }

		bool IsAnimated() const { return animated; }

		// What it is working on, for the status bar ("" for nothing).
		virtual std::string GetStatus() const { return {}; }

		// What is wrong with the scene as the game sees it, in words.
		virtual std::vector<std::string> GetProblems() const { return {}; }

		// The ground it made at a place, for putting things on it.
		virtual std::optional<float> GetGround(float x, float z) const
		{
			(void)x;
			(void)z;
			return std::nullopt;
		}

		// The width of a spline that leaves it open, for its handles (0: it does not know).
		virtual float GetSplineWidth(std::uint64_t entity) const
		{
			(void)entity;
			return 0.0f;
		}

	  protected:

		// The time that passes for things that move by themselves.
		double GetMotion(double dt) const { return animated ? dt : 0.0; }

	  private:

		bool animated = true;

	};

} // namespace Engine
