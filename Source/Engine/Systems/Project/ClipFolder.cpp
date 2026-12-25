#include "Engine/Systems/Project/ClipFolder.h"

#include "Engine/Platform/AtomicFile.h"

#include <iostream>
#include <utility>

namespace Engine
{

	using Swim::Animation::ChannelClip;

	ClipFolder::ClipFolder(std::shared_ptr<const ProjectFiles> files, std::string under) : project(std::move(files)), folder(std::move(under)) { Begin(); }

	ClipFolder::Result ClipFolder::Read(const ProjectFiles& project, const std::string& folder, Files before)
	{
		Result result;

		for (const std::string& path : project.List(folder, Swim::Animation::ChannelClipExtension))
		{
			const std::string name = path.substr(folder.size() + 1, path.size() - folder.size() - 1 - Swim::Animation::ChannelClipExtension.size());
			File file;

			if (!project.GetPack())
			{
				std::error_code code;
				const auto at = project.GetFolder() / Swim::Platform::PathFromUtf8(path);
				file.Time = std::filesystem::last_write_time(at, code).time_since_epoch().count();
				file.Size = std::filesystem::file_size(at, code);
			}

			const auto old = before.find(name);

			if (old != before.end() && old->second.IsSame(file))
			{
				result.Read.insert(before.extract(old));
				continue;
			}

			std::string error = "it cannot be opened";
			const auto bytes = project.Read(path);
			auto clip = bytes ? Swim::Animation::ReadChannelClip(*bytes, &error) : std::nullopt;

			if (clip)
			{
				file.Clip = std::make_shared<const ChannelClip>(std::move(*clip));
			}
			else
			{
				result.Problems.push_back(path + ": " + error);
				file.Clip = old != before.end() ? old->second.Clip : nullptr;
			}

			result.Changed = true;
			before.erase(name);
			result.Read[name] = std::move(file);
		}

		result.Changed = result.Changed || !before.empty();
		return result;
	}

	void ClipFolder::Begin()
	{
		looked = std::chrono::steady_clock::now();

		if (project)
		{
			reading.Start("Animations", [from = project, under = folder, before = files](const std::atomic<bool>&) { return Read(*from, under, before); });
		}
	}

	void ClipFolder::Join()
	{
		auto made = std::make_shared<Clips>();

		for (const auto& [name, file] : files)
		{
			if (file.Clip)
			{
				(*made)[name] = file.Clip;
			}
		}

		for (const auto& [name, clip] : edited)
		{
			(*made)[name] = clip;
		}

		clips = std::move(made);
	}

	void ClipFolder::Take(Result result)
	{
		if (!result.Changed && clips)
		{
			return;
		}

		files = std::move(result.Read);
		problems = std::move(result.Problems);

		for (const std::string& problem : problems)
		{
			std::cerr << "[Animations] " << problem << '\n';
		}

		Join();
	}

	const std::shared_ptr<const ClipFolder::Clips>& ClipFolder::Get()
	{
		if (!clips)
		{
			reading.IsActive() ? Take(reading.Take()) : Join();
		}

		return clips;
	}

	bool ClipFolder::Update()
	{
		const auto before = clips;

		if (reading.IsReady())
		{
			Take(reading.Take());
		}
		else if (project && !project->GetPack() && !reading.IsActive() && std::chrono::steady_clock::now() - looked > std::chrono::milliseconds(700))
		{
			Begin();
		}

		return clips != before;
	}

	void ClipFolder::Put(const std::string& name, std::shared_ptr<const ChannelClip> clip)
	{
		Get();

		if (clip)
		{
			edited[name] = std::move(clip);
		}
		else
		{
			edited.erase(name);
		}

		Join();
	}

} // namespace Engine
