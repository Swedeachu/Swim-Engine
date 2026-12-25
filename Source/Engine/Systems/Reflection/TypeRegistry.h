#pragma once

#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Entity/BehaviorRegistry.h"
#include "Engine/Systems/Reflection/Value.h"
#include "Engine/Systems/Scene/Scene.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <vector>

// Reflection by explicit registration (docs/Editor.md). A type says its name, version and
// fields once, in ordinary C++; the inspector, scene files, undo and tools all work from
// that and know nothing about the type itself:
//
//   types.Component<Light>("Light", { .Category = "Rendering" })
//       .Field("Intensity", &Light::Intensity, { .Tooltip = "Candela, or lux", .Min = 0 })
//       .Field("Kind", &Light::Kind, { .Choices = { "Directional", "Point", "Spot" } });
//
//   types.Behavior<Spinner>("Spinner").Field("Speed", &Spinner::Speed);
//
// The names are what files hold: keep them when the C++ side is renamed, or raise the version
// and move the old field in Upgrade.
namespace Swim::Commands
{
	class CommandRegistry;
}

namespace Swim::Text
{
	class FontCollection;
}

namespace Swim::UI
{
	struct UiImage;
}

namespace Engine
{

	class SceneBuilder;
	class SceneContent;
	class UiRuntime;
	struct RenderServices;

	// Field types that carry a meaning a plain string or number does not.
	struct AssetPath
	{
		std::string Path; // Under the project's Assets folder ("" for none).

		bool operator==(const AssetPath&) const = default;
	};

	// The ending of every data asset's file. Which type it is of stands in it (docs/DataAssets.md).
	inline constexpr std::string_view DataExtension = ".swimdata";
	inline constexpr std::string_view DataTypeField = "$Type";
	inline constexpr std::string_view DataVersionField = "$Version"; // Left out for 1.

	// A field that names a data asset of the type registered for T (TypeRegistry::Data). What is in it:
	// DataAssets.h.
	template <typename T> struct DataRef
	{
		std::string Path; // Under the project's Assets folder ("" for none).

		bool operator==(const DataRef&) const = default;
	};

	struct EntityRef
	{
		std::uint64_t Id = 0; // SerializedEntityId::Value (0: none).

		bool operator==(const EntityRef&) const = default;
	};

	enum class FieldFlags : std::uint32_t
	{
		None = 0,
		Hidden = 1u << 0,	// Saved, but not shown by the inspector.
		ReadOnly = 1u << 1, // Shown, not editable.
		Radians = 1u << 2,	// Held in radians, shown in degrees.
		Slider = 1u << 3,	// Min and Max are both given: show a slider.
		Color = 1u << 4,	// A vector that is a colour.
		Place = 1u << 5,	// A number that is a place along a spline (SplineCurve::ToDistance): the
							// spline of the nearest entity above that has one.
	};

	constexpr FieldFlags operator|(FieldFlags a, FieldFlags b)
	{
		return static_cast<FieldFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
	}

