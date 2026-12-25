// SwimModuleSdk: the files game modules (DLLs) are built and checked with. docs/Editor.md,
// "Game code".
//
//   SwimModuleSdk exports --out <SwimHost.def> [--extra <symbol>]... <library.lib>...
//   SwimModuleSdk id --out <EngineId.h> [--text <text>]... <folder>...
//
// exports: a module definition file with every function of the engine a header can refer to,
// read from the symbol tables of static libraries (MSVC). The programs that load game code
// export these, and modules import them, so that there is one engine in the process.
//
// cut-paths: takes folders of this computer out of the texts in a finished program.
//
// id: a header with a number made of the contents of all headers under the folders and the
// texts (compiler, configuration). A program and a module that were compiled with the same one
// agree about every class in between.
//
// Outputs are rewritten only when they change.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{

	std::string ReadFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);

		if (!file)
		{
			throw std::runtime_error("cannot read " + path.string());
		}

		return { std::istreambuf_iterator<char>(file), {} };
	}

	void WriteIfChanged(const std::filesystem::path& path, const std::string& text)
	{
		std::error_code ignored;

		if (std::filesystem::exists(path, ignored) && ReadFile(path) == text)
		{
			return;
		}

		std::filesystem::create_directories(path.parent_path(), ignored);
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file << text;

		if (!file.flush())
		{
			throw std::runtime_error("cannot write " + path.string());
		}
	}

	// The names in a library's symbol table (its first member: a big endian count, as many
	// offsets, then the names one after the other). Only the table is read: the engine's
	// library is hundreds of megabytes.
	std::vector<std::string> ReadSymbols(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		char magic[8]{};
		char header[60]{};
		file.read(magic, sizeof(magic));
		file.read(header, sizeof(header));

		if (!file || std::string_view(magic, 8) != "!<arch>\n" || header[0] != '/')
		{
			throw std::runtime_error(path.string() + " is not a static library with a symbol table");
		}

		std::string table(static_cast<std::size_t>(std::stoull(std::string(header + 48, 10))), '\0');
		file.read(table.data(), static_cast<std::streamsize>(table.size()));

		if (!file || table.size() < 4)
		{
			throw std::runtime_error(path.string() + " ends inside its symbol table");
		}

		std::size_t count = 0;

		for (int i = 0; i < 4; ++i)
		{
			count = count << 8 | static_cast<unsigned char>(table[static_cast<std::size_t>(i)]);
		}

		std::vector<std::string> names;
		std::size_t at = 4 + count * 4;

		while (names.size() < count && at < table.size())
		{
			const std::size_t end = std::min(table.find('\0', at), table.size());
			names.push_back(table.substr(at, end - at));
			at = end + 1;
		}

		return names;
	}

	// Whether a decorated name is a plain function of the engine. Templates, lambdas, tables and
	// literals are made by every module for itself from the headers; data cannot be reached through
	// a definition file alone, and headers define theirs as constants.
	bool IsEngineFunction(std::string_view name)
	{
		if (!name.starts_with('?') || name.starts_with("??$") || name.starts_with("?$") || name.starts_with("??@") ||
			name.find("<lambda") != name.npos || name.find('`') != name.npos || name.find("?A0x") != name.npos)
		{
			return false;
		}

		if (name.starts_with("??_") && (name.size() < 4 || name[3] < '0' || name[3] > '6'))
		{
			return false; // Tables, literals and compiler-made destructors; ??_0 to ??_6 are operators.
		}

		// ?name@scope@scope@@<kind>: the first @@ closes the qualified name.
		const auto close = name.find("@@");

		if (close == name.npos || close + 2 >= name.size() || std::isdigit(static_cast<unsigned char>(name[close + 2])))
		{
			return false; // A digit: data.
		}

		const auto scopes = name.substr(0, close);

		if (scopes.find("?$") != scopes.npos)
		{
			return false; // A member of a class template.
		}

		const auto space = scopes.substr(scopes.rfind('@') + 1);
		return space == "Engine" || space == "Swim" || space == "spdlog" || space == "SwimEditor"; // The last for editor plugins.
	}

	std::string MakeExports(const std::vector<std::string>& libraries, const std::vector<std::string>& extra)
	{
		std::set<std::string> names(extra.begin(), extra.end());

		for (const std::string& library : libraries)
		{
			for (std::string& name : ReadSymbols(library))
			{
				if (IsEngineFunction(name))
				{
					names.insert(std::move(name));
				}
			}
		}

		if (names.size() > 65000)
		{
			throw std::runtime_error(std::to_string(names.size()) + " functions are more than a program can export (65535)");
		}

		std::string text = "NAME SwimHost.exe\nEXPORTS\n";

		for (const std::string& name : names)
		{
			text += "\t" + name + "\n";
		}

		return text;
	}

	void Hash(std::uint64_t& hash, std::string_view text)
	{
		for (const char c : text)
		{
			if (c != '\r') // The same whatever a checkout did to line ends.
			{
				hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
			}
		}

		hash = (hash ^ 0xFF) * 1099511628211ull;
	}

	std::string MakeId(const std::vector<std::string>& folders, const std::vector<std::string>& texts, const std::string& define)
	{
		std::uint64_t hash = 14695981039346656037ull;

		for (const std::string& text : texts)
		{
			Hash(hash, text);
		}

		for (const std::string& folder : folders)
		{
			std::vector<std::filesystem::path> files;

			for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
			{
				const auto extension = entry.path().extension();

				if (entry.is_regular_file() && (extension == ".h" || extension == ".hpp" || extension == ".inl"))
				{
					files.push_back(entry.path());
				}
			}

			std::sort(files.begin(), files.end());

			for (const auto& file : files)
			{
				Hash(hash, file.lexically_relative(folder).generic_string());
				Hash(hash, ReadFile(file));
			}
		}

		char number[17];
		std::snprintf(number, sizeof(number), "%016llx", static_cast<unsigned long long>(hash));
		return "#pragma once\n\n// Generated by SwimModuleSdk. Do not edit.\n#define " + define + " \"" + std::string(number) + "\"\n";
	}

	// Takes a folder of this computer out of the texts of a finished program (__FILE__ in the
	// libraries' checks): "C:\\x\\engine\\Source\\a.cpp" becomes "Source\\a.cpp" where it stands, with
	// zeros behind it. Nothing moves, so every address stays right.
	std::size_t CutPaths(std::string& bytes, const std::string& folder)
	{
		std::size_t count = 0;

		for (const std::size_t wide : { std::size_t{ 1 }, std::size_t{ 2 } })
		{
			const std::size_t length = folder.size() * wide;
			const auto matches = [&](std::size_t at)
			{
				for (std::size_t i = 0; i < folder.size(); ++i)
				{
					const char have = bytes[at + i * wide];
					const char want = folder[i];
					const bool slash = want == '/' || want == '\\';

					if (slash ? have != '/' && have != '\\' : std::tolower(static_cast<unsigned char>(have)) != std::tolower(static_cast<unsigned char>(want)))
					{
						return false;
					}

					if (wide == 2 && bytes[at + i * 2 + 1] != 0)
					{
						return false;
					}
				}

				return true;
			};

			for (std::size_t at = 0; at + length + wide <= bytes.size(); ++at)
			{
				if (!matches(at))
				{
					continue;
				}

				std::size_t from = at + length;

				if (bytes[from] == '/' || bytes[from] == '\\')
				{
					from += wide;
				}

				std::size_t end = from;

				while (end + wide <= bytes.size() && (bytes[end] != 0 || (wide == 2 && bytes[end + 1] != 0)))
				{
					end += wide;
				}

				std::copy(bytes.begin() + static_cast<std::ptrdiff_t>(from), bytes.begin() + static_cast<std::ptrdiff_t>(end), bytes.begin() + static_cast<std::ptrdiff_t>(at));
				std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(at + end - from), bytes.begin() + static_cast<std::ptrdiff_t>(end), '\0');
				++count;
			}
		}

		return count;
	}

} // namespace

