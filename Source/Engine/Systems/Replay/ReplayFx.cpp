#include "Engine/Systems/Replay/ReplayFx.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		constexpr double Pi = 3.14159265358979323846;

		std::uint32_t Hash(std::uint32_t x)
		{
			x ^= x >> 16;
			x *= 0x7FEB352Du;
			x ^= x >> 15;
			x *= 0x846CA68Bu;
			x ^= x >> 16;
			return x;
		}

		// Gradient at lattice point i, in -1..1.
		float Gradient(std::int64_t i, std::uint32_t seed)
		{
			const std::uint32_t h = Hash(static_cast<std::uint32_t>(i) ^ Hash(seed + static_cast<std::uint32_t>(i >> 32) * 0x9E3779B9u));
			return static_cast<float>(h) / 2147483647.5f - 1.0f;
		}

		float Saturate(float v)
		{
			return std::clamp(v, 0.0f, 1.0f);
		}

		float Finite(float v, float fallback)
		{
			return std::isfinite(v) ? v : fallback;
		}

		double FiniteD(double v, double fallback)
		{
			return std::isfinite(v) ? v : fallback;
		}

		Json Vec2Json(const Vec2& v)
		{
			Json j = Json::MakeArray();
			j.Push(static_cast<double>(v[0]));
			j.Push(static_cast<double>(v[1]));
			return j;
		}

		std::optional<Vec2> Vec2FromJson(const Json& j)
		{
			if (!j.IsArray() || j.GetArray().size() < 2)
			{
				return std::nullopt;
			}

			return Vec2{ Finite(j[0].AsFloat(0.5f), 0.5f), Finite(j[1].AsFloat(0.5f), 0.5f) };
		}

		// Envelope that ends at exactly zero at u = 1.
		float Window(float u)
		{
			const float t = Saturate((u - 0.6f) / 0.4f);
			return 1.0f - t * t * (3.0f - 2.0f * t);
		}

	} // namespace

	float GradientNoise(double x, std::uint32_t seed)
	{
		if (!std::isfinite(x))
		{
			return 0.0f;
		}

		const double cell = std::floor(x);
		const std::int64_t i = static_cast<std::int64_t>(cell);
		const float f = static_cast<float>(x - cell);
		const float a = Gradient(i, seed) * f;
		const float b = Gradient(i + 1, seed) * (f - 1.0f);
		const float s = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
		return std::clamp(2.0f * (a + (b - a) * s), -1.0f, 1.0f);
	}

	float LayeredNoise(double x, std::uint32_t seed, int octaves)
	{
		octaves = std::clamp(octaves, 1, 8);
		float sum = 0.0f;
		float norm = 0.0f;
		float amplitude = 1.0f;
		double frequency = 1.0;

		for (int o = 0; o < octaves; ++o)
		{
			sum += amplitude * GradientNoise(x * frequency + o * 17.31, Hash(seed + static_cast<std::uint32_t>(o) * 0x632BE5ABu));
			norm += amplitude;
			amplitude *= 0.5f;
			frequency *= 2.03;
		}

		return sum / norm;
	}

	const char* ToString(FxKind kind)
	{
		switch (kind)
		{
		case FxKind::Shockwave:
			return "shockwave";
		case FxKind::Sparks:
			return "sparks";
		case FxKind::Impact:
			return "impact";
		}

		return "impact";
	}

	bool ParseFxKind(std::string_view text, FxKind& kind)
	{
		for (const FxKind k : { FxKind::Shockwave, FxKind::Sparks, FxKind::Impact })
		{
			if (text == ToString(k))
			{
				kind = k;
				return true;
			}
		}

		return false;
	}

	const char* ToString(FxClock clock)
	{
		return clock == FxClock::Edit ? "edit" : "scene";
	}

	bool ParseFxClock(std::string_view text, FxClock& clock)
	{
		if (text == "scene" || text == "edit")
		{
			clock = text == "edit" ? FxClock::Edit : FxClock::Scene;
			return true;
		}

		return false;
	}

	Json ToJson(const FxEvent& fx)
	{
		Json j = Json::MakeObject();
		j["id"] = static_cast<std::uint64_t>(fx.Id);
		j["kind"] = ToString(fx.Kind);
		j["time"] = fx.Time;
		j["clock"] = ToString(fx.Clock);

		if (fx.World)
		{
			j["world"] = ToJson(*fx.World);
		}

		if (fx.Screen)
		{
			j["screen"] = Vec2Json(*fx.Screen);
		}

		j["strength"] = static_cast<double>(fx.Strength);
		j["duration"] = fx.Duration;
		j["seed"] = static_cast<std::uint64_t>(fx.Seed);

		switch (fx.Kind)
		{
		case FxKind::Shockwave:
			j["radius"] = static_cast<double>(fx.Radius);
			j["thickness"] = static_cast<double>(fx.Thickness);
			j["falloff"] = static_cast<double>(fx.Falloff);
			break;
		case FxKind::Sparks:
			j["count"] = static_cast<std::uint64_t>(fx.Count);
			j["speed"] = static_cast<double>(fx.Speed);
			j["gravity"] = static_cast<double>(fx.Gravity);
			j["direction"] = static_cast<double>(fx.Direction);
			j["spread"] = static_cast<double>(fx.Spread);
			j["width"] = static_cast<double>(fx.Width);
			j["colorStart"] = ToJson(fx.ColorStart);
			j["colorEnd"] = ToJson(fx.ColorEnd);
			break;
		case FxKind::Impact:
			j["flash"] = static_cast<double>(fx.Flash);
			j["flashColor"] = ToJson(fx.FlashColor);
			j["chromatic"] = static_cast<double>(fx.Chromatic);
			j["fovPunch"] = static_cast<double>(fx.FovPunch);
			j["fovFrequency"] = static_cast<double>(fx.FovFrequency);
			j["shake"] = static_cast<double>(fx.Shake);
			j["shakePosition"] = static_cast<double>(fx.ShakePosition);
			j["shakeFrequency"] = static_cast<double>(fx.ShakeFrequency);
			break;
		}

		return j;
	}

	FxEvent FxEventFromJson(const Json& j)
	{
		if (!j.IsObject())
		{
			throw std::runtime_error("an fx event is an object");
		}

		FxKind kind = FxKind::Impact;

		if (!ParseFxKind(j["kind"].AsString("impact"), kind))
		{
			throw std::runtime_error("fx kind must be shockwave, sparks or impact");
		}

		FxEvent fx = FxDefaults(kind);
		fx.Id = static_cast<std::uint32_t>(std::clamp<std::int64_t>(j["id"].AsInt(0), 0, 0xFFFFFFFF));
		fx.Time = std::max(FiniteD(j["time"].AsNumber(0.0), 0.0), 0.0);

		if (!ParseFxClock(j["clock"].AsString("scene"), fx.Clock))
		{
			throw std::runtime_error("fx clock must be scene or edit");
		}

		if (j["world"].IsArray())
		{
			fx.World = Vec3FromJson(j["world"]);
		}

		fx.Screen = Vec2FromJson(j["screen"]);
		fx.Strength = std::clamp(Finite(j["strength"].AsFloat(1.0f), 1.0f), 0.0f, 10.0f);
		fx.Duration = std::clamp(FiniteD(j["duration"].AsNumber(fx.Duration), fx.Duration), 0.01, 30.0);
		fx.Seed = static_cast<std::uint32_t>(j["seed"].AsInt(1) & 0xFFFFFFFF);
		const auto f = [&](const char* name, float& value, float lo, float hi)
		{
			value = std::clamp(Finite(j[name].AsFloat(value), value), lo, hi);
		};
		f("radius", fx.Radius, 0.0f, 4.0f);
		f("thickness", fx.Thickness, 0.001f, 1.0f);
		f("falloff", fx.Falloff, 0.1f, 8.0f);
		fx.Count = static_cast<std::uint32_t>(std::clamp<std::int64_t>(j["count"].AsInt(fx.Count), 0, 128));
		f("speed", fx.Speed, 0.0f, 10.0f);
		f("gravity", fx.Gravity, -20.0f, 20.0f);
		f("direction", fx.Direction, -360.0f, 360.0f);
		f("spread", fx.Spread, 0.0f, 360.0f);
		f("width", fx.Width, 0.25f, 16.0f);
		fx.ColorStart = Vec3FromJson(j["colorStart"], fx.ColorStart);
		fx.ColorEnd = Vec3FromJson(j["colorEnd"], fx.ColorEnd);
		f("flash", fx.Flash, 0.0f, 1.0f);
		fx.FlashColor = Vec3FromJson(j["flashColor"], fx.FlashColor);
		f("chromatic", fx.Chromatic, 0.0f, 0.1f);
		f("fovPunch", fx.FovPunch, -45.0f, 45.0f);
		f("fovFrequency", fx.FovFrequency, 0.25f, 20.0f);
		f("shake", fx.Shake, 0.0f, 20.0f);
		f("shakePosition", fx.ShakePosition, 0.0f, 2.0f);
		f("shakeFrequency", fx.ShakeFrequency, 0.25f, 60.0f);
		return fx;
	}

	FxEvent FxDefaults(FxKind kind)
	{
		FxEvent fx;
		fx.Kind = kind;
		fx.Duration = kind == FxKind::Shockwave ? 0.5 : kind == FxKind::Sparks ? 0.6 : 0.7;
		return fx;
	}

	std::vector<FxEvent> FxPreset(std::string_view name)
	{
		const auto make = [](FxKind kind, float strength)
		{
			FxEvent fx = FxDefaults(kind);
			fx.Strength = strength;
			return fx;
		};

		if (name == "impact_small")
		{
			FxEvent hit = make(FxKind::Impact, 0.5f);
			hit.Flash = 0.25f;
			hit.Duration = 0.45;
			FxEvent sparks = make(FxKind::Sparks, 1.0f);
			sparks.Count = 14;
			sparks.Speed = 0.6f;
			sparks.Duration = 0.4;
			return { hit, sparks };
		}

		if (name == "impact_big")
		{
			FxEvent hit = make(FxKind::Impact, 1.0f);
			FxEvent wave = make(FxKind::Shockwave, 0.8f);
			FxEvent sparks = make(FxKind::Sparks, 1.2f);
			sparks.Count = 40;
			sparks.Speed = 1.1f;
			return { hit, wave, sparks };
		}

		if (name == "kill")
		{
			FxEvent hit = make(FxKind::Impact, 1.4f);
			hit.Flash = 0.7f;
			hit.FlashColor = { 1.0f, 0.85f, 0.75f };
			hit.FovPunch = -7.0f;
			hit.Duration = 1.1;
			FxEvent wave = make(FxKind::Shockwave, 1.0f);
			wave.Radius = 0.4f;
			wave.Thickness = 0.08f;
			wave.Duration = 0.8;
			FxEvent sparks = make(FxKind::Sparks, 1.5f);
			sparks.Count = 72;
			sparks.Speed = 1.4f;
			sparks.Duration = 0.9;
			sparks.ColorEnd = { 1.0f, 0.15f, 0.05f };
			return { hit, wave, sparks };
		}

		return {};
	}

	const std::vector<std::string>& FxPresetNames()
	{
		static const std::vector<std::string> names{ "impact_small", "impact_big", "kill" };
		return names;
	}

	bool FxState::Active() const
	{
		return !Shockwaves.empty() || !Sparks.empty() || Flash > 0.0f || Chromatic > 0.0f || FovDelta != 0.0f ||
			ShakeRotation != Vec3{ 0.0f, 0.0f, 0.0f } || ShakePosition != Vec3{ 0.0f, 0.0f, 0.0f };
	}

	double SceneAge(const ReplayProject& project, double spanStart, double spanIn, double spawn, double now)
	{
		return project.ToRecordingTime(spanIn + (now - spanStart)) - project.ToRecordingTime(spanIn + (spawn - spanStart));
	}

	FxState EvaluateFx(const std::vector<FxEvent>& events, double now, const FxSceneAge& sceneAge)
	{
		FxState state;

		if (!std::isfinite(now))
		{
			return state;
		}

		float flashBest = 0.0f;

		for (const FxEvent& fx : events)
		{
			double age = now - fx.Time;

			if (fx.Clock == FxClock::Scene && sceneAge)
			{
				if (const auto scene = sceneAge(fx.Time, now); scene && std::isfinite(*scene))
				{
					age = *scene;
				}
			}

			if (!(age >= 0.0) || age >= fx.Duration || !(fx.Strength > 0.0f))
			{
				continue;
			}

			const float a = static_cast<float>(age);
			const float u = static_cast<float>(age / fx.Duration);
			const float s = fx.Strength;

			switch (fx.Kind)
			{
			case FxKind::Shockwave:
			{
				const float grow = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
				FxShockwave w;
				w.Id = fx.Id;
				w.World = fx.World;
				w.Screen = fx.Screen;
				w.Radius = fx.Radius * grow;
				w.Thickness = fx.Thickness * (0.6f + 0.4f * u);
				w.Strength = std::min(1.0f, s * std::pow(1.0f - u, fx.Falloff));

				if (w.Strength > 0.0f && w.Radius > 0.0f)
				{
					state.Shockwaves.push_back(w);
				}

				break;
			}
			case FxKind::Sparks:
			{
				FxSparks p;
				p.Id = fx.Id;
				p.World = fx.World;
				p.Screen = fx.Screen;
				p.Age = a;
				p.Lifetime = static_cast<float>(fx.Duration);
				p.Count = fx.Count;
				p.Speed = fx.Speed;
				p.Gravity = fx.Gravity;
				p.Direction = fx.Direction;
				p.Spread = fx.Spread;
				p.Width = fx.Width;
				p.ColorStart = fx.ColorStart;
				p.ColorEnd = fx.ColorEnd;
				p.Strength = s;
				p.Seed = fx.Seed;

				if (p.Count > 0)
				{
					state.Sparks.push_back(p);
				}

				break;
			}
			case FxKind::Impact:
			{
				const float flash = Saturate(fx.Flash * s * std::exp(-7.0f * u) * (1.0f - u));
				state.Flash = Saturate(state.Flash + flash);

				if (flash > flashBest)
				{
					flashBest = flash;
					state.FlashColor = fx.FlashColor;
				}

				state.Chromatic = std::min(0.1f, state.Chromatic + fx.Chromatic * s * (1.0f - u) * (1.0f - u));

				// Under-damped spring back from the punch, windowed to land on zero.
				const double w0 = 2.0 * Pi * fx.FovFrequency;
				constexpr double zeta = 0.35;
				const double wd = w0 * std::sqrt(1.0 - zeta * zeta);
				const double spring = std::exp(-zeta * w0 * age) * (std::cos(wd * age) + zeta * w0 / wd * std::sin(wd * age));
				state.FovDelta += fx.FovPunch * s * static_cast<float>(spring) * Window(u);

				// Damped noise shake.
				const float envelope = s * std::exp(-4.0f * u) * (1.0f - u);
				const double x = age * fx.ShakeFrequency;

				for (int k = 0; k < 3; ++k)
				{
					const std::uint32_t axis = Hash(fx.Seed * 3u + static_cast<std::uint32_t>(k));
					state.ShakeRotation[k] += fx.Shake * envelope * LayeredNoise(x, axis, 2) * (k == 2 ? 0.5f : 1.0f);
					state.ShakePosition[k] += fx.ShakePosition * envelope * LayeredNoise(x, Hash(axis ^ 0xA5A5A5A5u), 2);
				}

				break;
			}
			}
		}

		return state;
	}

	void ApplyCameraFx(const FxState& fx, CameraPose& pose)
	{
		const float toRadians = static_cast<float>(Pi / 180.0);

		if (fx.ShakeRotation != Vec3{ 0.0f, 0.0f, 0.0f })
		{
			const Quat pitch = Animation::FromAxisAngle({ 1.0f, 0.0f, 0.0f }, fx.ShakeRotation[0] * toRadians);
			const Quat yaw = Animation::FromAxisAngle({ 0.0f, 1.0f, 0.0f }, fx.ShakeRotation[1] * toRadians);
			const Quat roll = Animation::FromAxisAngle({ 0.0f, 0.0f, -1.0f }, fx.ShakeRotation[2] * toRadians);
			pose.Rotation =
				Animation::Normalize(Animation::Multiply(pose.Rotation, Animation::Multiply(yaw, Animation::Multiply(pitch, roll))));
		}

		if (fx.ShakePosition != Vec3{ 0.0f, 0.0f, 0.0f })
		{
			pose.Position = Animation::Add(pose.Position, Animation::Rotate(pose.Rotation, fx.ShakePosition));
		}

		pose.Fov = std::clamp(pose.Fov + fx.FovDelta, 1.0f, 170.0f);
	}

	Json ToJson(const FxState& fx)
	{
		Json j = Json::MakeObject();
		Json waves = Json::MakeArray();

		for (const FxShockwave& w : fx.Shockwaves)
		{
			Json o = Json::MakeObject();
			o["id"] = static_cast<std::uint64_t>(w.Id);

			if (w.World)
			{
				o["world"] = ToJson(*w.World);
			}

			if (w.Screen)
			{
				o["screen"] = Vec2Json(*w.Screen);
			}

			o["radius"] = static_cast<double>(w.Radius);
			o["thickness"] = static_cast<double>(w.Thickness);
			o["strength"] = static_cast<double>(w.Strength);
			waves.Push(std::move(o));
		}

		Json sparks = Json::MakeArray();

		for (const FxSparks& p : fx.Sparks)
		{
			Json o = Json::MakeObject();
			o["id"] = static_cast<std::uint64_t>(p.Id);
			o["age"] = static_cast<double>(p.Age);
			o["lifetime"] = static_cast<double>(p.Lifetime);
			o["count"] = static_cast<std::uint64_t>(p.Count);
			o["strength"] = static_cast<double>(p.Strength);
			sparks.Push(std::move(o));
		}

		j["shockwaves"] = std::move(waves);
		j["sparks"] = std::move(sparks);
		j["flash"] = static_cast<double>(fx.Flash);
		j["flashColor"] = ToJson(fx.FlashColor);
		j["chromatic"] = static_cast<double>(fx.Chromatic);
		j["fovDelta"] = static_cast<double>(fx.FovDelta);
		j["shakeRotation"] = ToJson(fx.ShakeRotation);
		j["shakePosition"] = ToJson(fx.ShakePosition);
		j["active"] = fx.Active();
		return j;
	}

} // namespace Swim::Replay
