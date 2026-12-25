#include "Engine/Systems/Physics/ClothSheet.h"
#include "Tests/Framework/Test.h"

#include <cmath>
#include <cstring>

namespace
{

	constexpr float Frame = 1.0f / 60.0f;

	// A net 2.4 x 2.4 m standing in the plane x = 0, all of its edge pinned.
	Engine::ClothSheet MakeNet()
	{
		constexpr int Size = 21;
		auto desc = Engine::ClothSheet::MakeGrid(
			Size, Size, [](int column, int row) { return glm::vec3(0.0f, 0.5f + 0.12f * float(row), -1.2f + 0.12f * float(column)); }, false, 0.004f);
		desc.InverseMasses.assign(desc.Points.size(), 1.0f / desc.ParticleMass);

		for (int i = 0; i < Size; ++i)
		{
			for (const int particle : { i, (Size - 1) * Size + i, i * Size, i * Size + Size - 1 })
			{
				desc.InverseMasses[std::size_t(particle)] = 0.0f;
			}
		}

		for (auto& link : desc.Links)
		{
			link.Length *= 1.06f; // Hung with slack.
		}

		return Engine::ClothSheet(std::move(desc));
	}

	Engine::ClothSheet MakeCurtain()
	{
		auto desc = Engine::ClothSheet::MakeGrid(12, 16, [](int column, int row) { return glm::vec3(0.1f * float(column), 3.0f, 0.1f * float(row)); });
		desc.InverseMasses.assign(desc.Points.size(), 1.0f / desc.ParticleMass);

		for (std::size_t i = 0; i < 12; ++i)
		{
			desc.InverseMasses[i] = 0.0f;
		}

		return Engine::ClothSheet(std::move(desc));
	}

} // namespace

SWIM_TEST("Physics.ClothSheet", "PinsHoldAndLinksKeepTheirLength")
{
	auto curtain = MakeCurtain();
	bool within = true;

	for (int frame = 0; frame < 600; ++frame)
	{
		curtain.Update(Frame);
		// The swing down pulls hardest; even then it is cloth and not rubber.
		within = within && curtain.GetMaxStretch() < 1.08f;
	}

	SWIM_CHECK(within);
	SWIM_CHECK(curtain.GetMaxStretch() < 1.03f);

	for (std::uint32_t i = 0; i < 12; ++i)
	{
		SWIM_CHECK(curtain.IsPinned(i));
		SWIM_CHECK(curtain.GetPositions()[i] == curtain.GetRestPositions()[i]);
	}

	// It fell from lying flat to hanging down.
	SWIM_CHECK(curtain.GetPositions()[12 * 15 + 5].y < 1.65f);
}

SWIM_TEST("Physics.ClothSheet", "AFastBallIsCaught")
{
	for (const float speed : { 12.0f, 35.0f, 55.0f })
	{
		// Straight at a crossing and through the middle of a cell.
		for (const float aside : { 0.0f, 0.06f })
		{
			auto net = MakeNet();

			for (int frame = 0; frame < 60; ++frame)
			{
				net.Update(Frame);
			}

			Engine::ClothSphere ball;
			ball.Position = { -1.0f, 1.7f + aside, aside };
			ball.Velocity = { speed, 0.0f, 0.0f };
			ball.Radius = 0.11f;
			ball.Mass = 0.43f;
			float farthest = ball.Position.x;
			glm::vec3 impulse(0.0f);

			for (int frame = 0; frame < 60; ++frame)
			{
				net.Update(Frame, { std::span(&ball, 1), {}, {}, {} });
				farthest = std::max(farthest, ball.Position.x);
				impulse += ball.Impulse;
			}

			SWIM_CHECK(farthest > 0.0f);
			SWIM_CHECK(farthest < 0.75f);
			SWIM_CHECK(ball.Velocity.x < speed * 0.35f);
			SWIM_CHECK(impulse.x < -0.43f * speed * 0.6f);
			// What it was given is what its speed says.
			SWIM_CHECK(std::abs(impulse.x - 0.43f * (ball.Velocity.x - speed)) < 0.05f * speed);
		}
	}
}

SWIM_TEST("Physics.ClothSheet", "ACarriedBallTakesTheNetAlong")
{
	auto net = MakeNet();
	Engine::ClothSphere ball;
	ball.Position = { -0.8f, 1.7f, 0.0f };
	ball.Radius = 0.11f;
	int contacts = 0;

	for (int frame = 0; frame < 3; ++frame)
	{
		ball.Velocity = { 20.0f, 0.0f, 0.0f };
		net.Update(Frame, { std::span(&ball, 1), {}, {}, {} });
		contacts += ball.Contacts;
	}

	// Nothing stopped it, and no string is left inside or behind it on its way.
	SWIM_CHECK(std::abs(ball.Position.x - 0.2f) < 1.0e-3f);
	SWIM_CHECK(contacts > 0);
	SWIM_CHECK(ball.Impulse.x < 0.0f);

	for (const auto& p : net.GetPositions())
	{
		SWIM_CHECK(glm::length(p - ball.Position) > 0.105f);
	}
}