int main(int argc, char** argv)
{
	try
	{
		const std::string mode = argc > 1 ? argv[1] : "";
		std::string out;
		std::string define = "SWIM_ENGINE_ID";
		std::vector<std::string> options;
		std::vector<std::string> inputs;

		for (int i = 2; i < argc; ++i)
		{
			const std::string argument = argv[i];

			if ((argument == "--out" || argument == "--extra" || argument == "--text" || argument == "--define") && i + 1 < argc)
			{
				(argument == "--out" ? out : argument == "--define" ? define : options.emplace_back()) = argv[++i];
			}
			else
			{
				inputs.push_back(argument);
			}
		}

		if (out.empty() || inputs.empty() || (mode != "exports" && mode != "id" && mode != "cut-paths"))
		{
			std::cerr << "usage: SwimModuleSdk cut-paths --out <program> --text <folder>... <program>\n"
						 "       SwimModuleSdk exports|id --out <file> [--extra|--text|--define <text>]... <input>...\n";
			return 2;
		}

		if (mode == "cut-paths")
		{
			std::string bytes = ReadFile(inputs.front());

			for (const std::string& folder : options)
			{
				if (folder.size() < 4)
				{
					continue; // An empty one, or a whole drive.
				}

				CutPaths(bytes, folder);
			}

			WriteIfChanged(out, bytes);
			return 0;
		}

		WriteIfChanged(out, mode == "exports" ? MakeExports(inputs, options) : MakeId(inputs, options, define));
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << "SwimModuleSdk: " << error.what() << '\n';
		return 1;
	}
}
