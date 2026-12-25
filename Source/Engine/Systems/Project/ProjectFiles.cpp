#include "Engine/Systems/Project/ProjectFiles.h"

#include "Engine/IO/Pack.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Engine
{

	namespace
	{

		std::filesystem::path GetProgramFolder()
		{
#ifdef _WIN32
			wchar_t path[1024]{};
			return GetModuleFileNameW(nullptr, path, 1024) > 0 ? std::filesystem::path(path).parent_path() : std::filesystem::path();
#else
			std::error_code error;
			return std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
#endif
		}

		// Inside the project, or empty.
		std::filesystem::path Inside(const std::filesystem::path& folder, std::string_view path)
		{
			const auto relative = Swim::Platform::PathFromUtf8(path).lexically_normal();
			return relative.empty() || relative.is_absolute() || relative.has_root_name() || *relative.begin() == ".." ? std::filesystem::path() : folder / relative;
		}

	} // namespace

	int GetFileNumber(std::string_view path)
	{
		const std::string_view name = path.substr(path.find_last_of('/') + 1);
		int number = -1;
		const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), number);
		return error == std::errc() && end != name.data() && number >= 0 ? number : -1;
	}

	std::shared_ptr<const ProjectFiles> ProjectFiles::FromFolder(std::filesystem::path folder)
	{
		auto files = std::make_shared<ProjectFiles>();
		files->folder = std::move(folder);
		return files;
	}

	std::shared_ptr<const ProjectFiles> ProjectFiles::FromPack(std::shared_ptr<const Swim::IO::PackReader> pack)
	{
		auto files = std::make_shared<ProjectFiles>();
		files->pack = std::move(pack);
		return files;
	}

	std::shared_ptr<const ProjectFiles> ProjectFiles::FindProject(std::string_view name)
	{
		std::error_code error;

		for (std::filesystem::path at : { GetProgramFolder(), std::filesystem::current_path(error) })
		{
			for (int up = 0; up < 8 && !at.empty(); ++up)
			{
				// With its project file: a build tree has a Projects/<name> too, with other things in it.
				const auto found = at / "Projects" / Swim::Platform::PathFromUtf8(name);

				if (std::filesystem::is_regular_file(found / Swim::Platform::PathFromUtf8(std::string(name) + ".swimproject"), error))
				{
					return FromFolder(found);
				}

				if (at == at.parent_path())
				{
					break;
				}

				at = at.parent_path();
			}
		}

		return nullptr;
	}

	std::optional<std::vector<std::byte>> ProjectFiles::Read(std::string_view path) const
	{
		if (pack)
		{
			return pack->Read(path);
		}

		const auto file = Inside(folder, path);
		std::ifstream in(file, std::ios::binary | std::ios::ate);

		if (file.empty() || !in)
		{
			return std::nullopt;
		}

		std::vector<std::byte> bytes(static_cast<std::size_t>(in.tellg()));
		in.seekg(0);
		in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return in ? std::optional(std::move(bytes)) : std::nullopt;
	}

	std::vector<std::string> ProjectFiles::List(std::string_view under, std::string_view ending) const
	{
		std::vector<std::string> found;
		const std::string prefix = std::string(under) + "/";

		if (pack)
		{
			for (const auto& entry : pack->GetEntries())
			{
				if (entry.Name.starts_with(prefix) && entry.Name.ends_with(ending))
				{
					found.push_back(entry.Name);
				}
			}
		}
		else if (const auto start = Inside(folder, under); !start.empty())
		{
			std::error_code error;

			for (std::filesystem::recursive_directory_iterator it(start, error), end; !error && it != end; it.increment(error))
			{
				std::error_code unreadable;
				const std::string path = prefix + Swim::Platform::PathToUtf8(it->path().lexically_relative(start));

				if (path.ends_with(ending) && it->is_regular_file(unreadable))
				{
					found.push_back(path);
				}
			}
		}

		std::sort(found.begin(), found.end(), [](const std::string& a, const std::string& b)
			{
				const int first = GetFileNumber(a);
				const int second = GetFileNumber(b);
				return first != second ? first < second : a < b;
			});
		return found;
	}

	std::optional<SceneDocument> ProjectFiles::ReadScene(std::string_view path, std::string* error) const
	{
		const auto bytes = Read(path);

		if (!bytes)
		{
			if (error)
			{
				*error = "Cannot read " + std::string(path);
			}

			return std::nullopt;
		}

		return ReadSceneFile(*bytes, error);
	}

	std::optional<ValueObject> ProjectFiles::ReadFields(std::string_view path, std::string* error) const
	{
		const auto bytes = Read(path);
		std::string reason = "it cannot be opened";
		auto fields = bytes ? Engine::ReadFields(*bytes, &reason) : std::nullopt;

		if (!fields && error)
		{
			*error = std::string(path) + ": " + reason;
		}

		return fields;
	}

	bool ProjectFiles::ReadAsset(std::string_view path, const TypeRegistry& types, std::string_view type, void* object, std::string* error) const
	{
		const TypeDesc* desc = types.Find(type);
		std::string reason = "There is no type " + std::string(type);
		auto fields = desc ? ReadFields(path, &reason) : std::nullopt;
		const bool read = fields && ApplyFields(path, *desc, std::move(*fields), object, reason);

		if (error && (!read || !reason.empty()))
		{
			*error = reason;
		}

		return read;
	}

	bool ApplyFields(std::string_view path, const TypeDesc& type, ValueObject fields, void* object, std::string& problem)
	{
		problem.clear();

		if (type.Kind == TypeCategory::Data)
		{
			const Value* name = FindField(fields, DataTypeField);

			if (!name || name->AsString() != type.Name)
			{
				problem = std::string(path) + ": it is " + (name ? "a " + name->AsString() : std::string("no data asset")) + ", not a " + type.Name;
				return false;
			}

			UpgradeData(type, fields);
		}

		std::vector<std::string> problems;
		CheckFields(type, fields, std::string(path), false, problems);

		for (const std::string& each : problems)
		{
			problem += (problem.empty() ? "" : "; ") + each;
		}

		type.Write(object, fields);
		return true;
	}

} // namespace Engine