SWIM_TEST("Physics.ClothSheet", "ABallNothingStopsNeverSlipsThrough")
{
	// Carried twice as far as the net reaches: the strings stretch, they do not part.
	for (const float speed : { 8.0f, 35.0f })
	{
		for (const glm::vec2 aim : { glm::vec2(1.7f, 0.0f), glm::vec2(1.76f, 0.06f), glm::vec2(2.5f, -0.8f) })
		{
			auto net = MakeNet();
			Engine::ClothSphere ball;
			ball.Position = { -0.5f, aim.x, aim.y };
			ball.Radius = 0.112f;
			ball.Grip = 0.95f;
			net.Settings.Reach = 0.0f;
			net.Settings.Iterations = 6;

			for (int frame = 0; frame < 60; ++frame)
			{
				ball.Velocity = { std::min(speed, (0.8f - ball.Position.x) / Frame), 0.0f, 0.0f };
				net.Update(Frame, { std::span(&ball, 1), {}, {}, {} });
			}

			// Strings lie over the far side of it.
			int over = 0;

			for (const auto& p : net.GetPositions())
			{
				over += p.x > ball.Position.x && glm::length(p - ball.Position) < 0.16f;
			}

			SWIM_CHECK(over >= 1);
		}
	}
}

SWIM_TEST("Physics.ClothSheet", "SleepsWhenStillAndWakesWhenTouched")
{
	auto net = MakeNet();
	int frames = 0;

	while (net.IsAwake() && frames < 60 * 20)
	{
		net.Update(Frame);
		++frames;
	}

	SWIM_REQUIRE(!net.IsAwake());
	const auto revision = net.GetRevision();
	SWIM_CHECK(!net.Update(Frame));
	SWIM_CHECK_EQUAL(net.GetRevision(), revision);

	Engine::ClothSphere ball;
	ball.Position = { -3.0f, 1.7f, 0.0f };
	ball.Velocity = { 1.0f, 0.0f, 0.0f };
	SWIM_CHECK(!net.Update(Frame, { std::span(&ball, 1), {}, {}, {} })); // Far away.
	ball.Position = { -0.12f, 1.7f, 0.0f };
	ball.Velocity = { 5.0f, 0.0f, 0.0f };
	SWIM_CHECK(net.Update(Frame, { std::span(&ball, 1), {}, {}, {} }));
	SWIM_CHECK(net.IsAwake());
}

SWIM_TEST("Physics.ClothSheet", "SolidsKeepItOut")
{
	auto curtain = MakeCurtain();
	const Engine::ClothCapsule bar{ { -1.0f, 2.2f, 0.7f }, { 3.0f, 2.2f, 0.7f }, {}, {}, 0.15f };
	const Engine::ClothPlane ground{ { 0.0f, 1.0f, 0.0f }, 1.9f };
	const Engine::ClothBox block{ { 0.5f, 2.0f, 0.1f }, { 0.4f, 0.3f, 0.1f }, glm::angleAxis(0.4f, glm::vec3(0, 1, 0)) };

	for (int frame = 0; frame < 300; ++frame)
	{
		curtain.Update(Frame, { {}, std::span(&bar, 1), std::span(&ground, 1), std::span(&block, 1) });
	}

	for (std::uint32_t i = 12; i < curtain.GetCount(); ++i)
	{
		const auto& p = curtain.GetPositions()[i];
		SWIM_CHECK(p.y > 1.89f);
		SWIM_CHECK(glm::length(glm::vec2(p.y - 2.2f, p.z - 0.7f)) > 0.13f);
		const glm::vec3 local = glm::conjugate(block.Rotation) * (p - block.Center);
		SWIM_CHECK(glm::any(glm::greaterThan(glm::abs(local), block.HalfExtents - 0.02f)));
	}
}

SWIM_TEST("Physics.ClothSheet", "TheSameCallsGiveTheSameCloth")
{
	const auto run = []
	{
		auto net = MakeNet();
		net.Wind = [](const glm::vec3& p) { return glm::vec3(1.5f * std::sin(p.z * 3.0f), 0.0f, 0.4f); };
		Engine::ClothSphere ball;
		ball.Position = { -1.0f, 1.5f, 0.2f };
		ball.Velocity = { 28.0f, 2.0f, -1.0f };
		ball.Mass = 0.43f;

		for (int frame = 0; frame < 120; ++frame)
		{
			net.Update(Frame, { std::span(&ball, 1), {}, {}, {} });
		}

		return std::vector<glm::vec3>(net.GetPositions().begin(), net.GetPositions().end());
	};
	const auto first = run();
	const auto second = run();
	SWIM_REQUIRE(first.size() == second.size());
	SWIM_CHECK(std::memcmp(first.data(), second.data(), first.size() * sizeof(glm::vec3)) == 0);
}

SWIM_TEST("Physics.ClothSheet", "RefusesWhatCannotHold")
{
	Engine::ClothSheetDesc desc;
	desc.Points = { { 0, 0, 0 }, { 1, 0, 0 } };
	desc.Links = { { 0, 2, 1.0f } };
	SWIM_CHECK_THROWS(Engine::ClothSheet{ desc }, std::invalid_argument);
	desc.Links = { { 0, 1, 1.0f } };
	desc.InverseMasses = { 0.0f };
	SWIM_CHECK_THROWS(Engine::ClothSheet{ desc }, std::invalid_argument);
}
