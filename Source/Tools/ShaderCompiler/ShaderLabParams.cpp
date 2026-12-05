#include "Tools/ShaderCompiler/ShaderLabParams.h"

#include "Tools/ShaderCompiler/ShaderReflectionJson.h"

#include <algorithm>

namespace Swim::ShaderCompiler
{

	namespace
	{

		using Detail::FindField;
		using Detail::ReadString;

		struct Attribute
		{
			std::string Name;
			std::vector<simdjson::dom::element> Arguments;
		};

		std::vector<Attribute> ReadAttributes(simdjson::dom::object field)
		{
			std::vector<Attribute> out;
			const auto attributes = FindField(field, "userAttribs");
			simdjson::dom::array list;

			if (!attributes || attributes->get_array().get(list))
			{
				return out;
			}

			for (simdjson::dom::element element : list)
			{
				simdjson::dom::object attribute;
				simdjson::dom::array arguments;

				if (element.get_object().get(attribute))
				{
					continue;
				}

				Attribute a;
				a.Name = ReadString(attribute, "name");

				if (const auto args = FindField(attribute, "arguments"); args && !args->get_array().get(arguments))
				{
					for (simdjson::dom::element argument : arguments)
					{
						a.Arguments.push_back(argument);
					}
				}

				out.push_back(std::move(a));
			}

			return out;
		}

		double Number(const Attribute& a, std::size_t index, double fallback)
		{
			if (index >= a.Arguments.size())
			{
				return fallback;
			}

			double value = 0.0;

			if (!a.Arguments[index].get_double().get(value))
			{
				return value;
			}

			std::int64_t integer = 0;
			return a.Arguments[index].get_int64().get(integer) ? fallback : static_cast<double>(integer);
		}

		std::string Text(const Attribute& a, std::size_t index)
		{
			std::string_view value;
			return index < a.Arguments.size() && !a.Arguments[index].get_string().get(value) ? std::string(value) : std::string();
		}

		std::vector<std::string> SplitOptions(const std::string& text)
		{
			std::vector<std::string> options;
			std::size_t start = 0;

			while (start <= text.size() && !text.empty())
			{
				const std::size_t end = std::min(text.find('|', start), text.size());
				options.push_back(text.substr(start, end - start));
				start = end + 1;
			}

			return options;
		}

