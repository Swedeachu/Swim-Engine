#include "Racing/CarFiles.h"
#include "Racing/RaceFiles.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"

namespace TakedownRush
{

	using Engine::FieldFlags;

	void RegisterCarTypes(Engine::TypeRegistry& types)
	{
		const auto stat = [](const char* tip)
		{
			return Engine::FieldOptions{ .Tooltip = tip, .Min = 0.0, .Max = 10.0, .Flags = FieldFlags::Slider };
		};
		types.Data<CarAsset>("Car", { .Category = "Race", .Tooltip = "A car of the garage. The number its file begins with is its place there.", .Tint = 0xf2a65f })
			.Field("Name", &CarAsset::Name)
			.Field("Tagline", &CarAsset::Tagline, { .Tooltip = "What the garage says about it." })
			.Field("Body", &CarAsset::Style, { .Tooltip = "Its shape and size.", .Choices = { "Hatch", "Coupe", "Muscle", "Super", "Hot Rod", "Monster", "Pickup", "Rally", "Grand Tourer", "Interceptor" } })
			.Field("Speed", [](CarAsset& c) -> float& { return c.Stats.Speed; }, stat("Top speed."))
			.Field("Acceleration", [](CarAsset& c) -> float& { return c.Stats.Acceleration; }, stat("How fast it gets there."))
			.Field("Handling", [](CarAsset& c) -> float& { return c.Stats.Handling; }, stat("Grip and turn rate."))
			.Field("Strength", [](CarAsset& c) -> float& { return c.Stats.Strength; }, stat("Mass and takedown power."))
			.Field("Boost", [](CarAsset& c) -> float& { return c.Stats.Boost; }, stat("Boost speed, and how fast the bar fills."))
			.Field("EnginePitch", &CarAsset::EnginePitch, { .Tooltip = "Of the engine's sound: 1 is as recorded.", .Min = 0.3, .Max = 3.0 })
			.Field("Paint", &CarAsset::Paint, { .Tooltip = "The one it comes in." })
			.Field("Tuning", &CarAsset::Tuning, { .Tooltip = "What its stats mean on the road." });
		types.Data<PaintAsset>("Paint", { .Category = "Race", .Tooltip = "A paint of the garage. The number its file begins with is its place there.", .Tint = 0xe07fa8 })
			.Field("Name", &PaintAsset::Name)
			.Field("Color", &PaintAsset::Color, { .Flags = FieldFlags::Color })
			.Field("Finish", &PaintAsset::Finish, { .Choices = { "Gloss", "Metallic", "Pearl", "Candy", "Satin", "Matte", "Chrome", "Colour Shift" } })
			.Field("Rims", &PaintAsset::Rims, { .Tooltip = "The wheels that go with it.", .Choices = { "Silver", "Gunmetal", "Black", "Gold", "Bronze", "Body Colour", "Accent Colour" } });
		types.Data<CarHandling>("Car Handling", { .Category = "Race", .Tooltip = "What the five stats of a car mean on the road.", .Tint = 0x5fb3f2 })
			.Field("TopSpeed", &CarHandling::TopSpeed, { .Tooltip = "Metres a second, of a car with Speed 0.", .Min = 1.0 })
			.Field("TopSpeedPerPoint", &CarHandling::TopSpeedPerPoint)
			.Field("BoostSpeed", &CarHandling::BoostSpeed, { .Tooltip = "On top of the top speed, with Boost 0." })
			.Field("BoostSpeedPerPoint", &CarHandling::BoostSpeedPerPoint)
			.Field("Acceleration", &CarHandling::Acceleration, { .Tooltip = "Metres a second, each second.", .Min = 0.1 })
			.Field("AccelerationPerPoint", &CarHandling::AccelerationPerPoint)
			.Field("BoostAcceleration", &CarHandling::BoostAcceleration, { .Tooltip = "On top of it while boosting." })
			.Field("BoostAccelerationPerPoint", &CarHandling::BoostAccelerationPerPoint)
			.Field("Grip", &CarHandling::Grip, { .Tooltip = "How fast sideways sliding dies away.", .Min = 0.1 })
			.Field("GripPerPoint", &CarHandling::GripPerPoint)
			.Field("TurnRate", &CarHandling::TurnRate, { .Tooltip = "Radians a second at full lock.", .Min = 0.1 })
			.Field("TurnRatePerPoint", &CarHandling::TurnRatePerPoint)
			.Field("MassPerArea", &CarHandling::MassPerArea, { .Tooltip = "Kilograms for each square metre of the body's half size.", .Min = 1.0, .Step = 1.0 })
			.Field("MassShare", &CarHandling::MassShare, { .Tooltip = "How much of that a car with Strength 0 has.", .Min = 0.05 })
			.Field("MassSharePerPoint", &CarHandling::MassSharePerPoint)
			.Field("TakedownPower", &CarHandling::TakedownPower, { .Tooltip = "Multiplies what its hits do to others." })
			.Field("TakedownPowerPerPoint", &CarHandling::TakedownPowerPerPoint)
			.Field("BoostFill", &CarHandling::BoostFill, { .Tooltip = "Multiplies the boost it earns." })
			.Field("BoostFillPerPoint", &CarHandling::BoostFillPerPoint)
			.Field("BoostDrain", &CarHandling::BoostDrain, { .Tooltip = "Of the bar, each second of boosting.", .Step = 0.001 })
			.Field("BoostDrainPerPoint", &CarHandling::BoostDrainPerPoint, { .Tooltip = "Each point of Boost takes this off.", .Step = 0.0002 });
	}

} // namespace TakedownRush
