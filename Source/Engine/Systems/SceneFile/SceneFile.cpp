#include "Engine/Systems/SceneFile/SceneFile.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace Engine
{

	namespace
	{

		static_assert(std::endian::native == std::endian::little, "Scene files are little endian.");

		using Swim::Tooling::Json;

		constexpr char Magic[8] = { 'S', 'W', 'I', 'M', 'S', 'C', 'N', '\0' };
		constexpr char FieldsMagic[8] = { 'S', 'W', 'I', 'M', 'F', 'L', 'D', '\0' }; // Then a checksum of the rest.
		constexpr std::size_t HeaderSize = 32;	   // Magic, version, chunk count, file size, table checksum.
		constexpr std::size_t TableEntrySize = 32; // Id, version, offset, size, checksum.
		constexpr int MaxDepth = 24;			   // Lists and objects inside each other.
		constexpr std::uint32_t MaxChunks = 1u << 20;

		using ChunkId = std::array<char, 4>;
		constexpr ChunkId InfoChunk{ 'I', 'N', 'F', 'O' };
		constexpr ChunkId SettingsChunk{ 'S', 'E', 'T', 'S' };
		constexpr ChunkId CellsChunk{ 'C', 'E', 'L', 'S' };
		constexpr ChunkId EntitiesChunk{ 'E', 'N', 'T', 'S' };
		constexpr std::uint32_t ChunkVersion = 1; // Of all four.

		struct FormatError : std::runtime_error
		{
			using std::runtime_error::runtime_error;
		};

		// FNV-1a over 8 bytes at a time, folded at the end: finds damage, not tampering.
		std::uint64_t Checksum(std::span<const std::byte> bytes)
		{
			constexpr std::uint64_t prime = 0x100000001b3ull;
			std::uint64_t hash = 0xcbf29ce484222325ull ^ (bytes.size() * prime);
			std::size_t i = 0;

			for (; i + 8 <= bytes.size(); i += 8)
			{
				std::uint64_t word = 0;
				std::memcpy(&word, bytes.data() + i, 8);
				hash = (hash ^ word) * prime;
				hash ^= hash >> 32;
			}

			for (; i < bytes.size(); ++i)
			{
				hash = (hash ^ std::to_integer<std::uint64_t>(bytes[i])) * prime;
			}

			hash ^= hash >> 29;
			hash *= 0xbf58476d1ce4e5b9ull;
			return hash ^ (hash >> 32);
		}

		class Writer
		{

		  public:

			template <typename T> void Put(T value)
			{
				static_assert(std::is_arithmetic_v<T>);
				const auto* raw = reinterpret_cast<const std::byte*>(&value);
				bytes.insert(bytes.end(), raw, raw + sizeof(T));
			}

			void Raw(std::string_view text)
			{
				const auto* raw = reinterpret_cast<const std::byte*>(text.data());
				bytes.insert(bytes.end(), raw, raw + text.size());
			}

			void Raw(std::span<const std::byte> data) { bytes.insert(bytes.end(), data.begin(), data.end()); }

			void Text(std::string_view text)
			{
				Put(static_cast<std::uint32_t>(text.size()));
				Raw(text);
			}

			// A size to be filled in once what follows is written.
			std::size_t BeginSized()
			{
				Put(std::uint32_t{ 0 });
				return bytes.size();
			}

			void EndSized(std::size_t start)
			{
				const std::size_t size = bytes.size() - start;

				if (size > std::numeric_limits<std::uint32_t>::max())
				{
					throw FormatError("a single record is larger than 4 GB");
				}

				const auto value = static_cast<std::uint32_t>(size);
				std::memcpy(bytes.data() + start - sizeof(value), &value, sizeof(value));
			}

			std::vector<std::byte> bytes;

		};

		class Reader
		{

		  public:

			explicit Reader(std::span<const std::byte> bytes) : bytes(bytes) {}

			std::size_t Left() const { return bytes.size() - position; }

			std::span<const std::byte> Take(std::size_t count)
			{
				if (count > Left())
				{
					throw FormatError("the file ends in the middle of a record");
				}

				const auto part = bytes.subspan(position, count);
				position += count;
				return part;
			}

			template <typename T> T Get()
			{
				static_assert(std::is_arithmetic_v<T>);
				T value;
				std::memcpy(&value, Take(sizeof(T)).data(), sizeof(T));
				return value;
			}

			std::string Raw(std::size_t count)
			{
				const auto part = Take(count);
				return std::string(reinterpret_cast<const char*>(part.data()), part.size());
			}

			std::string Text() { return Raw(Get<std::uint32_t>()); }

			Reader Sized() { return Reader(Take(Get<std::uint32_t>())); }

			// A count of things that take at least `least` bytes each: no more than fit, so a
			// damaged number cannot ask for all the memory there is.
			std::uint32_t Count(std::size_t least)
			{
				const auto count = Get<std::uint32_t>();

				if (count > Left() / least)
				{
					throw FormatError("a count is larger than the file");
				}

				return count;
			}

		  private:

			std::span<const std::byte> bytes;
			std::size_t position = 0;

		};

		void PutFields(Writer& out, const ValueObject& fields, int depth);

		ValueObject GetFields(Reader& in, int depth);

		void PutValue(Writer& out, const Value& value, int depth)
		{
			if (depth > MaxDepth)
			{
				throw FormatError("values are nested too deeply");
			}

			const ValueKind kind = value.GetKind();
			out.Put(kind == ValueKind::Opaque ? value.GetOpaqueKind() : static_cast<std::uint8_t>(kind));
			const std::size_t start = out.BeginSized();

			switch (kind)
			{
			case ValueKind::None:
				break;
			case ValueKind::Bool:
				out.Put(static_cast<std::uint8_t>(value.AsBool()));
				break;
			case ValueKind::Int:
				out.Put(value.AsInt());
				break;
			case ValueKind::Float:
				out.Put(value.AsNumber());
				break;
			case ValueKind::Vec2:
			case ValueKind::Vec3:
			case ValueKind::Vec4:
			case ValueKind::Color:
			{
				const auto parts = value.AsVector();

				for (int i = 0; i < value.GetComponentCount(); ++i)
				{
					out.Put(parts[static_cast<std::size_t>(i)]);
				}

				break;
			}
			case ValueKind::String:
			case ValueKind::Enum:
			case ValueKind::Asset:
			case ValueKind::Opaque:
				out.Raw(value.AsString());
				break;
			case ValueKind::Entity:
				out.Put(value.AsEntity());
				break;
			case ValueKind::List:
				out.Put(static_cast<std::uint32_t>(value.GetList().size()));

				for (const Value& item : value.GetList())
				{
					PutValue(out, item, depth + 1);
				}

				break;
			case ValueKind::Object:
				PutFields(out, value.GetFields(), depth + 1);
				break;
			}

			out.EndSized(start);
		}

		Value GetValue(Reader& in, int depth)
		{
			if (depth > MaxDepth)
			{
				throw FormatError("values are nested too deeply");
			}

			const auto kind = in.Get<std::uint8_t>();
			Reader body = in.Sized();
			Value value;

			switch (static_cast<ValueKind>(kind))
			{
			case ValueKind::None:
				break;
			case ValueKind::Bool:
				value = Value::MakeBool(body.Get<std::uint8_t>() != 0);
				break;
			case ValueKind::Int:
				value = Value::MakeInt(body.Get<std::int64_t>());
				break;
			case ValueKind::Float:
				value = Value::MakeFloat(body.Get<double>());
				break;
			case ValueKind::Vec2:
			{
				const float x = body.Get<float>();
				value = Value::MakeVec2(x, body.Get<float>());
				break;
			}
			case ValueKind::Vec3:
			{
				const float x = body.Get<float>();
				const float y = body.Get<float>();
				value = Value::MakeVec3(x, y, body.Get<float>());
				break;
			}
			case ValueKind::Vec4:
			case ValueKind::Color:
			{
				const float x = body.Get<float>();
				const float y = body.Get<float>();
				const float z = body.Get<float>();
				const float w = body.Get<float>();
				value = static_cast<ValueKind>(kind) == ValueKind::Color ? Value::MakeColor(x, y, z, w) : Value::MakeVec4(x, y, z, w);
				break;
			}
			case ValueKind::String:
				value = Value::MakeString(body.Raw(body.Left()));
				break;
			case ValueKind::Enum:
				value = Value::MakeEnum(body.Raw(body.Left()));
				break;
			case ValueKind::Asset:
				value = Value::MakeAsset(body.Raw(body.Left()));
				break;
			case ValueKind::Entity:
				value = Value::MakeEntity(body.Get<std::uint64_t>());
				break;
			case ValueKind::List:
			{
				const std::uint32_t count = body.Count(5);
				ValueList items;
				items.reserve(count);

				for (std::uint32_t i = 0; i < count; ++i)
				{
					items.push_back(GetValue(body, depth + 1));
				}

				value = Value::MakeList(std::move(items));
				break;
			}
			case ValueKind::Object:
				value = Value::MakeObject(GetFields(body, depth + 1));
				break;
			default:
				return Value::MakeOpaque(kind, body.Raw(body.Left()));
			}

			if (body.Left() != 0)
			{
				throw FormatError("a value is longer than its kind allows");
			}

			return value;
		}

		void PutFields(Writer& out, const ValueObject& fields, int depth)
		{
			out.Put(static_cast<std::uint32_t>(fields.size()));

			for (const ValueField& field : fields)
			{
				out.Text(field.Name);
				PutValue(out, field.Item, depth);
			}
		}

		ValueObject GetFields(Reader& in, int depth)
		{
			const std::uint32_t count = in.Count(9);
			ValueObject fields;
			fields.reserve(count);

			for (std::uint32_t i = 0; i < count; ++i)
			{
				std::string name = in.Text();
				Value value = GetValue(in, depth);

				// Written in order; anything else is put in place, the last of equals winning.
				if (fields.empty() || fields.back().Name < name)
				{
					fields.push_back({ std::move(name), std::move(value) });
				}
				else
				{
					SetField(fields, name, std::move(value));
				}
			}

			return fields;
		}

		// Type and field names repeat for every entity: each chunk has a table of them.
		class NameTable
		{

		  public:

			std::uint32_t Index(const std::string& name)
			{
				const auto [found, added] = indices.try_emplace(name, static_cast<std::uint32_t>(names.size()));

				if (added)
				{
					names.push_back(name);
				}

				return found->second;
			}

			void Put(Writer& out) const
			{
				out.Put(static_cast<std::uint32_t>(names.size()));

				for (const std::string& name : names)
				{
					out.Text(name);
				}
			}

		  private:

			std::unordered_map<std::string, std::uint32_t> indices;
			std::vector<std::string> names;

		};

		std::vector<std::string> GetNames(Reader& in)
		{
			const std::uint32_t count = in.Count(4);
			std::vector<std::string> names;
			names.reserve(count);

			for (std::uint32_t i = 0; i < count; ++i)
			{
				names.push_back(in.Text());
			}

			return names;
		}

		const std::string& NameAt(const std::vector<std::string>& names, std::uint32_t index)
		{
			if (index >= names.size())
			{
				throw FormatError("a name is missing from the name table");
			}

			return names[index];
		}

		void PutEntity(Writer& out, const EntityRecord& entity, std::uint32_t order, NameTable& names)
		{
			const std::size_t start = out.BeginSized();
			out.Put(entity.Id);
			out.Put(entity.Parent);
			out.Put(order);
			out.Put(static_cast<std::uint32_t>(entity.Enabled ? 1 : 0));
			out.Text(entity.Name);
			out.Put(static_cast<std::uint32_t>(entity.Tags.size()));

			for (const std::string& tag : entity.Tags)
			{
				out.Put(names.Index(tag));
			}

			out.Put(static_cast<std::uint32_t>(entity.Components.size()));

			for (const ComponentRecord& component : entity.Components)
			{
				const std::size_t body = out.BeginSized();
				out.Put(names.Index(component.Type));
				out.Put(component.Version);
				out.Put(static_cast<std::uint32_t>(component.Fields.size()));

				for (const ValueField& field : component.Fields)
				{
					out.Put(names.Index(field.Name));
					PutValue(out, field.Item, 0);
				}

				out.EndSized(body);
			}

			out.EndSized(start);
		}

		struct OrderedEntity
		{
			std::uint32_t Order = 0;
			EntityRecord Record;
		};

		OrderedEntity GetEntity(Reader& in, const std::vector<std::string>& names)
		{
			Reader body = in.Sized();
			OrderedEntity result;
			EntityRecord& entity = result.Record;
			entity.Id = body.Get<std::uint64_t>();
			entity.Parent = body.Get<std::uint64_t>();
			result.Order = body.Get<std::uint32_t>();
			entity.Enabled = (body.Get<std::uint32_t>() & 1u) != 0;
			entity.Name = body.Text();
			const std::uint32_t tags = body.Count(4);

			for (std::uint32_t i = 0; i < tags; ++i)
			{
				entity.Tags.push_back(NameAt(names, body.Get<std::uint32_t>()));
			}

			const std::uint32_t components = body.Count(16);
			entity.Components.reserve(components);

			for (std::uint32_t i = 0; i < components; ++i)
			{
				Reader part = body.Sized();
				ComponentRecord component;
				component.Type = NameAt(names, part.Get<std::uint32_t>());
				component.Version = part.Get<std::uint32_t>();
				const std::uint32_t fields = part.Count(9);
				component.Fields.reserve(fields);

				for (std::uint32_t f = 0; f < fields; ++f)
				{
					const std::string& name = NameAt(names, part.Get<std::uint32_t>());
					SetField(component.Fields, name, GetValue(part, 0));
				}

				if (entity.Find(component.Type))
				{
					throw FormatError("an entity has two components of one type");
				}

				entity.Components.push_back(std::move(component));
			}

			return result;
		}

		std::vector<std::byte> PackEntities(const std::vector<std::pair<const EntityRecord*, std::uint32_t>>& list)
		{
			NameTable names;
			Writer records;

			for (const auto& [entity, order] : list)
			{
				PutEntity(records, *entity, order, names);
			}

			Writer out;
			names.Put(out);
			out.Put(static_cast<std::uint32_t>(list.size()));
			out.Raw(std::span<const std::byte>(records.bytes));
			return std::move(out.bytes);
		}

		std::vector<OrderedEntity> UnpackEntities(std::span<const std::byte> bytes)
		{
			Reader in(bytes);
			const auto names = GetNames(in);
			const std::uint32_t count = in.Count(40);
			std::vector<OrderedEntity> list;
			list.reserve(count);

			for (std::uint32_t i = 0; i < count; ++i)
			{
				list.push_back(GetEntity(in, names));
			}

			if (in.Left() != 0)
			{
				throw FormatError("there is something after the last entity");
			}

			return list;
		}

		struct Chunk
		{
			ChunkId Id{};
			std::uint32_t Version = 0;
			std::span<const std::byte> Bytes;
		};

		std::vector<Chunk> ReadChunks(std::span<const std::byte> bytes)
		{
			if (bytes.size() < sizeof(Magic) || std::memcmp(bytes.data(), Magic, sizeof(Magic)) != 0)
			{
				throw FormatError("this is not a scene file");
			}

			if (bytes.size() < HeaderSize)
			{
				throw FormatError("the file is cut off");
			}

			Reader header(bytes.subspan(sizeof(Magic), HeaderSize - sizeof(Magic)));
			const auto version = header.Get<std::uint32_t>();

			if (version > SceneFileVersion)
			{
				throw FormatError("the file is from a newer engine (scene format " + std::to_string(version) + ", this build reads up to " +
					std::to_string(SceneFileVersion) + ")");
			}

			const auto count = header.Get<std::uint32_t>();
			const auto size = header.Get<std::uint64_t>();
			const auto checksum = header.Get<std::uint64_t>();

			if (size != bytes.size())
			{
				throw FormatError("the file is " + std::to_string(bytes.size()) + " bytes long and should be " + std::to_string(size));
			}

			if (count > MaxChunks || count > (bytes.size() - HeaderSize) / TableEntrySize)
			{
				throw FormatError("the chunk table is damaged");
			}

			const auto table = bytes.subspan(HeaderSize, count * TableEntrySize);

			if (Checksum(table) != checksum)
			{
				throw FormatError("the chunk table is damaged");
			}

			Reader in(table);
			std::vector<Chunk> chunks;
			chunks.reserve(count);

			for (std::uint32_t i = 0; i < count; ++i)
			{
				Chunk chunk;
				const std::string id = in.Raw(4);
				std::copy(id.begin(), id.end(), chunk.Id.begin());
				chunk.Version = in.Get<std::uint32_t>();
				const auto offset = in.Get<std::uint64_t>();
				const auto length = in.Get<std::uint64_t>();
				const auto expected = in.Get<std::uint64_t>();

				if (offset > bytes.size() || length > bytes.size() - offset)
				{
					throw FormatError("chunk '" + id + "' lies outside the file");
				}

				chunk.Bytes = bytes.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(length));

				if (Checksum(chunk.Bytes) != expected)
				{
					throw FormatError("chunk '" + id + "' is damaged (its checksum is wrong)");
				}

				const bool known = chunk.Id == InfoChunk || chunk.Id == SettingsChunk || chunk.Id == CellsChunk || chunk.Id == EntitiesChunk;

				if (known && chunk.Version > ChunkVersion)
				{
					throw FormatError("chunk '" + id + "' is from a newer engine");
				}

				chunks.push_back(chunk);
			}

			return chunks;
		}

		struct FileParts
		{
			std::string Name;
			float CellSize = 0.0f;
			std::uint64_t NextId = 1;
			EntityRecord Settings;
			std::vector<SceneCell> Cells;
			std::vector<std::span<const std::byte>> CellBytes;
			std::vector<UnknownChunk> Unknown;
		};

		FileParts ReadParts(std::span<const std::byte> bytes)
		{
			FileParts parts;
			bool info = false;
			bool index = false;

			for (const Chunk& chunk : ReadChunks(bytes))
			{
				Reader in(chunk.Bytes);

				if (chunk.Id == InfoChunk)
				{
					parts.Name = in.Text();
					parts.NextId = in.Get<std::uint64_t>();
					parts.CellSize = in.Get<float>();
					info = true;
				}
				else if (chunk.Id == SettingsChunk)
				{
					auto list = UnpackEntities(chunk.Bytes);

					if (list.size() != 1)
					{
						throw FormatError("the scene settings are damaged");
					}

					parts.Settings = std::move(list.front().Record);
				}
				else if (chunk.Id == CellsChunk)
				{
					const std::uint32_t count = in.Count(16);

					for (std::uint32_t i = 0; i < count; ++i)
					{
						SceneCell cell;
						cell.X = in.Get<std::int32_t>();
						cell.Z = in.Get<std::int32_t>();
						cell.Always = (in.Get<std::uint32_t>() & 1u) != 0;
						cell.Entities = in.Get<std::uint32_t>();
						parts.Cells.push_back(cell);
					}

					index = true;
				}
				else if (chunk.Id == EntitiesChunk)
				{
					parts.CellBytes.push_back(chunk.Bytes);
				}
				else
				{
					parts.Unknown.push_back(
						{ chunk.Id, chunk.Version, std::string(reinterpret_cast<const char*>(chunk.Bytes.data()), chunk.Bytes.size()) });
				}
			}

			if (!info || !index)
			{
				throw FormatError("the file lacks its description");
			}

			if (parts.CellBytes.size() != parts.Cells.size())
			{
				throw FormatError("the file has " + std::to_string(parts.CellBytes.size()) + " cells and should have " +
					std::to_string(parts.Cells.size()));
			}

			if (!std::isfinite(parts.CellSize) || parts.CellSize < 0.0f)
			{
				throw FormatError("the cell size is damaged");
			}

			return parts;
		}

		void SetError(std::string* error, const std::string& text)
		{
			if (error)
			{
				*error = text;
			}
		}

		// --- Text ---------------------------------------------------------------------

		std::string ToHex(std::string_view bytes)
		{
			constexpr char digits[] = "0123456789abcdef";
			std::string text;
			text.reserve(bytes.size() * 2);

			for (const char c : bytes)
			{
				text += digits[static_cast<unsigned char>(c) >> 4];
				text += digits[static_cast<unsigned char>(c) & 15];
			}

			return text;
		}

		std::string FromHex(std::string_view text)
		{
			const auto digit = [](char c) -> int
			{
				return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			};
			std::string bytes;

			if (text.size() % 2 != 0)
			{
				throw FormatError("a byte string has an odd length");
			}

			for (std::size_t i = 0; i < text.size(); i += 2)
			{
				const int high = digit(text[i]);
				const int low = digit(text[i + 1]);

				if (high < 0 || low < 0)
				{
					throw FormatError("a byte string holds something else than hex digits");
				}

				bytes += static_cast<char>(high * 16 + low);
			}

			return bytes;
		}

		// JSON numbers are doubles: ids and integers past 2^53 go as text.
		Json IntToJson(std::int64_t value)
		{
			constexpr std::int64_t exact = std::int64_t{ 1 } << 53;
			return value >= -exact && value <= exact ? Json(value) : Json(std::to_string(value));
		}

		std::int64_t IntFromJson(const Json& json)
		{
			return json.IsString() ? static_cast<std::int64_t>(std::stoll(json.AsString())) : json.AsInt();
		}

		Json IdToJson(std::uint64_t id)
		{
			return id <= (1ull << 53) ? Json(id) : Json(std::to_string(id));
		}

		std::uint64_t IdFromJson(const Json& json)
		{
			return json.IsString() ? std::stoull(json.AsString()) : static_cast<std::uint64_t>(std::max<std::int64_t>(0, json.AsInt()));
		}

		// Finite numbers as numbers; JSON has no others.
		Json NumberToJson(double value)
		{
			return std::isfinite(value) ? Json(value) : Json(std::isnan(value) ? "nan" : value > 0 ? "inf" : "-inf");
		}

		double NumberFromJson(const Json& json)
		{
			if (json.IsString())
			{
				const std::string& text = json.AsString();
				return text == "inf" ? std::numeric_limits<double>::infinity()
					: text == "-inf" ? -std::numeric_limits<double>::infinity()
									 : std::numeric_limits<double>::quiet_NaN();
			}

			return json.AsNumber();
		}

		// Yes/no, text and lists are themselves; every other kind is { "Kind": value }.
		Json FieldsToJson(const ValueObject& fields);

		Json ValueToJson(const Value& value)
		{
			switch (value.GetKind())
			{
			case ValueKind::None:
				return Json();
			case ValueKind::Bool:
				return Json(value.AsBool());
			case ValueKind::String:
				return Json(value.AsString());
			case ValueKind::List:
			{
				Json list = Json::MakeArray();

				for (const Value& item : value.GetList())
				{
					list.Push(ValueToJson(item));
				}

				return list;
			}
			default:
				break;
			}

			Json body;

			switch (value.GetKind())
			{
			case ValueKind::Int:
				body = IntToJson(value.AsInt());
				break;
			case ValueKind::Float:
				body = NumberToJson(value.AsNumber());
				break;
			case ValueKind::Vec2:
			case ValueKind::Vec3:
			case ValueKind::Vec4:
			case ValueKind::Color:
			{
				body = Json::MakeArray();
				const auto parts = value.AsVector();

				for (int i = 0; i < value.GetComponentCount(); ++i)
				{
					body.Push(NumberToJson(parts[static_cast<std::size_t>(i)]));
				}

				break;
			}
			case ValueKind::Enum:
			case ValueKind::Asset:
				body = Json(value.AsString());
				break;
			case ValueKind::Entity:
				body = IdToJson(value.AsEntity());
				break;
			case ValueKind::Object:
				body = FieldsToJson(value.GetFields());
				break;
			case ValueKind::Opaque:
				body = Json::MakeArray();
				body.Push(Json(static_cast<int>(value.GetOpaqueKind())));
				body.Push(Json(ToHex(value.AsString())));
				break;
			default:
				break;
			}

			Json result = Json::MakeObject();
			result[ToString(value.GetKind())] = std::move(body);
			return result;
		}

		Json FieldsToJson(const ValueObject& fields)
		{
			Json result = Json::MakeObject();

			for (const ValueField& field : fields)
			{
				result[field.Name] = ValueToJson(field.Item);
			}

			return result;
		}

		ValueObject FieldsFromJson(const Json& json, int depth);

		Value ValueFromJson(const Json& json, int depth)
		{
			if (depth > MaxDepth)
			{
				throw FormatError("values are nested too deeply");
			}

			if (json.IsNull())
			{
				return Value();
			}

			if (json.IsBool())
			{
				return Value::MakeBool(json.AsBool());
			}

			if (json.IsNumber())
			{
				return Value::MakeFloat(json.AsNumber());
			}

			if (json.IsString())
			{
				return Value::MakeString(json.AsString());
			}

			if (json.IsArray())
			{
				ValueList items;

				for (const Json& item : json.GetArray())
				{
					items.push_back(ValueFromJson(item, depth + 1));
				}

				return Value::MakeList(std::move(items));
			}

			ValueKind kind = ValueKind::None;

			if (json.Size() != 1 || !ParseValueKind(json.GetObject().begin()->first, kind))
			{
				throw FormatError("a value must be { \"<kind>\": ... } with one known kind");
			}

			const Json& body = json.GetObject().begin()->second;
			std::array<float, 4> parts{ 0, 0, 0, 0 };

			for (std::size_t i = 0; body.IsArray() && kind != ValueKind::Opaque && i < std::min<std::size_t>(4, body.Size()); ++i)
			{
				parts[i] = static_cast<float>(NumberFromJson(body[i]));
			}

			switch (kind)
			{
			case ValueKind::Int:
				return Value::MakeInt(IntFromJson(body));
			case ValueKind::Float:
				return Value::MakeFloat(NumberFromJson(body));
			case ValueKind::Vec2:
				return Value::MakeVec2(parts[0], parts[1]);
			case ValueKind::Vec3:
				return Value::MakeVec3(parts[0], parts[1], parts[2]);
			case ValueKind::Vec4:
				return Value::MakeVec4(parts[0], parts[1], parts[2], parts[3]);
			case ValueKind::Color:
				return Value::MakeColor(parts[0], parts[1], parts[2], body.Size() > 3 ? parts[3] : 1.0f);
			case ValueKind::Enum:
				return Value::MakeEnum(body.AsString());
			case ValueKind::Asset:
				return Value::MakeAsset(body.AsString());
			case ValueKind::Entity:
				return Value::MakeEntity(IdFromJson(body));
			case ValueKind::Object:
				return Value::MakeObject(FieldsFromJson(body, depth + 1));
			case ValueKind::Opaque:
				return Value::MakeOpaque(static_cast<std::uint8_t>(body[std::size_t{ 0 }].AsInt()), FromHex(body[std::size_t{ 1 }].AsString()));
			case ValueKind::None:
				return Value();
			default:
				throw FormatError("yes/no, text and lists are written as they are, without a kind");
			}
		}

		ValueObject FieldsFromJson(const Json& json, int depth)
		{
			ValueObject fields;

			if (!json.IsNull() && !json.IsObject())
			{
				throw FormatError("fields must be an object");
			}

			for (const auto& [name, item] : json.GetObject())
			{
				SetField(fields, name, ValueFromJson(item, depth));
			}

			return fields;
		}

		Json EntityToJson(const EntityRecord& entity)
		{
			Json result = Json::MakeObject();
			result["Id"] = IdToJson(entity.Id);
			result["Name"] = Json(entity.Name);

			if (entity.Parent != 0)
			{
				result["Parent"] = IdToJson(entity.Parent);
			}

			if (!entity.Enabled)
			{
				result["Enabled"] = Json(false);
			}

			if (!entity.Tags.empty())
			{
				Json tags = Json::MakeArray();

				for (const std::string& tag : entity.Tags)
				{
					tags.Push(Json(tag));
				}

				result["Tags"] = std::move(tags);
			}

			Json components = Json::MakeArray();

			for (const ComponentRecord& component : entity.Components)
			{
				Json item = Json::MakeObject();
				item["Type"] = Json(component.Type);
				item["Version"] = Json(component.Version);
				item["Fields"] = FieldsToJson(component.Fields);
				components.Push(std::move(item));
			}

			result["Components"] = std::move(components);
			return result;
		}

		EntityRecord EntityFromJson(const Json& json)
		{
			EntityRecord entity;
			entity.Id = IdFromJson(json["Id"]);
			entity.Parent = IdFromJson(json["Parent"]);
			entity.Name = json["Name"].AsString();
			entity.Enabled = json["Enabled"].AsBool(true);

			for (const Json& tag : json["Tags"].GetArray())
			{
				entity.Tags.push_back(tag.AsString());
			}

			for (const Json& item : json["Components"].GetArray())
			{
				ComponentRecord component;
				component.Type = item["Type"].AsString();
				component.Version = static_cast<std::uint32_t>(std::max<std::int64_t>(1, item["Version"].AsInt(1)));
				component.Fields = FieldsFromJson(item["Fields"], 0);

				if (component.Type.empty() || entity.Find(component.Type))
				{
					throw FormatError("entity " + std::to_string(entity.Id) + " has a component without a type, or two of one type");
				}

				entity.Components.push_back(std::move(component));
			}

			return entity;
		}

	} // namespace

	SceneCell CellAt(float x, float z, float cellSize)
	{
		SceneCell cell;

		if (!(cellSize > 0.0f) || !std::isfinite(x) || !std::isfinite(z))
		{
			cell.Always = true;
			return cell;
		}

		const auto part = [cellSize](float value)
		{
			return static_cast<std::int32_t>(std::clamp(std::floor(value / cellSize), -1.0e9f, 1.0e9f));
		};
		cell.X = part(x);
		cell.Z = part(z);
		return cell;
	}

	std::vector<std::byte> WriteSceneFile(const SceneDocument& document)
	{
		struct Pending
		{
			ChunkId Id{};
			std::uint32_t Version = ChunkVersion;
			std::vector<std::byte> Bytes;
		};

		std::vector<Pending> chunks;
		Writer info;
		info.Text(document.Name);
		info.Put(document.GetNextId());
		info.Put(document.CellSize);
		chunks.push_back({ InfoChunk, ChunkVersion, std::move(info.bytes) });
		chunks.push_back({ SettingsChunk, ChunkVersion, PackEntities({ { &document.Settings, 0 } }) });

		// Entities by cell, each subtree with its root and parents before children.
		const auto& entities = document.GetEntities();
		std::unordered_map<std::uint64_t, std::vector<std::size_t>> children;
		std::vector<std::size_t> roots;

		for (std::size_t i = 0; i < entities.size(); ++i)
		{
			if (entities[i].Parent != 0 && document.Find(entities[i].Parent))
			{
				children[entities[i].Parent].push_back(i);
			}
			else
			{
				roots.push_back(i);
			}
		}

		using CellKey = std::pair<bool, std::pair<std::int32_t, std::int32_t>>; // The cell that is always there first.
		std::map<CellKey, std::vector<std::pair<const EntityRecord*, std::uint32_t>>> cells;
		std::unordered_set<std::uint64_t> written;
		cells[{ false, { 0, 0 } }];

		const auto addTree = [&](std::size_t root)
		{
			SceneCell cell{ .Always = true };

			if (const ComponentRecord* transform = entities[root].Find("Transform"); transform && document.CellSize > 0.0f)
			{
				const bool always = std::find(entities[root].Tags.begin(), entities[root].Tags.end(), "Always Loaded") != entities[root].Tags.end();

				if (const Value* position = FindField(transform->Fields, "Position"); position && !always)
				{
					const auto parts = position->AsVector();
					cell = CellAt(parts[0], parts[2], document.CellSize);
				}
			}

			auto& list = cells[{ !cell.Always, { cell.X, cell.Z } }];
			std::vector<std::size_t> open{ root };

			for (std::size_t i = 0; i < open.size(); ++i)
			{
				const EntityRecord& entity = entities[open[i]];

				if (!written.insert(entity.Id).second)
				{
					continue;
				}

				list.push_back({ &entity, static_cast<std::uint32_t>(open[i]) });

				if (const auto found = children.find(entity.Id); found != children.end())
				{
					open.insert(open.end(), found->second.begin(), found->second.end());
				}
			}
		};

		for (const std::size_t root : roots)
		{
			addTree(root);
		}

		// Entities in a parent loop hang from no root; they are kept all the same.
		for (std::size_t i = 0; i < entities.size(); ++i)
		{
			if (!written.contains(entities[i].Id))
			{
				addTree(i);
			}
		}

		Writer index;
		index.Put(static_cast<std::uint32_t>(cells.size()));

		for (const auto& [key, list] : cells)
		{
			index.Put(key.second.first);
			index.Put(key.second.second);
			index.Put(static_cast<std::uint32_t>(key.first ? 0 : 1));
			index.Put(static_cast<std::uint32_t>(list.size()));
		}

		chunks.push_back({ CellsChunk, ChunkVersion, std::move(index.bytes) });

		for (const auto& [key, list] : cells)
		{
			(void)key;
			chunks.push_back({ EntitiesChunk, ChunkVersion, PackEntities(list) });
		}

		for (const UnknownChunk& unknown : document.Unknown)
		{
			const auto bytes = std::as_bytes(std::span(unknown.Bytes.data(), unknown.Bytes.size()));
			chunks.push_back({ unknown.Id, unknown.Version, std::vector<std::byte>(bytes.begin(), bytes.end()) });
		}

		Writer table;
		std::uint64_t offset = HeaderSize + chunks.size() * TableEntrySize;

		for (const Pending& chunk : chunks)
		{
			table.Raw(std::string_view(chunk.Id.data(), chunk.Id.size()));
			table.Put(chunk.Version);
			table.Put(offset);
			table.Put(static_cast<std::uint64_t>(chunk.Bytes.size()));
			table.Put(Checksum(chunk.Bytes));
			offset += chunk.Bytes.size();
		}

		Writer file;
		file.bytes.reserve(static_cast<std::size_t>(offset));
		file.Raw(std::string_view(Magic, sizeof(Magic)));
		file.Put(SceneFileVersion);
		file.Put(static_cast<std::uint32_t>(chunks.size()));
		file.Put(offset);
		file.Put(Checksum(table.bytes));
		file.Raw(std::span<const std::byte>(table.bytes));

		for (const Pending& chunk : chunks)
		{
			file.Raw(std::span<const std::byte>(chunk.Bytes));
		}

		return std::move(file.bytes);
	}

	std::optional<SceneDocument> ReadSceneFile(std::span<const std::byte> bytes, std::string* error)
	{
		try
		{
			FileParts parts = ReadParts(bytes);
			SceneDocument document;
			document.Name = std::move(parts.Name);
			document.CellSize = parts.CellSize;
			document.Settings = std::move(parts.Settings);
			document.Settings.Id = 0;
			document.Settings.Parent = 0;
			document.Unknown = std::move(parts.Unknown);
			std::vector<OrderedEntity> all;

			for (std::size_t i = 0; i < parts.CellBytes.size(); ++i)
			{
				auto list = UnpackEntities(parts.CellBytes[i]);

				if (list.size() != parts.Cells[i].Entities)
				{
					throw FormatError("a cell holds another number of entities than the index says");
				}

				std::move(list.begin(), list.end(), std::back_inserter(all));
			}

			std::stable_sort(all.begin(), all.end(),
				[](const OrderedEntity& a, const OrderedEntity& b)
				{
					return a.Order < b.Order;
				});

			for (OrderedEntity& entity : all)
			{
				document.Insert(std::move(entity.Record));
			}

			document.SetNextId(parts.NextId);
			return document;
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return std::nullopt;
		}
	}

	bool SaveSceneFile(const std::filesystem::path& path, const SceneDocument& document, std::string* error)
	{
		try
		{
			const auto bytes = WriteSceneFile(document);
			return Swim::Platform::WriteFileAtomic(path, std::span<const std::byte>(bytes), error);
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return false;
		}
	}

	std::optional<SceneDocument> LoadSceneFile(const std::filesystem::path& path, std::string* error)
	{
		const auto bytes = Swim::Platform::ReadWholeFile(path);

		if (!bytes)
		{
			SetError(error, "Cannot read " + Swim::Platform::PathToUtf8(path));
			return std::nullopt;
		}

		std::string reason;
		auto document = ReadSceneFile(*bytes, &reason);

		if (!document)
		{
			SetError(error, Swim::Platform::PathToUtf8(path.filename()) + ": " + reason);
		}

		return document;
	}

	std::string DumpSceneText(const SceneDocument& document)
	{
		Json root = Json::MakeObject();
		root["Format"] = Json("swim.scene");
		root["Version"] = Json(SceneFileVersion);
		root["Name"] = Json(document.Name);
		root["NextId"] = IdToJson(document.GetNextId());
		root["CellSize"] = Json(document.CellSize);
		root["Settings"] = EntityToJson(document.Settings);
		Json entities = Json::MakeArray();

		for (const EntityRecord& entity : document.GetEntities())
		{
			entities.Push(EntityToJson(entity));
		}

		root["Entities"] = std::move(entities);

		if (!document.Unknown.empty())
		{
			Json chunks = Json::MakeArray();

			for (const UnknownChunk& unknown : document.Unknown)
			{
				Json item = Json::MakeObject();
				item["Id"] = Json(ToHex(std::string_view(unknown.Id.data(), unknown.Id.size())));
				item["Version"] = Json(unknown.Version);
				item["Bytes"] = Json(ToHex(unknown.Bytes));
				chunks.Push(std::move(item));
			}

			root["UnknownChunks"] = std::move(chunks);
		}

		return root.Dump(2) + "\n";
	}

	std::optional<SceneDocument> ParseSceneText(std::string_view text, std::string* error)
	{
		try
		{
			const Json root = Json::Parse(text);

			if (root["Format"].AsString() != "swim.scene")
			{
				throw FormatError("this is not the text of a scene");
			}

			if (root["Version"].AsInt() > static_cast<std::int64_t>(SceneFileVersion))
			{
				throw FormatError("the text is from a newer engine");
			}

			SceneDocument document;
			document.Name = root["Name"].AsString();
			document.CellSize = root["CellSize"].AsFloat();
			document.Settings = EntityFromJson(root["Settings"]);
			document.Settings.Id = 0;

			for (const Json& entity : root["Entities"].GetArray())
			{
				document.Insert(EntityFromJson(entity));
			}

			document.SetNextId(IdFromJson(root["NextId"]));

			for (const Json& item : root["UnknownChunks"].GetArray())
			{
				UnknownChunk unknown;
				const std::string id = FromHex(item["Id"].AsString());

				if (id.size() != unknown.Id.size())
				{
					throw FormatError("a chunk name must have four letters");
				}

				std::copy(id.begin(), id.end(), unknown.Id.begin());
				unknown.Version = static_cast<std::uint32_t>(item["Version"].AsInt());
				unknown.Bytes = FromHex(item["Bytes"].AsString());
				document.Unknown.push_back(std::move(unknown));
			}

			return document;
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return std::nullopt;
		}
	}

	std::string DumpFields(const ValueObject& fields)
	{
		return FieldsToJson(fields).Dump(2) + "\n";
	}

	std::optional<ValueObject> ParseFields(std::string_view text, std::string* error)
	{
		try
		{
			return FieldsFromJson(Json::Parse(text), 0);
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return std::nullopt;
		}
	}

	std::vector<std::byte> WriteFields(const ValueObject& fields)
	{
		Writer body;
		PutFields(body, fields, 0);
		Writer out;
		out.Raw(std::string_view(FieldsMagic, sizeof(FieldsMagic)));
		out.Put(Checksum(body.bytes));
		out.Raw(body.bytes);
		return std::move(out.bytes);
	}

	std::optional<ValueObject> ReadFields(std::span<const std::byte> bytes, std::string* error)
	{
		const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());

		if (!text.starts_with(std::string_view(FieldsMagic, sizeof(FieldsMagic))))
		{
			return ParseFields(text, error);
		}

		try
		{
			Reader in(bytes.subspan(sizeof(FieldsMagic)));
			const auto checksum = in.Get<std::uint64_t>();
			const auto body = in.Take(in.Left());

			if (Checksum(body) != checksum)
			{
				throw FormatError("the file is damaged");
			}

			Reader fields(body);
			return GetFields(fields, 0);
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return std::nullopt;
		}
	}

	std::shared_ptr<const SceneFileCells> SceneFileCells::Open(std::vector<std::byte> fileBytes, std::string* error)
	{
		try
		{
			auto file = std::make_shared<SceneFileCells>();
			file->bytes = std::move(fileBytes);
			FileParts parts = ReadParts(file->bytes);
			file->name = std::move(parts.Name);
			file->cellSize = parts.CellSize;
			file->nextId = parts.NextId;
			file->settings = std::move(parts.Settings);
			file->cells = std::move(parts.Cells);
			file->chunks = std::move(parts.CellBytes);
			return file;
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return nullptr;
		}
	}

	std::optional<std::vector<EntityRecord>> SceneFileCells::ReadCell(std::size_t cell, std::string* error) const
	{
		try
		{
			std::vector<EntityRecord> records;

			for (OrderedEntity& entity : UnpackEntities(chunks.at(cell)))
			{
				records.push_back(std::move(entity.Record));
			}

			return records;
		}
		catch (const std::exception& problem)
		{
			SetError(error, problem.what());
			return std::nullopt;
		}
	}

} // namespace Engine