		bool ReadStruct(simdjson::dom::object type, ShaderLabParamLayout& layout)
		{
			const auto fieldsElement = FindField(type, "fields");
			simdjson::dom::array fields;

			if (!fieldsElement || fieldsElement->get_array().get(fields))
			{
				return false;
			}

			if (const auto sizes = FindField(type, "sizes"))
			{
				simdjson::dom::array list;

				if (!sizes->get_array().get(list))
				{
					for (simdjson::dom::element size : list)
					{
						simdjson::dom::object entry;

						if (!size.get_object().get(entry) && ReadString(entry, "kind") == "uniform")
						{
							Detail::ReadU32(entry, "value", layout.Size);
						}
					}
				}
			}

			std::uint32_t slots = 0;

			for (simdjson::dom::element fieldElement : fields)
			{
				simdjson::dom::object field;
				simdjson::dom::object binding;
				simdjson::dom::object fieldType;

				if (fieldElement.get_object().get(field))
				{
					continue;
				}

				const auto bindingElement = FindField(field, "binding");
				const auto typeElement = FindField(field, "type");
				ShaderLabParamReflection p;
				p.Field = ReadString(field, "name");

				if (!bindingElement || bindingElement->get_object().get(binding) || !Detail::ReadU32(binding, "offset", p.Offset) ||
					!typeElement || typeElement->get_object().get(fieldType))
				{
					continue;
				}

				const std::string kind = ReadString(fieldType, "kind");

				if (kind == "scalar")
				{
					p.ScalarType = ReadString(fieldType, "scalarType");
				}
				else if (kind == "vector")
				{
					Detail::ReadU32(fieldType, "elementCount", p.Components);
					simdjson::dom::object element;

					if (const auto e = FindField(fieldType, "elementType"); e && !e->get_object().get(element))
					{
						p.ScalarType = ReadString(element, "scalarType");
					}
				}

				const bool scalar = kind == "scalar";
				const bool floats = kind == "vector" && p.ScalarType == "float32" && p.Components >= 2 && p.Components <= 4;
				const bool integer = scalar && (p.ScalarType == "int32" || p.ScalarType == "uint32" || p.ScalarType == "bool");
				const bool number = scalar && (p.ScalarType == "float32" || p.ScalarType == "int32" || p.ScalarType == "uint32");
				bool annotated = false;

				for (const Attribute& a : ReadAttributes(field))
				{
					if (a.Name == "Alias")
					{
						p.Aliases.push_back(Text(a, 0));
						continue;
					}

					bool fits = false;

					if (a.Name == "Param" && (number || floats))
					{
						p.Kind = floats ? ShaderLabParamKind::Vector : ShaderLabParamKind::Float;
						p.Min = Number(a, 2, 0.0);
						p.Max = Number(a, 3, 1.0);
						p.Default.assign(p.Components, Number(a, 4, p.Min));
						fits = true;
					}
					else if (a.Name == "Color" && kind == "vector" && p.ScalarType == "float32" && p.Components >= 3)
					{
						p.Kind = ShaderLabParamKind::Color;
						p.Max = 16.0;
						p.Default = { Number(a, 2, 1.0), Number(a, 3, 1.0), Number(a, 4, 1.0) };
						p.Default.resize(p.Components, 1.0);
						fits = true;
					}
					else if (a.Name == "Toggle" && integer)
					{
						p.Kind = ShaderLabParamKind::Bool;
						p.Default = { Number(a, 2, 0.0) != 0.0 ? 1.0 : 0.0 };
						fits = true;
					}
					else if (a.Name == "Choice" && integer && p.ScalarType != "bool")
					{
						p.Kind = ShaderLabParamKind::Enum;
						p.Options = SplitOptions(Text(a, 2));
						p.Max = p.Options.empty() ? 0.0 : static_cast<double>(p.Options.size() - 1);
						p.Default = { std::clamp(Number(a, 3, 0.0), 0.0, p.Max) };
						fits = true;
					}
					else if (a.Name == "Image" && scalar && p.ScalarType == "uint32")
					{
						p.Kind = ShaderLabParamKind::Texture;
						p.Slot = slots++;
						p.Default = { static_cast<double>(p.Slot) };
						fits = true;
					}
					else if (a.Name == "Param" || a.Name == "Color" || a.Name == "Toggle" || a.Name == "Choice" || a.Name == "Image")
					{
						layout.Errors.push_back("[" + a.Name + "] does not fit field '" + p.Field + "'");
						continue;
					}
					else
					{
						continue;
					}

					if (fits)
					{
						p.Id = Text(a, 0);
						p.Label = Text(a, 1);
						annotated = true;
					}
				}

				if (!annotated)
				{
					continue;
				}

				if (p.Id.empty())
				{
					p.Id = p.Field;
				}

				if (p.Label.empty())
				{
					p.Label = p.Id;
				}

				if (p.Min > p.Max)
				{
					std::swap(p.Min, p.Max);
				}

				const bool taken = std::any_of(layout.Params.begin(), layout.Params.end(),
					[&](const ShaderLabParamReflection& other)
					{
						return other.Id == p.Id;
					});

				if (taken)
				{
					layout.Errors.push_back("parameter id '" + p.Id + "' is used twice");
					continue;
				}

				layout.Params.push_back(std::move(p));
			}

			return true;
		}

	} // namespace

	ShaderLabParamLayout FindShaderLabParams(std::string_view jsonText, std::string_view buffer)
	{
		ShaderLabParamLayout layout;
		simdjson::dom::parser parser;
		simdjson::padded_string padded(jsonText.data(), jsonText.size());
		simdjson::dom::element document;
		simdjson::dom::object root;
		simdjson::dom::array parameters;

		if (parser.parse(padded).get(document) || document.get_object().get(root))
		{
			return layout;
		}

		const auto parametersElement = FindField(root, "parameters");

		if (!parametersElement || parametersElement->get_array().get(parameters))
		{
			return layout;
		}

		for (simdjson::dom::element parameterElement : parameters)
		{
			simdjson::dom::object parameter;
			simdjson::dom::object type;
			simdjson::dom::object element;

			if (parameterElement.get_object().get(parameter) || ReadString(parameter, "name") != buffer)
			{
				continue;
			}

			const auto typeElement = FindField(parameter, "type");

			if (!typeElement || typeElement->get_object().get(type))
			{
				continue;
			}

			const auto result = FindField(type, "resultType");

			if (result && !result->get_object().get(element) && ReadStruct(element, layout))
			{
				break;
			}
		}

		return layout;
	}

} // namespace Swim::ShaderCompiler