	constexpr bool HasFlag(FieldFlags flags, FieldFlags flag)
	{
		return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(flag)) != 0;
	}

	struct FieldOptions
	{
		std::string Label; // Empty: the name with spaces put in.
		std::string Tooltip;
		double Min = -std::numeric_limits<double>::infinity();
		double Max = std::numeric_limits<double>::infinity();
		double Step = 0.0; // How much a drag of one pixel changes (0: by the value's size).
		std::vector<std::string> Choices; // Enums: names by numeric value.
		std::string Extensions;			  // Assets: what fits, such as ".swimmat" or ".glb .gltf".
		std::string OnlyWhen;			  // Shown only while another field has one of OnlyValues.
		std::vector<std::string> OnlyValues;
		FieldFlags Flags = FieldFlags::None;
		std::vector<std::string> FormerNames; // What it was called in older files.
	};

	struct TypeDesc;

	struct FieldDesc
	{
		std::string Name;
		ValueKind Kind = ValueKind::None;
		ValueKind Element = ValueKind::None; // Of a list: what its items are.
		FieldOptions Options;
		std::function<Value(const void* object)> Get;
		// Converts and clamps to the range; a value that does not fit is ignored.
		std::function<void(void* object, const Value& value)> Set;
		const TypeDesc* Struct = nullptr; // Objects and lists of them: what is in one.
		std::type_index Target{ typeid(void) }; // DataRef: the C++ type it names (TypeRegistry::GetTarget).
	};

	enum class TypeCategory : std::uint8_t
	{
		Component,
		Behavior,
		SceneSetting, // One per scene: sky, exposure (SceneDocument::Settings).
		Asset,		  // The contents of a small asset file (a material).
		Data,		  // The same in a .swimdata file, which any number of types share.
		Struct,		  // A part of other types: fields can hold one or a list of them.
	};

	struct TypeContext
	{
		Scene& Target;
		SceneContent* Content = nullptr; // Null without a project (tests).
		bool Running = false;			 // Played, not edited.
		std::string ScenePath;			 // For scene builders: the scene's file in the project.
	};

	class Behavior;

	struct TypeOptions
	{
		std::string Label;
		std::string Category;
		std::string Tooltip;
		std::uint32_t Version = 1;
		bool Required = false; // Every entity has one and it cannot be removed (Transform).
		bool Hidden = false;   // Not offered in menus.
		std::string File;	   // Assets: the ending of their files, ".swimmat".
		std::string OnlyWith;  // Scene settings: of use only where some entity has this component...
		std::vector<std::string> Replaces; // ...and components: settings that say nothing once one is there.
		// Brings the fields of an older version up to this one, before they are read.
		std::function<void(std::uint32_t from, ValueObject& fields)> Upgrade;
		bool Motion = false; // Behaviours that only move or show something: the editor can run them alone.
		std::uint32_t Tint = 0; // Data: the colour of its icon, 0xRRGGBB (0: one is chosen).
	};

	struct TypeDesc
	{
		std::string Name;
		TypeCategory Kind = TypeCategory::Component;
		TypeOptions Options;
		std::vector<FieldDesc> Fields; // In the order shown.
		std::string Module;			   // Who registered it ("" is the engine): RemoveModule.
		std::type_index CppType{ typeid(void) }; // Data and structs.

		// Components and behaviours: the entity's instance, or null.
		std::function<void*(Scene&, entt::entity)> Find;
		std::function<void*(Scene&, entt::entity)> Add;
		std::function<void(Scene&, entt::entity)> Remove;
		std::function<Behavior*(Scene&, entt::entity)> FindBehavior; // Behaviours: the same as one.
		// The fields were written: signal observers, resolve assets.
		std::function<void(const TypeContext&, entt::entity)> Changed;
		// A default instance outside of any scene (settings, assets, defaults).
		std::function<std::shared_ptr<void>()> Make;
		// Settings: puts an instance to use.
		std::function<void(const TypeContext&, const void*)> Apply;

		const FieldDesc* FindField(std::string_view name) const;

		std::string GetLabel() const;

		std::string GetFieldLabel(const FieldDesc& field) const;

		// The fields of a freshly made instance (made once, on first use).
		const ValueObject& GetDefaults() const;

		ValueObject Read(const void* object) const;

		// Writes what `fields` has; the rest keeps its values, and unknown names are skipped.
		void Write(void* object, const ValueObject& fields) const;

		// Whether the inspector shows a field given the others (OnlyWhen).
		bool IsShown(const FieldDesc& field, const ValueObject& fields) const;

	  private:

		mutable std::shared_ptr<const ValueObject> defaults;

	};

	// "BaseColor" to "Base Color".
	std::string MakeLabel(std::string_view name);

	// Brings fields that a file has up to the type as it is now: an older version, fields with former
	// names. False: they were as they should be. Fields the type does not know stay.
	bool UpgradeFields(const TypeDesc& type, std::uint32_t version, ValueObject& fields);

	// The same for the fields of a data asset, which say their version themselves.
	bool UpgradeData(const TypeDesc& type, ValueObject& fields);

	// The fields of a new data asset, with its type.
	ValueObject MakeData(const TypeDesc& type);

	// What of `fields` does not fit the type, each line with `where` and the field. `strict`: also what
	// would still load, such as fields that nothing knows.
	void CheckFields(const TypeDesc& type, const ValueObject& fields, const std::string& where, bool strict, std::vector<std::string>& problems);

	class TypeRegistry;

	namespace Reflection
	{

		// Throws std::invalid_argument when it was not registered (TypeRegistry::Struct).
		const TypeDesc* FindStruct(const TypeRegistry* registry, std::type_index type, const std::string& field);

		ValueObject ReadStruct(const TypeDesc& type, const void* object);

		void WriteStruct(const TypeDesc& type, void* object, const ValueObject& fields);

		template <typename T> struct DataRefOf
		{
			using Target = void;
		};

		template <typename T> struct DataRefOf<DataRef<T>>
		{
			using Target = T;
		};

		template <typename T> struct DataRefOf<std::vector<DataRef<T>>>
		{
			using Target = T;
		};

		template <typename T> inline constexpr bool IsDataRef = !std::is_void_v<typename DataRefOf<T>::Target>;

		template <typename T> struct IsVector : std::false_type
		{
		};

		template <typename T> struct IsVector<std::vector<T>> : std::true_type
		{
		};

		template <typename T> constexpr ValueKind KindOf(const FieldOptions& options)
		{
			const bool color = HasFlag(options.Flags, FieldFlags::Color);

			if constexpr (std::is_same_v<T, bool>)
			{
				return ValueKind::Bool;
			}
			else if constexpr (std::is_enum_v<T>)
			{
				return ValueKind::Enum;
			}
			else if constexpr (std::is_integral_v<T>)
			{
				return ValueKind::Int;
			}
			else if constexpr (std::is_floating_point_v<T>)
			{
				return ValueKind::Float;
			}
			else if constexpr (std::is_same_v<T, glm::vec2>)
			{
				return ValueKind::Vec2;
			}
			else if constexpr (std::is_same_v<T, glm::vec3> || std::is_same_v<T, std::array<float, 3>>)
			{
				return color ? ValueKind::Color : ValueKind::Vec3;
			}
			else if constexpr (std::is_same_v<T, glm::vec4> || std::is_same_v<T, std::array<float, 4>>)
			{
				return color ? ValueKind::Color : ValueKind::Vec4;
			}
			else if constexpr (std::is_same_v<T, std::string>)
			{
				return ValueKind::String;
			}
			else if constexpr (std::is_same_v<T, AssetPath>)
			{
				return ValueKind::Asset;
			}
			else if constexpr (std::is_same_v<T, EntityRef>)
			{
				return ValueKind::Entity;
			}
			else if constexpr (IsVector<T>::value)
			{
				return ValueKind::List;
			}
			else if constexpr (IsDataRef<T>)
			{
				return ValueKind::Asset;
			}
			else
			{
				static_assert(std::is_class_v<T>, "This field type has no reflection: use Property, or one of the types above.");
				return ValueKind::Object; // Of a type given to TypeRegistry::Struct.
			}
		}

		template <typename T> constexpr ValueKind ElementKindOf(const FieldOptions& options)
		{
			if constexpr (IsVector<T>::value)
			{
				return KindOf<typename T::value_type>(options);
			}
			else
			{
				return ValueKind::None;
			}
		}

		template <typename T> Value ToValue(const T& value, const FieldOptions& options, const TypeDesc* structure = nullptr)
		{
			const bool color = HasFlag(options.Flags, FieldFlags::Color);

			if constexpr (std::is_same_v<T, bool>)
			{
				return Value::MakeBool(value);
			}
			else if constexpr (std::is_enum_v<T>)
			{
				const auto index = static_cast<std::size_t>(value);
				return Value::MakeEnum(index < options.Choices.size() ? options.Choices[index] : std::string());
			}
			else if constexpr (std::is_integral_v<T>)
			{
				return Value::MakeInt(static_cast<std::int64_t>(value));
			}
			else if constexpr (std::is_floating_point_v<T>)
			{
				return Value::MakeFloat(static_cast<double>(value));
			}
			else if constexpr (std::is_same_v<T, glm::vec2>)
			{
				return Value::MakeVec2(value.x, value.y);
			}
			else if constexpr (std::is_same_v<T, glm::vec3> || std::is_same_v<T, std::array<float, 3>>)
			{
				return color ? Value::MakeColor(value[0], value[1], value[2]) : Value::MakeVec3(value[0], value[1], value[2]);
			}
			else if constexpr (std::is_same_v<T, glm::vec4> || std::is_same_v<T, std::array<float, 4>>)
			{
				return color ? Value::MakeColor(value[0], value[1], value[2], value[3])
							 : Value::MakeVec4(value[0], value[1], value[2], value[3]);
			}
			else if constexpr (std::is_same_v<T, std::string>)
			{
				return Value::MakeString(value);
			}
			else if constexpr (std::is_same_v<T, AssetPath>)
			{
				return Value::MakeAsset(value.Path);
			}
			else if constexpr (std::is_same_v<T, EntityRef>)
			{
				return Value::MakeEntity(value.Id);
			}
			else if constexpr (!IsVector<T>::value && IsDataRef<T>)
			{
				return Value::MakeAsset(value.Path);
			}
			else if constexpr (!IsVector<T>::value)
			{
				return Value::MakeObject(ReadStruct(*structure, &value));
			}
			else
			{
				ValueList items;
				items.reserve(value.size());

				for (const auto& item : value)
				{
					items.push_back(ToValue<typename T::value_type>(item, options, structure));
				}

				return Value::MakeList(std::move(items));
			}
		}

		double ClampToRange(double value, const FieldOptions& options);

		template <typename T> void FromValue(T& target, const Value& value, const FieldOptions& options, const TypeDesc* structure = nullptr)
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				target = value.AsBool(target);
			}
			else if constexpr (std::is_enum_v<T>)
			{
				for (std::size_t i = 0; i < options.Choices.size(); ++i)
				{
					if (options.Choices[i] == value.AsString())
					{
						target = static_cast<T>(i);
					}
				}
			}
			else if constexpr (std::is_integral_v<T>)
			{
				const double low = std::max(options.Min, static_cast<double>(std::numeric_limits<T>::min()));
				const double high = std::min(options.Max, static_cast<double>(std::numeric_limits<T>::max()));
				const std::int64_t number = value.AsInt(static_cast<std::int64_t>(target));

				if (static_cast<double>(number) < low)
				{
					target = static_cast<T>(low);
				}
				else
				{
					// The largest 64-bit numbers round up as doubles, so the top is not compared against itself.
					target = static_cast<double>(number) > high ? static_cast<T>(high) : static_cast<T>(number);
				}
			}
			else if constexpr (std::is_floating_point_v<T>)
			{
				target = static_cast<T>(ClampToRange(value.AsNumber(static_cast<double>(target)), options));
			}
			else if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> || std::is_same_v<T, glm::vec4> ||
				std::is_same_v<T, std::array<float, 3>> || std::is_same_v<T, std::array<float, 4>>)
			{
				constexpr int count = static_cast<int>(sizeof(T) / sizeof(float));
				std::array<float, 4> parts{ 0, 0, 0, 0 };

				for (int i = 0; i < count; ++i)
				{
					parts[static_cast<std::size_t>(i)] = target[i];
				}

				parts = value.AsVector(parts);

				for (int i = 0; i < count; ++i)
				{
					target[i] = static_cast<float>(ClampToRange(parts[static_cast<std::size_t>(i)], options));
				}
			}
			else if constexpr (std::is_same_v<T, std::string>)
			{
				if (value.GetKind() == ValueKind::String || value.GetKind() == ValueKind::Enum || value.GetKind() == ValueKind::Asset)
				{
					target = value.AsString();
				}
			}
			else if constexpr (std::is_same_v<T, AssetPath>)
			{
				if (value.GetKind() == ValueKind::String || value.GetKind() == ValueKind::Asset)
				{
					target.Path = value.AsString();
				}
			}
			else if constexpr (std::is_same_v<T, EntityRef>)
			{
				target.Id = value.AsEntity();
			}
			else if constexpr (!IsVector<T>::value && IsDataRef<T>)
			{
				if (value.GetKind() == ValueKind::String || value.GetKind() == ValueKind::Asset)
				{
					target.Path = value.AsString();
				}
			}
			else if constexpr (!IsVector<T>::value)
			{
				if (value.GetKind() == ValueKind::Object)
				{
					WriteStruct(*structure, &target, value.GetFields());
				}
			}
			else if (value.GetKind() == ValueKind::List)
			{
				target.clear();

				for (const Value& item : value.GetList())
				{
					typename T::value_type element{};
					FromValue(element, item, options, structure);
					target.push_back(std::move(element));
				}
			}
		}

	} // namespace Reflection

	template <typename T> class TypeBuilder
	{

	  public:

		explicit TypeBuilder(TypeDesc& desc, const TypeRegistry* registry = nullptr) : desc(desc), registry(registry) {}

		// A public member, or anything callable that returns a reference into the object.
		template <typename Accessor> TypeBuilder& Field(std::string name, Accessor accessor, FieldOptions options = {})
		{
			using Member = std::remove_cvref_t<std::invoke_result_t<Accessor, T&>>;
			FieldDesc field;
			field.Name = std::move(name);
			field.Kind = Reflection::KindOf<Member>(options);
			field.Element = Reflection::ElementKindOf<Member>(options);
			field.Options = std::move(options);
			Describe<Member>(field);
			field.Get = [accessor, options = field.Options, structure = field.Struct](const void* object)
			{
				// Accessors are written once, for a mutable object; reading changes nothing.
				return Reflection::ToValue<Member>(std::invoke(accessor, *static_cast<T*>(const_cast<void*>(object))), options, structure);
			};
			field.Set = [accessor, options = field.Options, structure = field.Struct](void* object, const Value& value)
			{
				Reflection::FromValue<Member>(std::invoke(accessor, *static_cast<T*>(object)), value, options, structure);
			};
			desc.Fields.push_back(std::move(field));
			return *this;
		}

		// Behind a getter and a setter.
		template <typename Getter, typename Setter> TypeBuilder& Property(std::string name, Getter getter, Setter setter, FieldOptions options = {})
		{
			using Member = std::remove_cvref_t<std::invoke_result_t<Getter, const T&>>;
			FieldDesc field;
			field.Name = std::move(name);
			field.Kind = Reflection::KindOf<Member>(options);
			field.Element = Reflection::ElementKindOf<Member>(options);
			field.Options = std::move(options);
			Describe<Member>(field);
			field.Get = [getter, options = field.Options, structure = field.Struct](const void* object)
			{
				return Reflection::ToValue<Member>(std::invoke(getter, *static_cast<const T*>(object)), options, structure);
			};
			field.Set = [getter, setter, options = field.Options, structure = field.Struct](void* object, const Value& value)
			{
				T& typed = *static_cast<T*>(object);
				Member member = std::invoke(getter, std::as_const(typed));
				Reflection::FromValue<Member>(member, value, options, structure);
				std::invoke(setter, typed, member);
			};
			desc.Fields.push_back(std::move(field));
			return *this;
		}

		// Runs after the fields were written to an entity's component.
		TypeBuilder& OnChanged(std::function<void(const TypeContext&, entt::entity)> hook)
		{
			desc.Changed = std::move(hook);
			return *this;
		}

		TypeBuilder& OnRemove(std::function<void(Scene&, entt::entity)> hook)
		{
			desc.Remove = std::move(hook);
			return *this;
		}

		// Scene settings: puts them to use.
		TypeBuilder& OnApply(std::function<void(const TypeContext&, const T&)> hook)
		{
			desc.Apply = [hook = std::move(hook)](const TypeContext& context, const void* object)
			{
				hook(context, *static_cast<const T*>(object));
			};
			return *this;
		}

	  private:

		// What a struct or a reference to a data asset is of.
		template <typename Member> void Describe(FieldDesc& field) const
		{
			if constexpr (Reflection::IsDataRef<Member>)
			{
				field.Options.Extensions = DataExtension;
				field.Target = typeid(typename Reflection::DataRefOf<Member>::Target);
			}
			else if constexpr (Reflection::IsVector<Member>::value)
			{
				if (field.Element == ValueKind::Object)
				{
					field.Struct = Reflection::FindStruct(registry, typeid(typename Member::value_type), desc.Name + "." + field.Name);
				}
			}
			else if (field.Kind == ValueKind::Object)
			{
				field.Struct = Reflection::FindStruct(registry, typeid(Member), desc.Name + "." + field.Name);
			}
		}

		TypeDesc& desc;
		const TypeRegistry* registry;

	};

	class TypeRegistry
	{

	  public:

		TypeRegistry() = default;

		TypeRegistry(const TypeRegistry&) = delete;

		TypeRegistry& operator=(const TypeRegistry&) = delete;

		// Each throws std::invalid_argument for an empty or taken name.
		template <typename T> TypeBuilder<T> Component(std::string name, TypeOptions options = {});

		// Also makes the behaviour known by name to `behaviors` (scenes attach it through that).
		template <typename T> TypeBuilder<T> Behavior(std::string name, TypeOptions options = {});

		template <typename T> TypeBuilder<T> Setting(std::string name, TypeOptions options = {});

		// A kind of small text file with an ending of its own (TypeOptions::File).
		template <typename T> TypeBuilder<T> Asset(std::string name, TypeOptions options = {});

		// A data asset: numbers, texts, colours and references in a .swimdata file, which people make and
		// change in the editor and code reads as a T (docs/DataAssets.md). `Category` is where the menus
		// have it: "Race/Garage".
		template <typename T> TypeBuilder<T> Data(std::string name, TypeOptions options = {});

		// A part of other types. Before the types that have fields of it.
		template <typename T> TypeBuilder<T> Struct(std::string name, TypeOptions options = {});

		const TypeDesc* Find(std::string_view name) const;

		// The type of the small text asset a path names, by its ending. Null for all other files.
		const TypeDesc* FindAsset(std::string_view path) const;

		// The same, and for a data asset the type its fields say it is of (null: no code here has it).
		const TypeDesc* FindAsset(std::string_view path, const ValueObject& fields) const;

		const TypeDesc* Find(std::type_index type, TypeCategory kind) const;

		// The data asset's type that a DataRef field names; null for other fields.
		const TypeDesc* GetTarget(const FieldDesc& field) const;

		// Code that works on a scene as a whole (SceneBuilder.h). One is made for each scene that
		// is entered; `running` is true for one that is played.
		using BuilderFactory = std::function<std::unique_ptr<SceneBuilder>(const TypeContext& context, bool running)>;

		void Builder(BuilderFactory factory) { builders.push_back({ module, std::move(factory) }); }

		std::vector<std::unique_ptr<SceneBuilder>> MakeBuilders(const TypeContext& context, bool running) const;

		// A scene that is code (a menu, a match): the scene setting "Game Scene" starts it by this
		// name, and so do the commands "scene" and "load". `cover`: the game's own loading screen
		// for it (LoadingScreen::AddCoveredScene).
		struct GameScene
		{
			std::string Name;
			std::string Module;
			std::function<std::shared_ptr<Scene>(const std::string& name)> Make;
			std::function<void(UiRuntime& ui, const std::string& scene, float shown)> Cover;
		};

		template <typename T> void SceneClass(std::string name, decltype(GameScene::Cover) cover = {})
		{
			gameScenes.push_back({ std::move(name), module,
				[](const std::string& instance)
				{
					return std::static_pointer_cast<Scene>(std::make_shared<T>(instance));
				},
				std::move(cover) });
		}

		// One of the two, for Commands and AtEnd.
		struct GameHook
		{
			std::string Module;
			std::function<void(Swim::Commands::CommandRegistry&)> Register;
			std::function<void(bool forGood)> End;
		};

		// Console commands and variables of the game (GameCode.h takes them out again).

		void Commands(std::function<void(Swim::Commands::CommandRegistry&)> hook) { hooks.push_back({ module, std::move(hook), {} }); }

		// The game is over (Play was stopped): its scenes are gone and what it still has running,
		// such as music, stops. `forGood`: the program ends or this code is replaced, and nothing
		// of it may run any more, threads neither.
		void AtEnd(std::function<void(bool forGood)> hook) { hooks.push_back({ module, {}, std::move(hook) }); }

		// A font of the game, for interfaces made in the editor (UiLabel::Font).
		struct GameFont
		{
			std::string Name;
			std::string Module;
			std::function<std::shared_ptr<const Swim::Text::FontCollection>(const UiRuntime& ui)> Make;
		};

		void Font(std::string name, decltype(GameFont::Make) make)
		{
			fonts.push_back({ std::move(name), module, std::move(make) });
			++revision;
		}

		const GameFont* FindFont(std::string_view name) const;

		// A picture the game's code paints (UiPicture::Made). `Make` is asked each frame until it says
		// true: it may still be painted on a helper thread. The game registers the texture itself.
		struct GamePicture
		{
			std::string Name;
			std::string Module;
			std::function<bool(const RenderServices& render, Swim::UI::UiImage& image)> Make;
		};

		void Picture(std::string name, decltype(GamePicture::Make) make)
		{
			pictures.push_back({ std::move(name), module, std::move(make) });
			++revision;
		}

		const GamePicture* FindPicture(std::string_view name) const;

		const std::vector<GameFont>& GetFonts() const { return fonts; }

		const std::vector<GamePicture>& GetPictures() const { return pictures; }

		const std::vector<GameScene>& GetGameScenes() const { return gameScenes; }

		const std::vector<GameHook>& GetHooks() const { return hooks; }

		// In registration order.
		const std::vector<std::unique_ptr<TypeDesc>>& GetTypes() const { return types; }

		// What is registered from here on belongs to this module (a game's code), so that it
		// can be taken out before the module is unloaded.
		void SetModule(std::string name) { module = std::move(name); }

		void RemoveModule(std::string_view name);

		// Changes whenever a type comes or goes.
		std::uint64_t GetRevision() const { return revision; }

		// Tells a scene system's registry about every behaviour it does not know yet.
		void PublishBehaviors(BehaviorRegistry& behaviors) const;

	  private:

		TypeDesc& Add(std::string name, TypeCategory kind, TypeOptions options);

		struct Published
		{
			std::string Name;
			std::function<void(BehaviorRegistry&)> Publish;
		};

		struct NamedBuilder
		{
			std::string Module;
			BuilderFactory Make;
		};

		std::vector<std::unique_ptr<TypeDesc>> types;
		std::vector<Published> behaviorTypes;
		std::vector<NamedBuilder> builders;
		std::vector<GameScene> gameScenes;
		std::vector<GameHook> hooks;
		std::vector<GameFont> fonts;
		std::vector<GamePicture> pictures;
		std::string module;
		std::uint64_t revision = 0;

	};

	template <typename T> TypeBuilder<T> TypeRegistry::Component(std::string name, TypeOptions options)
	{
		static_assert(!std::is_empty_v<T>, "A component needs a field: entities hold nothing for an empty type. Use a tag instead.");
		TypeDesc& desc = Add(std::move(name), TypeCategory::Component, std::move(options));
		desc.Find = [](Scene& scene, entt::entity entity) -> void*
		{
			return scene.GetRegistry().try_get<T>(entity);
		};
		desc.Add = [](Scene& scene, entt::entity entity) -> void*
		{
			return &scene.GetRegistry().get_or_emplace<T>(entity);
		};
		desc.Remove = [](Scene& scene, entt::entity entity)
		{
			scene.RemoveComponent<T>(entity);
		};
		desc.Changed = [](const TypeContext& context, entt::entity entity)
		{
			context.Target.GetRegistry().patch<T>(entity);
		};
		desc.Make = []() -> std::shared_ptr<void>
		{
			return std::make_shared<T>();
		};
		return TypeBuilder<T>(desc, this);
	}

	template <typename T> TypeBuilder<T> TypeRegistry::Behavior(std::string name, TypeOptions options)
	{
		const std::string key = name;
		TypeDesc& desc = Add(std::move(name), TypeCategory::Behavior, std::move(options));
		desc.Find = [](Scene& scene, entt::entity entity) -> void*
		{
			return scene.GetBehavior<T>(entity);
		};
		desc.FindBehavior = [](Scene& scene, entt::entity entity) -> Engine::Behavior*
		{
			return scene.GetBehavior<T>(entity);
		};
		desc.Add = [](Scene& scene, entt::entity entity) -> void*
		{
			T* existing = scene.GetBehavior<T>(entity);
			return existing ? existing : scene.EmplaceBehavior<T>(entity);
		};
		desc.Remove = [](Scene& scene, entt::entity entity)
		{
			scene.RemoveBehavior<T>(entity);
		};
		desc.Changed = [](const TypeContext&, entt::entity) {};
		desc.Make = []() -> std::shared_ptr<void>
		{
			// Behaviours exist only on an entity: the defaults come from one in a scene of its own.
			struct Holder
			{
				Scene Home{ "Defaults" };
				std::unique_ptr<T> Instance;
			};

			auto holder = std::make_shared<Holder>();
			holder->Instance = std::make_unique<T>(&holder->Home, holder->Home.CreateEntity());
			T* instance = holder->Instance.get();
			return std::shared_ptr<void>(std::move(holder), instance);
		};
		behaviorTypes.push_back({ key,
			[key](BehaviorRegistry& behaviors)
			{
				behaviors.Register<T>(key);
			} });
		return TypeBuilder<T>(desc, this);
	}

	template <typename T> TypeBuilder<T> TypeRegistry::Setting(std::string name, TypeOptions options)
	{
		TypeDesc& desc = Add(std::move(name), TypeCategory::SceneSetting, std::move(options));
		desc.Make = []() -> std::shared_ptr<void>
		{
			return std::make_shared<T>();
		};
		return TypeBuilder<T>(desc, this);
	}

	template <typename T> TypeBuilder<T> TypeRegistry::Asset(std::string name, TypeOptions options)
	{
		TypeDesc& desc = Add(std::move(name), TypeCategory::Asset, std::move(options));
		desc.Make = []() -> std::shared_ptr<void>
		{
			return std::make_shared<T>();
		};
		return TypeBuilder<T>(desc, this);
	}

	template <typename T> TypeBuilder<T> TypeRegistry::Data(std::string name, TypeOptions options)
	{
		TypeDesc& desc = Add(std::move(name), TypeCategory::Data, std::move(options));
		desc.CppType = typeid(T);
		desc.Make = []() -> std::shared_ptr<void>
		{
			return std::make_shared<T>();
		};
		return TypeBuilder<T>(desc, this);
	}

	template <typename T> TypeBuilder<T> TypeRegistry::Struct(std::string name, TypeOptions options)
	{
		TypeDesc& desc = Add(std::move(name), TypeCategory::Struct, std::move(options));
		desc.CppType = typeid(T);
		desc.Make = []() -> std::shared_ptr<void>
		{
			return std::make_shared<T>();
		};
		return TypeBuilder<T>(desc, this);
	}

} // namespace Engine
