#include "Engine/Systems/Reflection/TypeRegistry.h"

#include "Engine/Systems/SceneFile/SceneBuilder.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>

namespace Engine
{

	double Reflection::ClampToRange(double value, const FieldOptions& options)
	{
		if (std::isnan(value))
		{
			return std::isfinite(options.Min) ? options.Min : 0.0;
		}

		return std::min(std::max(value, options.Min), options.Max);
	}

	std::string MakeLabel(std::string_view name)
	{
		std::string label;

		for (std::size_t i = 0; i < name.size(); ++i)
		{
			const bool upper = std::isupper(static_cast<unsigned char>(name[i])) != 0;
			const bool afterLower = i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) != 0;
			const bool endsAcronym = i > 0 && i + 1 < name.size() && std::isupper(static_cast<unsigned char>(name[i - 1])) != 0 &&
				std::islower(static_cast<unsigned char>(name[i + 1])) != 0;

			if (upper && (afterLower || endsAcronym))
			{
				label += ' ';
			}

			label += name[i];
		}

		return label;
	}

	const FieldDesc* TypeDesc::FindField(std::string_view name) const
	{
		for (const FieldDesc& field : Fields)
		{
			if (field.Name == name)
			{
				return &field;
			}
		}

		return nullptr;
	}

	std::string TypeDesc::GetLabel() const
	{
		return Options.Label.empty() ? MakeLabel(Name) : Options.Label;
	}

	std::string TypeDesc::GetFieldLabel(const FieldDesc& field) const
	{
		return field.Options.Label.empty() ? MakeLabel(field.Name) : field.Options.Label;
	}

	const ValueObject& TypeDesc::GetDefaults() const
	{
		if (!defaults)
		{
			defaults = std::make_shared<const ValueObject>(Read(Make().get()));
		}

		return *defaults;
	}

	ValueObject TypeDesc::Read(const void* object) const
	{
		ValueObject fields;

		for (const FieldDesc& field : Fields)
		{
			SetField(fields, field.Name, field.Get(object));
		}

		return fields;
	}

	void TypeDesc::Write(void* object, const ValueObject& fields) const
	{
		for (const FieldDesc& field : Fields)
		{
			const Value* value = Engine::FindField(fields, field.Name);

			for (std::size_t i = 0; !value && i < field.Options.FormerNames.size(); ++i)
			{
				value = Engine::FindField(fields, field.Options.FormerNames[i]);
			}

			if (value)
			{
				field.Set(object, *value);
			}
		}
	}

	bool TypeDesc::IsShown(const FieldDesc& field, const ValueObject& fields) const
	{
		if (HasFlag(field.Options.Flags, FieldFlags::Hidden))
		{
			return false;
		}

		if (field.Options.OnlyWhen.empty())
		{
			return true;
		}

		const Value* other = Engine::FindField(fields, field.Options.OnlyWhen);

		if (!other)
		{
			other = Engine::FindField(GetDefaults(), field.Options.OnlyWhen);
		}

		if (!other)
		{
			return true;
		}

		const std::string text = other->GetKind() == ValueKind::Bool ? (other->AsBool() ? "true" : "false") : other->AsString();
		return std::find(field.Options.OnlyValues.begin(), field.Options.OnlyValues.end(), text) != field.Options.OnlyValues.end();
	}

	TypeDesc& TypeRegistry::Add(std::string name, TypeCategory kind, TypeOptions options)
	{
		if (name.empty())
		{
			throw std::invalid_argument("TypeRegistry: a type needs a name.");
		}

		if (Find(name))
		{
			throw std::invalid_argument("TypeRegistry: '" + name + "' is already registered.");
		}

		auto desc = std::make_unique<TypeDesc>();
		desc->Name = std::move(name);
		desc->Kind = kind;
		desc->Options = std::move(options);
		desc->Module = module;
		types.push_back(std::move(desc));
		++revision;
		return *types.back();
	}

	// --- Fields as files have them ----------------------------------------------------

	namespace
	{

		bool UpgradeStructs(const FieldDesc& field, Value& value)
		{
			if (!field.Struct)
			{
				return false;
			}

			if (value.GetKind() == ValueKind::Object)
			{
				ValueObject inner = value.GetFields();
				const bool changed = UpgradeFields(*field.Struct, field.Struct->Options.Version, inner);

				if (changed)
				{
					value = Value::MakeObject(std::move(inner));
				}

				return changed;
			}

			ValueList items = value.GetList();
			bool changed = false;

			for (Value& item : items)
			{
				changed = (item.GetKind() == ValueKind::Object && UpgradeStructs(field, item)) || changed;
			}

			if (changed)
			{
				value = Value::MakeList(std::move(items));
			}

			return changed;
		}

		// Whether reading makes sense of it, or, `strict`, it is what is written.
		bool Fits(ValueKind wanted, ValueKind given, bool strict)
		{
			const auto isNumber = [](ValueKind kind) { return kind == ValueKind::Bool || kind == ValueKind::Int || kind == ValueKind::Float; };
			const auto isVector = [](ValueKind kind) { return kind >= ValueKind::Vec2 && kind <= ValueKind::Color; };
			const auto isText = [](ValueKind kind) { return kind == ValueKind::String || kind == ValueKind::Enum || kind == ValueKind::Asset; };
			return wanted == given || (!strict && ((isNumber(wanted) && isNumber(given)) || (isVector(wanted) && isVector(given)) || (isText(wanted) && isText(given))));
		}

		void CheckValue(const FieldDesc& field, ValueKind kind, const Value& value, const std::string& where, const std::string& name, bool strict, std::vector<std::string>& problems)
		{
			if (!Fits(kind, value.GetKind(), strict))
			{
				problems.push_back(where + ": " + name + " wants " + std::string(ToString(kind)) + ", the file has " + std::string(ToString(value.GetKind())));
			}
			else if (kind == ValueKind::List)
			{
				for (std::size_t i = 0; i < value.GetList().size(); ++i)
				{
					CheckValue(field, field.Element, value.GetList()[i], where, name + "[" + std::to_string(i + 1) + "]", strict, problems);
				}
			}
			else if (kind == ValueKind::Object && field.Struct)
			{
				CheckFields(*field.Struct, value.GetFields(), where + ": " + name, strict, problems);
			}
			else if (kind == ValueKind::Enum && !field.Options.Choices.empty() &&
				std::find(field.Options.Choices.begin(), field.Options.Choices.end(), value.AsString()) == field.Options.Choices.end())
			{
				problems.push_back(where + ": " + name + " cannot be " + value.AsString());
			}
		}

	} // namespace

	bool UpgradeFields(const TypeDesc& type, std::uint32_t version, ValueObject& fields)
	{
		bool changed = version < type.Options.Version;

		if (changed && type.Options.Upgrade)
		{
			type.Options.Upgrade(version, fields);
		}

		for (const FieldDesc& field : type.Fields)
		{
			for (std::size_t i = 0; i < field.Options.FormerNames.size() && !Engine::FindField(fields, field.Name); ++i)
			{
				changed = RenameField(fields, field.Options.FormerNames[i], field.Name) || changed;
			}

			if (field.Struct)
			{
				if (const Value* found = Engine::FindField(fields, field.Name))
				{
					Value value = *found;

					if (UpgradeStructs(field, value))
					{
						SetField(fields, field.Name, std::move(value));
						changed = true;
					}
				}
			}
		}

		return changed;
	}

	bool UpgradeData(const TypeDesc& type, ValueObject& fields)
	{
		const Value* found = Engine::FindField(fields, DataVersionField);
		const auto version = static_cast<std::uint32_t>(found ? std::max<std::int64_t>(found->AsInt(1), 1) : 1);
		const bool changed = UpgradeFields(type, version, fields);

		if (version < type.Options.Version)
		{
			SetField(fields, DataVersionField, Value::MakeInt(type.Options.Version));
		}

		return changed;
	}

	ValueObject MakeData(const TypeDesc& type)
	{
		ValueObject fields = type.GetDefaults();
		SetField(fields, DataTypeField, Value::MakeString(type.Name));

		if (type.Options.Version > 1)
		{
			SetField(fields, DataVersionField, Value::MakeInt(type.Options.Version));
		}

		return fields;
	}

	void CheckFields(const TypeDesc& type, const ValueObject& fields, const std::string& where, bool strict, std::vector<std::string>& problems)
	{
		for (const ValueField& given : fields)
		{
			if (given.Name.starts_with('$'))
			{
				continue;
			}

			if (const FieldDesc* field = type.FindField(given.Name))
			{
				CheckValue(*field, field->Kind, given.Item, where, type.Name + "." + given.Name, strict, problems);
			}
			else if (strict)
			{
				problems.push_back(where + ": " + type.Name + " has no " + given.Name);
			}
		}
	}

	const TypeDesc* Reflection::FindStruct(const TypeRegistry* registry, std::type_index type, const std::string& field)
	{
		const TypeDesc* found = registry ? registry->Find(type, TypeCategory::Struct) : nullptr;

		if (!found)
		{
			throw std::invalid_argument("TypeRegistry: " + field + " holds a " + type.name() + ", which was not registered before with Struct.");
		}

		return found;
	}

	ValueObject Reflection::ReadStruct(const TypeDesc& type, const void* object) { return type.Read(object); }

	void Reflection::WriteStruct(const TypeDesc& type, void* object, const ValueObject& fields) { type.Write(object, fields); }

	const TypeDesc* TypeRegistry::Find(std::type_index wanted, TypeCategory kind) const
	{
		const auto found = std::find_if(types.begin(), types.end(), [&](const auto& type) { return type->Kind == kind && type->CppType == wanted; });
		return found == types.end() ? nullptr : found->get();
	}

	const TypeDesc* TypeRegistry::GetTarget(const FieldDesc& field) const
	{
		return field.Target == typeid(void) ? nullptr : Find(field.Target, TypeCategory::Data);
	}

	const TypeDesc* TypeRegistry::FindAsset(std::string_view path, const ValueObject& fields) const
	{
		if (!path.ends_with(DataExtension))
		{
			return FindAsset(path);
		}

		const Value* name = Engine::FindField(fields, DataTypeField);
		const TypeDesc* type = name ? Find(name->AsString()) : nullptr;
		return type && type->Kind == TypeCategory::Data ? type : nullptr;
	}

	const TypeDesc* TypeRegistry::Find(std::string_view name) const
	{
		for (const auto& type : types)
		{
			if (type->Name == name)
			{
				return type.get();
			}
		}

		return nullptr;
	}

	const TypeDesc* TypeRegistry::FindAsset(std::string_view path) const
	{
		for (const auto& type : types)
		{
			if (type->Kind == TypeCategory::Asset && !type->Options.File.empty() && path.ends_with(type->Options.File))
			{
				return type.get();
			}
		}

		return nullptr;
	}

	std::vector<std::unique_ptr<SceneBuilder>> TypeRegistry::MakeBuilders(const TypeContext& context, bool running) const
	{
		std::vector<std::unique_ptr<SceneBuilder>> made;

		for (const NamedBuilder& builder : builders)
		{
			if (auto one = builder.Make(context, running))
			{
				made.push_back(std::move(one));
			}
		}

		return made;
	}

	const TypeRegistry::GameFont* TypeRegistry::FindFont(std::string_view name) const
	{
		const auto found = std::find_if(fonts.begin(), fonts.end(), [name](const GameFont& font) { return font.Name == name; });
		return found == fonts.end() ? nullptr : &*found;
	}

	const TypeRegistry::GamePicture* TypeRegistry::FindPicture(std::string_view name) const
	{
		const auto found = std::find_if(pictures.begin(), pictures.end(), [name](const GamePicture& picture) { return picture.Name == name; });
		return found == pictures.end() ? nullptr : &*found;
	}

	void TypeRegistry::RemoveModule(std::string_view name)
	{
		std::erase_if(fonts, [&](const GameFont& font) { return font.Module == name; });
		std::erase_if(pictures, [&](const GamePicture& picture) { return picture.Module == name; });
		std::erase_if(builders,
			[&](const NamedBuilder& builder)
			{
				return builder.Module == name;
			});
		std::erase_if(gameScenes,
			[&](const GameScene& scene)
			{
				return scene.Module == name;
			});
		std::erase_if(hooks,
			[&](const GameHook& hook)
			{
				return hook.Module == name;
			});
		std::erase_if(behaviorTypes,
			[&](const Published& entry)
			{
				const TypeDesc* type = Find(entry.Name);
				return type && type->Module == name;
			});
		std::erase_if(types,
			[&](const std::unique_ptr<TypeDesc>& type)
			{
				return type->Module == name;
			});
		++revision;
	}

	void TypeRegistry::PublishBehaviors(BehaviorRegistry& behaviors) const
	{
		for (const Published& entry : behaviorTypes)
		{
			if (!behaviors.Contains(entry.Name))
			{
				entry.Publish(behaviors);
			}
		}
	}

} // namespace Engine
