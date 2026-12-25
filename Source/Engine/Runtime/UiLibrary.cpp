#include "Engine/Runtime/UiLibrary.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <iostream>

namespace Engine
{

	void UiLibrary::SetProject(std::shared_ptr<const ProjectFiles> filesValue, const TypeRegistry* typesValue, SceneContent* contentValue)
	{
		if (files == filesValue && types == typesValue && content == contentValue)
		{
			return;
		}

		files = std::move(filesValue);
		types = typesValue;
		content = contentValue;
		Clear();
	}

	void UiLibrary::Clear()
	{
		prefabs.clear();
		fonts.clear();
		++revision;
	}

	std::shared_ptr<const UiParts> UiLibrary::Get(std::string_view path)
	{
		if (const auto found = prefabs.find(path); found != prefabs.end())
		{
			return found->second;
		}

		std::string error = "no project is open";
		std::shared_ptr<UiParts> read;

		if (files && types)
		{
			if (auto document = files->ReadScene(path, &error))
			{
				UpgradeDocument(*types, *document);
				const auto top = document->GetChildren(0);
				read = std::make_shared<UiParts>(top.empty() ? UiParts() : ReadUiParts(*document, *types, top.front()));
			}
		}

		if (!read)
		{
			std::cerr << "[Ui] " << path << " cannot be read: " << error << '\n';
		}

		return prefabs.emplace(std::string(path), std::move(read)).first->second;
	}

	void UiLibrary::Reload(std::string_view path)
	{
		if (path.empty())
		{
			prefabs.clear();
		}
		else if (const auto found = prefabs.find(path); found != prefabs.end())
		{
			prefabs.erase(found);
		}

		++revision;
	}

	std::shared_ptr<const Swim::Text::FontCollection> UiLibrary::GetFont(std::string_view name)
	{
		if (!render || !render->Ui)
		{
			return nullptr;
		}

		if (fontSerial != GetLookSerial())
		{
			fontSerial = GetLookSerial();
			fonts.clear();
		}

		if (const auto found = fonts.find(name); found != fonts.end())
		{
			return found->second;
		}

		std::shared_ptr<const Swim::Text::FontCollection> font;

		if (const auto* game = types ? types->FindFont(name) : nullptr)
		{
			font = game->Make(*render->Ui);
		}

		if (!font)
		{
			font = name == "Bold" ? render->Ui->GetBoldFonts() : name == "Mono" ? render->Ui->GetMonoFonts() : render->Ui->GetFonts();
		}

		return fonts.emplace(std::string(name), std::move(font)).first->second;
	}

	std::optional<Swim::UI::UiImage> UiLibrary::GetImage(const UiPicture& picture)
	{
		if (!render)
		{
			return std::nullopt;
		}

		Swim::UI::UiImage image;

		if (!picture.Made.empty())
		{
			const auto* game = types ? types->FindPicture(picture.Made) : nullptr;

			if (!game || !render->HasRenderer() || !game->Make(*render, image))
			{
				return std::nullopt;
			}
		}
		else
		{
			const auto file = content && !picture.Image.Path.empty() ? content->GetPicture(picture.Image.Path) : std::nullopt;

			if (!file)
			{
				return std::nullopt;
			}

			image.Texture = file->Texture;
			image.Sampler = file->Sampler;
			image.Size = { static_cast<float>(file->Width), static_cast<float>(file->Height) };
		}

		image.Tint = { image.Tint.R * picture.Tint.r, image.Tint.G * picture.Tint.g, image.Tint.B * picture.Tint.b, image.Tint.A * picture.Tint.a };
		image.Uv = { image.Uv.X + image.Uv.Width * picture.Part.x, image.Uv.Y + image.Uv.Height * picture.Part.y, image.Uv.Width * picture.Part.z,
			image.Uv.Height * picture.Part.w };

		if (picture.Fit != Swim::UI::UiImageFit::Stretch)
		{
			image.Fit = picture.Fit;
		}

		if (picture.Slice != glm::vec4(0.0f))
		{
			image.SliceUv = { picture.Slice.x, picture.Slice.y, picture.Slice.z, picture.Slice.w };
			image.Slice = { picture.SliceSize.x, picture.SliceSize.y, picture.SliceSize.z, picture.SliceSize.w };

			if (image.Fit == Swim::UI::UiImageFit::Stretch)
			{
				image.Size = { 1.0f, 1.0f }; // Its borders fit it to any box: it does not make one as large as the file.
			}
		}

		return image;
	}

	std::uint64_t UiLibrary::GetLookSerial() const
	{
		const std::uint64_t ui = render && render->Ui ? render->Ui->GetSerial() : 0;
		return (ui << 48) ^ ((types ? types->GetRevision() : 0) << 24) ^ revision;
	}

	void UiLibrary::Run(const std::string& command) const
	{
		if (runner)
		{
			runner(command);
		}
	}

} // namespace Engine
