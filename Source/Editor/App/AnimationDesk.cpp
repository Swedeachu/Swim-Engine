#include "Editor/App/AnimationDesk.h"

#include "Editor/App/Editor.h"
#include "Editor/Core/ToolValues.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/SwimEngine.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <numeric>

namespace SwimEditor
{

	using Swim::Animation::ChannelKey;
	using Swim::Animation::ClipChannel;
	using Swim::Animation::ClipEvent;
	using Swim::Animation::ClipSetting;
	using Swim::Animation::KeyEase;
	using Swim::Animation::RigChannel;
	using Swim::Animation::RigSetting;
	using Swim::Platform::KeyCode;
	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Json;
	using Swim::Tooling::ToolError;
	namespace Schema = Swim::Tooling::Schema;

	namespace
	{

		constexpr float RowTall = 21.0f;
		constexpr float KeyReach = 0.004f; // So close to a key it is that key.
		constexpr float KeySize = 6.0f;

		void Diamond(Gui& gui, const Point& at, float size, const Color& color, KeyEase ease)
		{
			// A round one glides, a square one stands still until the next.
			const float radius = ease == KeyEase::Smooth ? size : ease == KeyEase::Linear ? size * 0.4f : 0.0f;
			gui.Fill({ at.X - size, at.Y - size, size * 2, size * 2 }, color, radius);
		}

		// 0.6, not 0.6000000238.
		double Plain(float value) { return std::round(static_cast<double>(value) * 1.0e4) / 1.0e4; }

		// The turn between two frames as an axis times radians.
		glm::vec3 TurnOf(const glm::mat3& from, const glm::mat3& to)
		{
			glm::quat turn = glm::normalize(glm::quat_cast(to) * glm::inverse(glm::quat_cast(from)));
			turn = turn.w < 0.0f ? -turn : turn;
			const glm::vec3 axis(turn.x, turn.y, turn.z);
			const float sine = glm::length(axis);
			return sine < 1.0e-6f ? axis * 2.0f : axis * (2.0f * std::atan2(sine, turn.w) / sine);
		}

		glm::mat3 Straight(const glm::mat4& world)
		{
			glm::mat3 axes(1.0f);

			for (int i = 0; i < 3; ++i)
			{
				const glm::vec3 axis(world[i]);
				axes[i] = glm::length(axis) > 1.0e-6f ? glm::normalize(axis) : axes[i];
			}

			return axes;
		}

		Json SettingJson(const ClipSetting& value)
		{
			if (const float* number = std::get_if<float>(&value))
			{
				return Json(Plain(*number));
			}

			return std::visit([](const auto& held) { return Json(held); }, value);
		}

	} // namespace

	std::string AnimationDesk::GetText(const Engine::ValueObject& fields)
	{
		const Engine::Value* found = Engine::FindField(fields, "Text");
		return found ? found->AsString() : std::string();
	}

	std::string AnimationDesk::MakeNew()
	{
		Clip clip;
		clip.Loop = 1.0f;
		return Swim::Animation::WriteChannelClip(clip);
	}

	bool AnimationDesk::IsOpen() const
	{
		return editor.project && IsClip(editor.shownAsset);
	}

	void AnimationDesk::Opened()
	{
		path = editor.shownAsset.substr(7);
		revision = static_cast<std::uint64_t>(-1);
		text.clear();
		time = from = 0.0f;
		zoom = 1.0f;
		playing = false;
		chosen.clear();
		drag = {};
		joints.clear();
		joint = hoveredJoint = -1;
		gizmo.End();
		editor.settings.Layout.Show(PanelName);
		editor.view = Editor::LookFrom({ 1.8f, 1.4f, -2.7f }, { 0.0f, 0.8f, 0.0f });
		Read();
	}

	void AnimationDesk::Closed()
	{
		if (!IsOpen())
		{
			return;
		}

		if (shownIn && editor.scene)
		{
			editor.plugins.UseAnimationStage(path, [this](const PluginAnimationStage& stage) { stage.Clear(editor.scene); });
		}

		shownIn = nullptr;
		ready = false;
		playing = false;
		joints.clear();
		joint = hoveredJoint = -1;
		gizmo.End();
		editor.settings.Layout.Close(PanelName);
	}

	void AnimationDesk::SceneLeft()
	{
		if (std::exchange(shownIn, nullptr))
		{
			ready = false;
			editor.plugins.UseAnimationStage(path, [](const PluginAnimationStage& stage) { stage.Clear(nullptr); });
		}
	}

	// --- The clip ---------------------------------------------------------------------

	bool AnimationDesk::Read()
	{
		if (!IsOpen())
		{
			return false;
		}

		EditSession& session = editor.session;
		const std::filesystem::path file = editor.project->Resolve(editor.shownAsset);

		// Written by somebody else (a baker, an agent): that is what it is now, unless there is unsaved work here.
		if (editor.seconds > looked + 0.5 || looked > editor.seconds || revision == static_cast<std::uint64_t>(-1))
		{
			looked = editor.seconds;
			std::error_code code;
			const auto now = std::filesystem::last_write_time(file, code);

			if (!code && (now != stamp || text.empty()))
			{
				stamp = now;
				std::ifstream stream(file, std::ios::binary);
				std::string found{ std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };

				if (const auto* edited = session.FindAsset(path); edited && !session.IsDirty() && !session.IsEditing() && GetText(*edited) != found)
				{
					{
						EditScope scope(session, "Changed on Disk");
						Engine::ValueObject fields;
						Engine::SetField(fields, "Text", Engine::Value::MakeString(found));
						session.PutAsset(path, *edited, std::move(fields));
					}

					session.MarkSaved();
				}
				else if (!edited)
				{
					revision = static_cast<std::uint64_t>(-1);
					text = std::move(found);
				}
			}
		}

		if (revision == session.GetRevision())
		{
			return problem.empty();
		}

		if (const auto* edited = session.FindAsset(path))
		{
			text = GetText(*edited);
		}

		revision = session.GetRevision();
		problem.clear();
		std::string error;

		if (auto read = Swim::Animation::ReadChannelClip(std::as_bytes(std::span(text)), &error))
		{
			clip = std::move(*read);
			++version;
			chosen = FindKeys(clip, chosen); // Undone, or changed by somebody else.
		}
		else
		{
			problem = error.empty() ? "It cannot be read." : error;
		}

		return problem.empty();
	}

	const AnimationDesk::Rig& AnimationDesk::GetRig()
	{
		if (const auto* stage = editor.plugins.FindAnimationStage(path))
		{
			return stage->Rig;
		}

		if (!guessed || guessedFor != version)
		{
			guessed = Swim::Animation::GuessRig(clip);
			guessedFor = version;
		}

		return *guessed;
	}

	float AnimationDesk::GetEnd()
	{
		const float length = GetRig().Length;
		return clip.Loop > 0.0f ? 1.0f : length > 0.0f ? length : std::max(clip.GetEnd(), 0.1f);
	}

	void AnimationDesk::Put(Clip next, const std::string& label, const std::string& mergeKey)
	{
		Swim::Animation::TidyChannelClip(next);
		std::string written = Swim::Animation::WriteChannelClip(next);

		if (!problem.empty() || written == text)
		{
			return;
		}

		Engine::ValueObject before;
		Engine::ValueObject after;
		Engine::SetField(before, "Text", Engine::Value::MakeString(text));
		Engine::SetField(after, "Text", Engine::Value::MakeString(written));
		{
			EditScope scope(editor.session, label, mergeKey);
			editor.session.PutAsset(path, before, std::move(after));
		}
		text = std::move(written);
		clip = std::move(next);
		revision = editor.session.GetRevision();
		++version;
	}

	void AnimationDesk::Seal() { editor.session.Seal(); }

	// --- Time ---------------------------------------------------------------------------

	void AnimationDesk::SetTime(float at) { time = std::clamp(at, 0.0f, GetEnd()); }

	void AnimationDesk::Play(bool on)
	{
		if (on && clip.Loop <= 0.0f && time >= GetEnd() - 1.0e-3f)
		{
			time = 0.0f;
		}

		playing = on;
	}

	float AnimationDesk::GetKeyTime() const
	{
		float best = TidyTime(time);
		float away = KeyReach;

		for (const float at : clip.GetTimes())
		{
			if (std::abs(at - time) < away)
			{
				away = std::abs(at - time);
				best = at;
			}
		}

		return best;
	}

	void AnimationDesk::JumpToKey(int direction)
	{
		const std::vector<float> times = clip.GetTimes();
		std::optional<float> next;

		for (const float at : times)
		{
			if (direction > 0 ? at > time + KeyReach && !next : at < time - KeyReach)
			{
				next = at;
			}
		}

		Play(false);
		SetTime(next.value_or(direction > 0 ? GetEnd() : 0.0f));
	}

	void AnimationDesk::Update(double seconds)
	{
		if (!IsOpen() || !Read() || editor.playing)
		{
			return;
		}

		const PluginAnimationStage* stage = editor.plugins.FindAnimationStage(path);

		if (playing)
		{
			const float end = GetEnd();
			const float unit = clip.Loop > 0.0f ? clip.Loop : stage ? stage->UnitSeconds : 1.0f;
			time += static_cast<float>(std::min(seconds, 0.1)) * speed / std::max(unit, 0.01f);

			if (time >= end)
			{
				time = repeats ? std::fmod(time, end) : end;
				playing = repeats;
			}
		}

		if (!stage || !editor.scene)
		{
			ready = false;
			joints.clear();
			return;
		}

		character = std::clamp(character, 0, static_cast<int>(stage->Characters.size()) - 1);
		editor.plugins.UseAnimationStage(path,
			[this](const PluginAnimationStage& used)
			{
				ready = used.Show(*editor.scene, character, clip, time);
				shownIn = editor.scene;
			});
		joints = GetJoints(clip);
		joint = joint < static_cast<int>(joints.size()) ? joint : -1;
	}

	// --- Changes -----------------------------------------------------------------------

	void AnimationDesk::SetValue(const std::string& channel, float value)
	{
		Clip next = clip;
		const float at = GetKeyTime();
		Swim::Animation::SetChannelKey(next, GetRig(), channel, at, value);
		Play(false);
		SetTime(at);
		Put(std::move(next), "Set " + channel, "animation " + channel);
	}

	void AnimationDesk::DeleteKeys(const Keys& keys, const std::string& label)
	{
		Clip next = SwimEditor::DeleteKeys(clip, keys).Clip;
		chosen.clear();
		Put(std::move(next), label);
		Seal();
	}

	void AnimationDesk::MoveKeys(float by)
	{
		ClipChange change = SwimEditor::MoveKeys(drag.Before, GetRig(), drag.Chosen, by);
		chosen = std::move(change.Chosen);
		Put(std::move(change.Clip), "Move Keys", "animation keys");
	}

	void AnimationDesk::KeyAll()
	{
		Clip next = clip;
		const float at = GetKeyTime();
		const Rig rig = GetRig();

		for (const RigChannel& channel : rig.Channels)
		{
			if (const ClipChannel* found = clip.Find(channel.Name); found && found->Keys.size() > 1)
			{
				Swim::Animation::SetChannelKey(next, rig, channel.Name, at, TidyValue(channel, Swim::Animation::SampleRig(clip, channel, time)));
			}
		}

		Put(std::move(next), "Key the Pose");
		Seal();
	}

	void AnimationDesk::CopyKeys()
	{
		copiedKeys = SwimEditor::CopyKeys(clip, chosen);
		pose.clear(); // Ctrl+V is for what was copied last.
	}

	void AnimationDesk::PasteKeys(const std::string& into)
	{
		CopiedKeys keys = copiedKeys;

		// From a clip of something else: only what this one has as well.
		if (editor.plugins.FindAnimationStage(path) && into.empty())
		{
			std::erase_if(keys, [&](const auto& key) { return !GetRig().Find(key.first); });
		}

		ClipChange change = SwimEditor::PasteKeys(clip, GetRig(), keys, GetKeyTime(), into);
		change.LeftOut += static_cast<int>(copiedKeys.size() - keys.size());

		if (change.LeftOut > 0)
		{
			editor.Say(std::to_string(change.LeftOut) + " of " + std::to_string(copiedKeys.size()) + " keys had no place in this animation.");
		}

		Play(false);

		if (!change.Chosen.empty())
		{
			chosen = std::move(change.Chosen);
			Put(std::move(change.Clip), "Paste Keys");
			Seal();
		}
	}

	void AnimationDesk::CopyPose()
	{
		pose = SwimEditor::CopyPose(clip, GetRig(), time);
		copiedKeys.clear();
	}

	void AnimationDesk::PastePose(bool mirrored)
	{
		if (pose.empty())
		{
			return;
		}

		const float at = GetKeyTime();
		Play(false);
		SetTime(at);
		Put(SwimEditor::PastePose(clip, GetRig(), pose, at, mirrored), mirrored ? "Paste Pose Mirrored" : "Paste Pose");
		Seal();
	}

	// --- The panel ---------------------------------------------------------------------

	void AnimationDesk::Tools(Rect bar)
	{
		Gui& gui = editor.gui;
		const PluginAnimationStage* stage = editor.plugins.FindAnimationStage(path);
		const auto icon = [&](const char* name, Icon symbol, const char* tip, bool on = false)
		{
			const bool hit = gui.IconButton(name, symbol, bar.CutLeft(24), tip, on);
			bar.CutLeft(2);
			return hit;
		};
		const auto word = [&](const char* label, const char* tip, bool enabled = true)
		{
			const Rect place = bar.CutLeft(gui.MeasureText(label) + 16.0f);
			bar.CutLeft(4);
			const bool hit = gui.Button(label, place, enabled);
			gui.Tooltip(place, tip);
			return hit;
		};
		const auto number = [&](const char* name, const char* label, float width, double value, const Gui::NumberOptions& options)
		{
			gui.Text(label, bar.CutLeft(gui.MeasureText(label) + 6.0f), Style::TextDim);
			std::optional<double> changed;

			if (gui.Number(name, bar.CutLeft(width), value, options).Changed)
			{
				changed = value;
			}

			bar.CutLeft(8);
			return changed;
		};

		if (icon("Start", Icon::Back, "To the start (Home)"))
		{
			SetTime(0.0f);
		}

		if (icon("Before", Icon::ChevronUp, "To the key before (Up)"))
		{
			JumpToKey(-1);
		}

		if (icon("Play", playing ? Icon::Pause : Icon::Play, "Play or hold (Space)", playing))
		{
			Play(!playing);
		}

		if (icon("Next", Icon::ChevronDown, "To the next key (Down)"))
		{
			JumpToKey(1);
		}

		if (icon("Repeat", Icon::Refresh, "Begin again at the end", repeats))
		{
			repeats = !repeats;
		}

		bar.CutLeft(6);

		if (const auto at = number("Time", "Time", 62, time, { .Min = 0.0, .Max = GetEnd(), .Step = 0.005 }))
		{
			Play(false);
			SetTime(static_cast<float>(*at));
		}

		if (const auto fast = number("Speed", "Speed", 50, speed, { .Min = 0.05, .Max = 4.0, .Step = 0.01 }))
		{
			speed = static_cast<float>(*fast);
		}

		if (stage)
		{
			gui.Text("Character", bar.CutLeft(gui.MeasureText("Character") + 6.0f), Style::TextDim);
			std::string who = stage->Characters[static_cast<std::size_t>(std::clamp(character, 0, static_cast<int>(stage->Characters.size()) - 1))];

			if (gui.Combo("Character", bar.CutLeft(140), who, stage->Characters))
			{
				character = static_cast<int>(std::find(stage->Characters.begin(), stage->Characters.end(), who) - stage->Characters.begin());
			}

			bar.CutLeft(10);
		}

		if (word("Key Pose", "A key here for every channel that has keys"))
		{
			KeyAll();
		}

		if (word("Copy Pose", "All values at this time, for another time or another clip"))
		{
			CopyPose();
		}

		if (word("Paste Pose", "The copied values as keys at this time", !pose.empty()))
		{
			PastePose(false);
		}

		if (word("Paste Mirrored", "The copied values, left for right", !pose.empty()))
		{
			PastePose(true);
		}

		if (word("Mirror Clip", "Left for right in the whole clip"))
		{
			chosen.clear();
			Put(Swim::Animation::MirrorClip(clip, GetRig()), "Mirror Clip");
			Seal();
		}
	}

	void AnimationDesk::Ruler(const Rect& area)
	{
		Gui& gui = editor.gui;
		gui.Fill(area, Style::Header);
		gui.PushClip(area);
		const Interaction it = gui.Interact("Ruler", area);

		if (it.Held)
		{
			Play(false);
			const float at = lane.At(gui.GetMouse().X);
			const std::vector<float> times = clip.GetTimes();
			const auto close = std::min_element(times.begin(), times.end(), [at](float a, float b) { return std::abs(a - at) < std::abs(b - at); });
			SetTime(close != times.end() && !gui.IsAlt() && std::abs(*close - at) * lane.Scale < 5.0f ? *close : std::round(at * 100.0f) / 100.0f);
		}

		float step = 0.01f;

		for (const float wider : { 0.02f, 0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f })
		{
			step = step * lane.Scale < 44.0f ? wider : step;
		}

		for (int i = std::max(0, static_cast<int>(lane.From / step)); lane.X(static_cast<float>(i) * step) < area.Right(); ++i)
		{
			const float x = lane.X(static_cast<float>(i) * step);
			char number[24];
			std::snprintf(number, sizeof(number), "%g", static_cast<double>(static_cast<float>(i) * step));
			gui.Fill({ x, area.Bottom() - 5, 1, 5 }, Style::TextFaint);
			gui.Text(number, { x + 3, area.Y, 44, area.H }, Style::TextDim, Align::Left, Style::SmallSize);
		}

		if (clip.Loop <= 0.0f)
		{
			for (const auto& mark : GetRig().Marks)
			{
				gui.Text(mark.Name, { lane.X(mark.At) + 24, area.Y, 90, area.H }, Style::Warning, Align::Left, Style::SmallSize);
			}
		}

		gui.PopClip();
	}

	void AnimationDesk::KeyMarks(const Rect& row, const std::string& name, const std::vector<std::string>& channels, bool summary)
	{
		Gui& gui = editor.gui;
		std::map<float, KeyEase> times;

		for (const std::string& channel : channels)
		{
			if (const ClipChannel* found = clip.Find(channel))
			{
				for (const ChannelKey& key : found->Keys)
				{
					times.try_emplace(key.At, key.Ease);
				}
			}
		}

		const float middle = row.Y + row.H * 0.5f;
		std::optional<Point> last;

		for (const auto& [at, ease] : times)
		{
			const Point place{ lane.X(at), middle };
			Keys here;

			for (const std::string& channel : channels)
			{
				const ClipChannel* found = clip.Find(channel);

				if (found && std::any_of(found->Keys.begin(), found->Keys.end(), [at = at](const ChannelKey& key) { return key.At == at; }))
				{
					here.insert({ channel, at });
				}
			}

			const auto count = std::count_if(here.begin(), here.end(), [this](const KeyRef& key) { return chosen.contains(key); });
			const bool all = count == static_cast<std::ptrdiff_t>(here.size());

			if (last && !summary)
			{
				gui.Fill({ last->X, middle - 0.5f, place.X - last->X, 1 }, Style::BorderStrong);
			}

			last = place;
			const Rect grip{ place.X - KeySize - 1, middle - KeySize - 2, KeySize * 2 + 2, KeySize * 2 + 4 };
			const Interaction it = gui.Interact(name + "@" + std::to_string(at), grip);
			const float size = summary ? 3.5f : 4.5f;
			Diamond(gui, place, it.Hovered ? size + 1.0f : size, all ? Style::AccentBright : count > 0 ? Style::Accent : summary ? Style::TextDim : Style::Text, ease);

			if (!summary)
			{
				for (const KeyRef& key : here)
				{
					marks.emplace_back(key, place);
				}
			}

			if (it.Pressed && drag.What == Drag::Kind::None)
			{
				if (gui.IsShift() || gui.IsControl())
				{
					for (const KeyRef& key : here)
					{
						all ? void(chosen.erase(key)) : void(chosen.insert(key));
					}
				}
				else if (!all)
				{
					chosen = here;
				}

				drag = { .What = Drag::Kind::Keys, .From = gui.GetMouse(), .At = at, .Before = clip, .Chosen = chosen };
			}

			if (it.RightClicked)
			{
				if (!all)
				{
					chosen = here;
				}

				gui.OpenPopup("KeyMenu", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
			}
		}

		const Interaction it = gui.Interact(name + " Row", row);

		if (!summary && gui.IsHovered(row))
		{
			lineUnder = name;
		}

		if (it.RightClicked && !summary)
		{
			menuAt = { name, std::clamp(std::round(lane.At(gui.GetMouse().X) * 100.0f) / 100.0f, 0.0f, GetEnd()) };
			gui.OpenPopup("LineMenu", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
		}

		if (it.DoubleClicked)
		{
			// A key where it was struck, with the value it has there anyway.
			const Rig rig = GetRig();
			const float at = std::clamp(std::round(lane.At(gui.GetMouse().X) * 100.0f) / 100.0f, 0.0f, GetEnd());
			Clip next = clip;
			chosen.clear();

			for (const std::string& channel : channels)
			{
				const RigChannel* known = rig.Find(channel);

				if (known && (!summary || clip.Find(channel)))
				{
					Swim::Animation::SetChannelKey(next, rig, channel, at, TidyValue(*known, Swim::Animation::SampleRig(clip, *known, at)));
					chosen.insert({ channel, at });
				}
			}

			SetTime(at);
			Put(std::move(next), "Add Key");
			Seal();
		}
		else if (it.Pressed && drag.What == Drag::Kind::None)
		{
			drag = { .What = Drag::Kind::Box, .From = gui.GetMouse(), .Before = {}, .Chosen = gui.IsShift() || gui.IsControl() ? chosen : Keys() };
			chosen = drag.Chosen;
		}
	}

	void AnimationDesk::SettingRows(const std::function<std::optional<std::pair<Rect, Rect>>()>& row)
	{
		Gui& gui = editor.gui;
		const Rig& rig = GetRig();
		Clip next = clip;
		std::string label;
		bool over = false;
		const auto named = [&](Rect& place, const std::string& name, const std::string& tip)
		{
			const Rect at = place.CutLeft(place.W * 0.42f);
			gui.Text(name, at.Inset(8, 0), Style::Text);

			if (!tip.empty())
			{
				gui.Tooltip(at, tip);
			}
		};
		const auto number = [&](Rect place, const std::string& name, const std::string& tip, float value, const Gui::NumberOptions& options, const auto& set)
		{
			named(place, name, tip);
			double edited = value;
			const EditResult result = gui.Number(name, place.Inset(2, 1), edited, options);

			if (result.Changed)
			{
				set(static_cast<float>(edited));
				label = "Set " + name;
			}

			over = over || result.Committed;
		};

		if (const auto place = row())
		{
			number(place->first, "Loop", "Seconds for once round. 0: it is played once.", clip.Loop, { .Min = 0.0, .Max = 60.0, .Step = 0.01 }, [&](float value) { next.Loop = value; });
		}

		if (const auto place = row())
		{
			number(place->first, "Blend", "Seconds from whatever was before into it.", clip.Blend, { .Min = 0.0, .Max = 5.0, .Step = 0.005 }, [&](float value) { next.Blend = value; });
		}

		std::vector<RigSetting> settings = rig.Settings;

		for (const auto& [name, value] : clip.Settings)
		{
			if (std::none_of(settings.begin(), settings.end(), [&](const RigSetting& one) { return one.Name == name; }))
			{
				settings.push_back({ name, value, {}, {} });
			}
		}

		for (const RigSetting& setting : settings)
		{
			auto place = row();

			if (!place)
			{
				continue;
			}

			const auto found = clip.Settings.find(setting.Name);
			const ClipSetting value = found == clip.Settings.end() || found->second.index() != setting.Rest.index() ? setting.Rest : found->second;

			if (const float* held = std::get_if<float>(&value))
			{
				number(place->first, setting.Name, setting.Tooltip, *held, { .Step = 0.01 }, [&](float edited) { next.Settings.insert_or_assign(setting.Name, edited); });
				continue;
			}

			named(place->first, setting.Name, setting.Tooltip);

			if (const bool* flag = std::get_if<bool>(&value))
			{
				bool edited = *flag;

				if (gui.Checkbox(setting.Name, Rect{ place->first.X + 2, place->first.Y + 2, 17, 17 }, edited))
				{
					next.Settings.insert_or_assign(setting.Name, edited);
					label = "Set " + setting.Name;
					over = true;
				}
			}
			else
			{
				std::string edited = std::get<std::string>(value);
				const bool changed = setting.Choices.empty() ? gui.TextField(setting.Name, place->first.Inset(2, 1), edited).Changed
															 : gui.Combo(setting.Name, place->first.Inset(2, 1), edited, setting.Choices);

				if (changed)
				{
					next.Settings.insert_or_assign(setting.Name, edited);
					label = "Set " + setting.Name;
					over = true;
				}
			}
		}

		// Rows keep their event while one is being changed, though it may pass another.
		if (eventRows.size() != clip.Events.size() || (!gui.IsMouseDown() && !gui.WantsText()))
		{
			eventRows.resize(clip.Events.size());
			std::iota(eventRows.begin(), eventRows.end(), std::size_t{ 0 });
		}

		for (std::size_t i = 0; i < clip.Events.size(); ++i)
		{
			const auto place = row();

			if (!place)
			{
				continue;
			}

			const ClipEvent& event = clip.Events[eventRows[i]];
			gui.PushId("Event" + std::to_string(i));
			Rect left = place->first;
			gui.Text("Event", left.CutLeft(58).Inset(8, 0), Style::TextDim);
			const bool deleted = gui.IconButton("Delete", Icon::Trash, left.CutRight(21), "Delete this event");
			double at = event.At;
			double value = event.Value;
			std::string name = event.Name;
			const EditResult valued = gui.Number("Value", left.CutRight(48).Inset(2, 1), value, { .Step = 0.01 });
			EditResult timed = gui.Number("Time", left.CutRight(56).Inset(2, 1), at, { .Min = 0.0, .Max = GetEnd(), .Step = 0.005 });
			const EditResult texted = gui.TextField("Name", left.Inset(2, 1), name);
			const float x = lane.X(event.At);
			gui.PushClip({ lane.Area.X, place->second.Y, lane.Area.W, place->second.H });
			const Interaction mark = gui.Interact("Mark", { x - 5, place->second.Y, 10, place->second.H });
			gui.Fill({ x - 1, place->second.Y + 3, mark.Hovered ? 3.0f : 2.0f, place->second.H - 6 }, Style::Good);
			gui.Text(event.Name, { x + 6, place->second.Y, 160, place->second.H }, Style::Good, Align::Left, Style::SmallSize);
			gui.PopClip();

			if (mark.Dragging)
			{
				at = std::clamp(std::round(lane.At(gui.GetMouse().X) * 100.0f) / 100.0f, 0.0f, GetEnd());
				timed.Changed = timed.Changed || static_cast<float>(at) != event.At;
			}

			over = over || valued.Committed || timed.Committed || texted.Committed || mark.Released;

			if (label.empty() && deleted)
			{
				next.Events.erase(next.Events.begin() + static_cast<std::ptrdiff_t>(eventRows[i]));
				label = "Delete Event";
				over = true;
			}
			else if (label.empty() && (valued.Changed || timed.Changed || texted.Changed))
			{
				ChangeEvent(next, eventRows, i, { static_cast<float>(at), name, static_cast<float>(value) });
				label = "Change Event";
			}

			gui.PopId();
		}

		// Without a plugin nobody knows what channels there are but the clip.
		if (!editor.plugins.FindAnimationStage(path))
		{
			if (const auto place = row())
			{
				const EditResult result = gui.TextField("New Channel", place->first.Inset(8, 1), newChannel, "New channel: a name, then Enter");

				if (result.Committed && gui.KeyPressed(KeyCode::Enter) && !newChannel.empty() && !clip.Find(newChannel))
				{
					Swim::Animation::SetChannelKey(next, rig, newChannel, GetKeyTime(), 0.0f);
					label = "Add Channel";
					over = true;
					newChannel.clear();
				}
			}
		}

		if (const auto place = row(); place && gui.Button("Add Event Here", place->first.Inset(8, 1)))
		{
			next.Events.push_back({ GetKeyTime(), "Event", 0.0f });
			label = "Add Event";
			over = true;
		}

		if (!label.empty())
		{
			Put(std::move(next), label, "animation " + label);
		}

		if (over)
		{
			Seal();
		}
	}

	void AnimationDesk::Shortcuts()
	{
		Gui& gui = editor.gui;
		const bool here = editor.activePanel == PanelName;

		if (editor.navigation != 0 || gui.WantsText() || (!here && editor.activePanel != "Scene"))
		{
			return;
		}

		if (gui.Shortcut(KeyCode::Space))
		{
			Play(!playing);
		}

		if (gui.Shortcut(KeyCode::Delete) && !chosen.empty())
		{
			DeleteKeys(chosen, "Delete Keys");
		}

		if (gui.Shortcut(KeyCode::C, true))
		{
			chosen.empty() ? CopyPose() : CopyKeys();
		}

		if (gui.Shortcut(KeyCode::X, true) && !chosen.empty())
		{
			CopyKeys();
			DeleteKeys(chosen, "Cut Keys");
		}

		if (gui.Shortcut(KeyCode::V, true))
		{
			copiedKeys.empty() ? PastePose(false) : PasteKeys(lineUnder);
		}

		if (gui.Shortcut(KeyCode::A, true))
		{
			for (const ClipChannel& channel : clip.Channels)
			{
				for (const ChannelKey& key : channel.Keys)
				{
					chosen.insert({ channel.Name, key.At });
				}
			}
		}

		if (gui.Shortcut(KeyCode::Home))
		{
			SetTime(0.0f);
		}

		if (gui.Shortcut(KeyCode::Up))
		{
			JumpToKey(-1);
		}

		if (gui.Shortcut(KeyCode::Down))
		{
			JumpToKey(1);
		}

		if (!gui.IsMouseDown() && (!chosen.empty() || joint >= 0) && gui.Shortcut(KeyCode::Escape))
		{
			chosen.empty() ? void(joint = -1) : chosen.clear();
		}
	}

	void AnimationDesk::Panel(Rect area)
	{
		Gui& gui = editor.gui;

		if (!IsOpen())
		{
			gui.TextBlock("A double click on an animation (.swimanim) in the assets opens it here.", area.Inset(14, 12), Style::TextDim);
			return;
		}

		if (!Read())
		{
			gui.TextBlock("This animation cannot be shown: " + problem, area.Inset(14, 12), Style::Danger);
			return;
		}

		Shortcuts();
		Tools(area.CutTop(28).Inset(6, 4));
		const float leftWidth = std::clamp(area.W * 0.36f, 230.0f, 400.0f);
		Rect head = area.CutTop(22);
		gui.LiveTextField("Filter", head.CutLeft(leftWidth).Inset(4, 1), filter, "Filter channels", Icon::Search);
		lane.Area = { area.X + leftWidth, head.Y, area.W - leftWidth - 12.0f, head.H + area.H };
		const Rect lanes{ lane.Area.X, area.Y, lane.Area.W, area.H };

		if (gui.IsHovered(lane.Area) && gui.GetWheel() != 0.0f && (gui.IsControl() || gui.IsShift()))
		{
			const float under = lane.At(gui.GetMouse().X);
			const float room = std::max(lane.Area.W - 30.0f, 50.0f);

			if (gui.IsControl())
			{
				zoom = std::clamp(zoom * std::pow(1.2f, gui.GetWheel()), 1.0f, 60.0f);
				from = under - (gui.GetMouse().X - lane.Area.X - 8.0f) / (room / GetEnd() * zoom);
			}
			else
			{
				from -= gui.GetWheel() * 60.0f / lane.Scale;
			}

			gui.EatWheel();
		}

		lane.Scale = std::max(lane.Area.W - 30.0f, 50.0f) / GetEnd() * zoom;
		from = std::clamp(from, 0.0f, GetEnd() * (1.0f - 1.0f / zoom));
		lane.From = from;
		Ruler({ lane.Area.X, head.Y, lane.Area.W, head.H });

		// --- The rows
		const Rig rig = GetRig();
		marks.clear();
		lineUnder.clear();
		const float& before = gui.State("Tall", 400.0f);
		Rect rows = gui.BeginScroll("Rows", area, before);
		const float top = rows.Y;
		float y = rows.Y;
		const auto row = [&]() -> std::optional<std::pair<Rect, Rect>>
		{
			const Rect whole{ rows.X, y, area.W - 12.0f, RowTall };
			y += RowTall;

			if (whole.Bottom() < area.Y || whole.Y > area.Bottom())
			{
				return std::nullopt;
			}

			gui.Fill({ whole.X, whole.Bottom() - 1, whole.W, 1 }, Style::Header);
			return std::pair{ Rect{ whole.X, whole.Y, leftWidth - 6.0f, whole.H }, Rect{ lane.Area.X, whole.Y, lane.Area.W, whole.H } };
		};
		const auto low = [](std::string word)
		{
			std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return word;
		};
		const std::string wanted = low(filter);
		const auto fold = [&](const std::string& name, const std::vector<std::string>& channels) -> bool
		{
			const bool open = unfolded.contains(name) || (!wanted.empty() && name != "Clip");
			const auto place = row();

			if (place)
			{
				gui.Fill({ place->first.X, place->first.Y, area.W - 12.0f, RowTall - 1 }, WithAlpha(Style::Header, 0.9f));
				gui.PushClip(lanes);
				KeyMarks(place->second, name, channels, true);
				gui.PopClip();
				const Interaction it = gui.Interact(name, place->first);
				gui.DrawIcon(open ? Icon::ChevronDown : Icon::ChevronRight, { place->first.X + 2, place->first.Y, 18, RowTall }, Style::TextDim, 14.0f);
				gui.Text(name, { place->first.X + 22, place->first.Y, place->first.W - 22, RowTall }, it.Hovered ? Style::TextStrong : Style::Text, Align::Left, Style::FontSize,
					Font::Bold);

				if (it.Clicked)
				{
					open ? void(unfolded.erase(name)) : void(unfolded.insert(name));
				}
			}

			return open;
		};

		if (wanted.empty())
		{
			std::vector<std::string> all;

			for (const ClipChannel& channel : clip.Channels)
			{
				all.push_back(channel.Name);
			}

			if (fold("Clip", all))
			{
				gui.PushId("Settings");
				SettingRows(row);
				gui.PopId();
			}
		}

		for (const std::string& group : rig.GetGroups())
		{
			std::vector<const RigChannel*> members;
			std::vector<std::string> names;

			for (const RigChannel& channel : rig.Channels)
			{
				if (channel.Group == group && (wanted.empty() || low(channel.Name).find(wanted) != std::string::npos))
				{
					members.push_back(&channel);
					names.push_back(channel.Name);
				}
			}

			if (members.empty() || !fold(group, names))
			{
				continue;
			}

			for (const RigChannel* channel : members)
			{
				auto place = row();

				if (!place)
				{
					continue;
				}

				const ClipChannel* found = clip.Find(channel->Name);
				const float at = GetKeyTime();
				const bool keyed = found && std::any_of(found->Keys.begin(), found->Keys.end(), [at](const ChannelKey& key) { return key.At == at; });
				gui.PushId(channel->Name);
				Rect& left = place->first;
				const Rect label = left.CutLeft(left.W * 0.38f);
				gui.Text(channel->Label, { label.X + 22, label.Y, label.W - 22, label.H }, found ? Style::Text : Style::TextDim);

				if (!channel->Tooltip.empty())
				{
					gui.Tooltip(label, channel->Tooltip);
				}

				const Rect dot = left.CutRight(20);
				const Interaction toggle = gui.Interact("Key", dot);
				Diamond(gui, { dot.X + 10, dot.Y + RowTall * 0.5f }, 4.0f, keyed ? Style::Accent : toggle.Hovered ? Style::Text : Style::TextFaint, KeyEase::Linear);
				gui.Tooltip(dot, keyed ? "Delete the key at this time" : "A key at this time");
				double value = Swim::Animation::SampleRig(clip, *channel, time);
				const Gui::NumberOptions options{ .Min = std::min<double>(channel->Least, value), .Max = std::max<double>(channel->Most, value), .Step = channel->Step * 0.5, .Slider = true };
				const EditResult edited = gui.Number("Value", left.Inset(2, 1), value, options);
				gui.PopId();

				if (toggle.Clicked && keyed)
				{
					DeleteKeys({ { channel->Name, at } }, "Delete Key");
				}
				else if (toggle.Clicked || edited.Changed)
				{
					SetValue(channel->Name, edited.Changed ? static_cast<float>(value) : TidyValue(*channel, static_cast<float>(value)));
				}

				if (toggle.Clicked || edited.Committed)
				{
					Seal();
				}

				gui.PushClip(lanes);
				KeyMarks(place->second, channel->Name, { channel->Name }, false);
				gui.PopClip();
			}
		}

		const std::array eases{ std::pair{ "Smooth", KeyEase::Smooth }, std::pair{ "Linear", KeyEase::Linear }, std::pair{ "Hold", KeyEase::Hold } };
		std::vector<Gui::MenuItem> items;

		for (const auto& [name, ease] : eases)
		{
			items.push_back({ .Label = name,
				.Action = [this, ease = ease]
				{
					Clip next = clip;

					for (ClipChannel& channel : next.Channels)
					{
						for (ChannelKey& key : channel.Keys)
						{
							key.Ease = chosen.contains({ channel.Name, key.At }) ? ease : key.Ease;
						}
					}

					Put(std::move(next), "Change Keys");
					Seal();
				} });
		}

		items.push_back({});
		items.push_back({ .Label = "Copy", .Keys = "Ctrl+C", .Action = [this] { CopyKeys(); } });
		items.push_back({ .Label = "Delete", .Keys = "Delete", .Symbol = Icon::Trash, .Action = [this] { DeleteKeys(chosen, "Delete Keys"); } });
		gui.Menu("KeyMenu", items);
		const std::array<Gui::MenuItem, 1> line{ { { .Label = "Paste Here",
			.Enabled = !copiedKeys.empty(),
			.Action = [this]
			{
				SetTime(menuAt.second);
				PasteKeys(menuAt.first);
			} } } };
		gui.Menu("LineMenu", line);
		gui.EndScroll(y - top);
		gui.State("Tall", 400.0f) = y - top;

		// --- What is being dragged, however the rows change under it
		const Point mouse = gui.GetMouse();
		drag.Moved = drag.Moved || std::hypot(mouse.X - drag.From.X, mouse.Y - drag.From.Y) > 3.0f;

		if (drag.What == Drag::Kind::Keys && drag.Moved)
		{
			if (gui.KeyPressed(KeyCode::Escape))
			{
				chosen = drag.Chosen;
				drag = {};
				editor.session.Abandon("animation keys");
				revision = static_cast<std::uint64_t>(-1);
			}
			else
			{
				// The key that was taken goes to whole hundredths, or to where the time stands.
				float to = drag.At + (mouse.X - drag.From.X) / lane.Scale;
				to = std::abs(to - time) * lane.Scale < 5.0f ? time : gui.IsAlt() ? to : std::round(to * 100.0f) / 100.0f;
				MoveKeys(to - drag.At);
			}
		}
		else if (drag.What == Drag::Kind::Box && drag.Moved)
		{
			const Rect box{ std::min(drag.From.X, mouse.X), std::min(drag.From.Y, mouse.Y), std::abs(mouse.X - drag.From.X), std::abs(mouse.Y - drag.From.Y) };
			chosen = drag.Chosen;

			for (const auto& [key, place] : marks)
			{
				if (box.Contains(place))
				{
					chosen.insert(key);
				}
			}

			gui.PushClip(lanes);
			gui.Box(box, WithAlpha(Style::Accent, 0.14f), Style::Accent);
			gui.PopClip();
		}

		if (!gui.IsMouseDown() && drag.What != Drag::Kind::None)
		{
			if (!drag.Moved)
			{
				Play(false);
				SetTime(drag.What == Drag::Kind::Keys ? drag.At : std::round(lane.At(mouse.X) * 100.0f) / 100.0f);
			}

			if (drag.What == Drag::Kind::Keys)
			{
				Seal();
			}

			drag = {};
		}

		// --- Marks, and the time that is shown
		gui.PushClip(lane.Area);

		if (clip.Loop <= 0.0f)
		{
			for (const auto& mark : rig.Marks)
			{
				gui.Fill({ lane.X(mark.At), head.Y, 1, lane.Area.H }, WithAlpha(Style::Warning, 0.35f));
			}
		}

		const float now = lane.X(time);
		gui.Fill({ now - 0.5f, head.Y, 1.5f, lane.Area.H }, Style::Accent);
		gui.Fill({ now - 4, head.Bottom() - 8, 9, 8 }, Style::Accent, 2.0f);
		gui.PopClip();
	}

	// --- The figure in the view --------------------------------------------------------

	std::vector<PluginJoint> AnimationDesk::GetJoints(const Clip& of) const
	{
		std::vector<PluginJoint> found;
		editor.plugins.UseAnimationStage(path, [&](const PluginAnimationStage& stage) { found = stage.GetJoints(character, of, time); });
		return found;
	}

	Tool AnimationDesk::GetJointTool() const { return editor.tool == Tool::Move ? Tool::Move : Tool::Rotate; }

	std::optional<Gizmo::Frame> AnimationDesk::GetJointFrame() const
	{
		if (joint < 0 || joint >= static_cast<int>(joints.size()) || playing)
		{
			return std::nullopt;
		}

		const glm::mat4& world = joints[static_cast<std::size_t>(joint)].World;
		return Gizmo::Frame{ glm::vec3(world[3]), editor.worldAxes && GetJointTool() == Tool::Move ? glm::mat3(1.0f) : Straight(world) };
	}

	std::optional<glm::vec3> AnimationDesk::FindJoint(std::string_view name) const
	{
		const auto found = std::find_if(joints.begin(), joints.end(), [name](const PluginJoint& one) { return one.Name == name; });
		return found == joints.end() ? std::nullopt : std::optional(glm::vec3(found->World[3]));
	}

	std::string AnimationDesk::GetValue(const std::vector<std::string>& what) const
	{
		const auto number = [](float value)
		{
			char written[24];
			std::snprintf(written, sizeof(written), "%.4g", static_cast<double>(value));
			return std::string(written);
		};
		const std::string& key = what.at(0);

		if (key == "keys")
		{
			std::string all;

			if (const ClipChannel* channel = clip.Find(what.at(1)))
			{
				for (const ChannelKey& one : channel->Keys)
				{
					all += (all.empty() ? "" : ",") + number(one.At) + ":" + number(one.Value) + (one.Ease == KeyEase::Smooth ? "" : one.Ease == KeyEase::Linear ? "L" : "H");
				}
			}

			return all.empty() ? "none" : all;
		}

		if (key == "events")
		{
			std::string all;

			for (const ClipEvent& one : clip.Events)
			{
				all += (all.empty() ? "" : ",") + number(one.At) + ":" + one.Name + ":" + number(one.Value);
			}

			return all.empty() ? "none" : all;
		}

		if (key == "text")
		{
			return std::to_string(std::hash<std::string>()(text)); // The same for the same clip.
		}

		return key == "time" ? number(time)
			: key == "playing" ? std::string(playing ? "true" : "false")
			: key == "chosen"  ? std::to_string(chosen.size())
			: key == "joint"   ? joint < 0 ? std::string("none") : joints[static_cast<std::size_t>(joint)].Name
							   : "unknown";
	}

	bool AnimationDesk::UseView(const Interaction& it)
	{
		if (!IsOpen() || editor.playing)
		{
			return false;
		}

		Gui& gui = editor.gui;
		const Point mouse = gui.GetMouse();
		const Point pixel = editor.ToView(mouse);
		const auto view = editor.GetOverlayView();

		if (gizmo.IsDragging())
		{
			if (gui.KeyPressed(KeyCode::Escape))
			{
				gizmo.End();
				editor.session.Abandon("animation joint");
				revision = static_cast<std::uint64_t>(-1);
				return true;
			}

			Gizmo::Snapping snapping;
			snapping.Angle = editor.settings.SnapOn != gui.IsControl() ? 5.0f : 0.0f;
			DragJoint(gizmo.Drag(view, pixel.X, pixel.Y, snapping));

			if (it.Released || !gui.IsMouseDown())
			{
				gizmo.End();
				Seal();
			}

			return true;
		}

		if (gui.IsAlt())
		{
			return false; // Orbiting.
		}

		const bool free = gui.IsHovered(editor.sceneArea);
		const auto frame = GetJointFrame();
		hoveredJoint = -1;
		gizmo.ClearHover();

		if (free && !(frame && gizmo.Hover(view, *frame, GetJointTool(), pixel.X, pixel.Y)))
		{
			float nearest = 11.0f;

			for (std::size_t i = 0; i < joints.size(); ++i)
			{
				bool visible = false;
				const Point place = editor.Project(glm::vec3(joints[i].World[3]), visible);

				if (const float away = std::hypot(place.X - mouse.X, place.Y - mouse.Y); visible && !joints[i].Channels.empty() && away < nearest)
				{
					nearest = away;
					hoveredJoint = static_cast<int>(i);
				}
			}

			if (hoveredJoint >= 0)
			{
				const std::string& name = joints[static_cast<std::size_t>(hoveredJoint)].Name;
				const Rect tag{ mouse.X + 14, mouse.Y + 14, gui.MeasureText(name) + 14, 20 };
				gui.Fill(tag, Hex(0x000000, 0.75f), Style::Radius);
				gui.Text(name, tag, Style::TextStrong, Align::Center);
			}
		}

		if (it.Pressed && frame && gizmo.IsHovered())
		{
			jointClip = clip;
			jointsBefore = joints;
			gizmo.Begin(view, *frame, GetJointTool(), pixel.X, pixel.Y);
		}
		else if (it.Pressed)
		{
			joint = hoveredJoint;
			Play(playing && joint < 0);

			if (joint >= 0)
			{
				// Its rows, to see the numbers.
				if (const RigChannel* channel = GetRig().Find(joints[static_cast<std::size_t>(joint)].Channels.front()))
				{
					unfolded.insert(channel->Group);
				}
			}
		}

		return true;
	}

	void AnimationDesk::DragJoint(const Gizmo::Change& change)
	{
		if (joint < 0 || joint >= static_cast<int>(jointsBefore.size()))
		{
			return;
		}

		const std::size_t which = static_cast<std::size_t>(joint);
		const bool moves = GetJointTool() == Tool::Move;
		const Rig rig = GetRig();
		std::vector<const RigChannel*> channels;
		const auto add = [&](int of)
		{
			for (const std::string& name : jointsBefore[static_cast<std::size_t>(of)].Channels)
			{
				if (const RigChannel* found = rig.Find(name); found && std::find(channels.begin(), channels.end(), found) == channels.end())
				{
					channels.push_back(found);
				}
			}
		};
		add(joint);

		// To be somewhere else takes the two joints above it, but never the root.
		for (int above = jointsBefore[which].Parent, steps = 0; moves && above >= 0 && jointsBefore[static_cast<std::size_t>(above)].Parent >= 0 && steps < 2; ++steps)
		{
			add(above);
			above = jointsBefore[static_cast<std::size_t>(above)].Parent;
		}

		const glm::mat4 start = jointsBefore[which].World;
		const glm::vec3 place = glm::vec3(start[3]) + change.Move;
		const glm::mat3 turned = glm::mat3_cast(glm::angleAxis(glm::radians(change.Degrees), glm::normalize(change.Axis))) * Straight(start);
		const float at = GetKeyTime();
		std::vector<float> values;

		for (const RigChannel* channel : channels)
		{
			values.push_back(Swim::Animation::SampleRig(jointClip, *channel, at));
		}

		const std::vector<float> first = values;
		const auto with = [&](const std::vector<float>& tried)
		{
			Clip next = jointClip;

			for (std::size_t i = 0; i < channels.size(); ++i)
			{
				if (std::abs(tried[i] - first[i]) > 1.0e-4f)
				{
					Swim::Animation::SetChannelKey(next, rig, channels[i]->Name, at, tried[i]);
				}
			}

			return next;
		};
		const auto stands = [&](const std::vector<float>& tried) -> std::optional<glm::mat4>
		{
			const auto all = GetJoints(with(tried));
			return which < all.size() ? std::optional(all[which].World) : std::nullopt;
		};
		const auto lacks = [&](const glm::mat4& now) { return moves ? place - glm::vec3(now[3]) : TurnOf(Straight(now), turned); };

		// Which numbers bring it there: a few steps along how far each of them takes it.
		for (int round = 0; round < 6; ++round)
		{
			const auto now = stands(values);

			if (!now)
			{
				return;
			}

			const glm::vec3 lack = lacks(*now);

			if (glm::length(lack) < 5.0e-4f)
			{
				break;
			}

			std::vector<glm::vec3> pushes;
			glm::mat3 square(0.0f);

			for (std::size_t i = 0; i < channels.size(); ++i)
			{
				std::vector<float> tried = values;
				tried[i] += channels[i]->Step;
				const auto there = stands(tried);
				const glm::vec3 push = !there ? glm::vec3(0.0f) : moves ? glm::vec3((*there)[3] - (*now)[3]) : TurnOf(Straight(*now), Straight(*there));
				pushes.push_back(push);
				square += glm::outerProduct(push, push);
			}

			const float much = square[0][0] + square[1][1] + square[2][2];

			if (much < 1.0e-12f)
			{
				return; // None of them does that.
			}

			const glm::vec3 along = glm::inverse(square + glm::mat3(much * 0.01f)) * lack;

			for (std::size_t i = 0; i < channels.size(); ++i)
			{
				const float step = std::clamp(glm::dot(pushes[i], along), -30.0f, 30.0f) * channels[i]->Step;
				values[i] = std::clamp(values[i] + step, std::min(channels[i]->Least, first[i]), std::max(channels[i]->Most, first[i]));
			}
		}

		for (std::size_t i = 0; i < channels.size(); ++i)
		{
			values[i] = std::abs(values[i] - first[i]) < channels[i]->Step * 0.05f ? first[i] : TidyValue(*channels[i], values[i]);
		}

		SetTime(at);
		Put(with(values), (moves ? "Move " : "Turn ") + jointsBefore[which].Name, "animation joint");
	}

	void AnimationDesk::DrawOverlay(Engine::SceneOverlay& overlay)
	{
		if (!IsOpen() || !ready || joints.empty())
		{
			return;
		}

		const auto color = [](const Color& c, float alpha) { return Engine::OverlayColor{ c.R, c.G, c.B, alpha }; };
		const float scale = editor.interfaceScale;

		for (std::size_t i = 0; i < joints.size(); ++i)
		{
			if (joints[i].Channels.empty() || playing)
			{
				continue;
			}

			const glm::vec3 place(joints[i].World[3]);
			const bool on = static_cast<int>(i) == joint || static_cast<int>(i) == hoveredJoint;

			if (const int parent = joints[i].Parent; parent >= 0)
			{
				overlay.Line(ToOverlay(glm::vec3(joints[static_cast<std::size_t>(parent)].World[3])), ToOverlay(place), color(Style::TextStrong, 0.28f), 1.5f * scale);
			}

			overlay.Point(ToOverlay(place), color(on ? Style::AccentBright : Style::TextStrong, on ? 1.0f : 0.75f), (on ? 11.0f : 7.0f) * scale);
		}

		if (const auto frame = GetJointFrame())
		{
			gizmo.Draw(overlay, editor.GetOverlayView(), *frame, GetJointTool());
		}
	}

	// --- For agents --------------------------------------------------------------------

	void AnimationDesk::NeedClip(const std::string& wanted)
	{
		editor.ToolNeeds(false);

		if (editor.playing)
		{
			throw ToolError("The game is playing: call play with action \"stop\" first.");
		}

		const std::string asset = wanted.empty() ? editor.shownAsset : wanted.starts_with("Assets/") ? wanted : "Assets/" + wanted;
		std::error_code code;

		if (!IsClip(asset) || editor.project->Resolve(asset).empty() || !std::filesystem::exists(editor.project->Resolve(asset), code))
		{
			throw ToolError(wanted.empty() ? "No animation is open: give its path." : "There is no animation " + wanted + ". animation_list shows them.");
		}

		if (asset != editor.shownAsset)
		{
			if (editor.session.IsDirty() && (!editor.shownAsset.empty() || !editor.session.GetAssets().empty()))
			{
				throw ToolError("What is open has changes that are not saved. Call scene_save first, or asset_close with discardChanges: true.");
			}

			editor.OpenStage(asset);
			editor.FinishOpening(true);
		}

		if (!Read())
		{
			throw ToolError("It cannot be read: " + problem);
		}
	}

	Json AnimationDesk::Describe(const std::string& name, const Clip& of, bool withKeys, std::optional<float> at)
	{
		Json json = Json::MakeObject();
		json["path"] = "Assets/" + name;
		json["loop"] = Plain(of.Loop);
		json["blend"] = Plain(of.Blend);
		json["end"] = Plain(of.GetEnd());
		json["settings"] = Json::MakeObject();
		json["events"] = Json::MakeArray();

		for (const auto& [setting, value] : of.Settings)
		{
			json["settings"][setting] = SettingJson(value);
		}

		for (const ClipEvent& event : of.Events)
		{
			Json one = Json::MakeObject();
			one["at"] = Plain(event.At);
			one["name"] = event.Name;
			one["value"] = Plain(event.Value);
			json["events"].Push(std::move(one));
		}

		if (withKeys)
		{
			json["channels"] = Json::MakeObject();

			for (const ClipChannel& channel : of.Channels)
			{
				Json keys = Json::MakeArray();

				for (const ChannelKey& key : channel.Keys)
				{
					Json one = Json::MakeArray();
					one.Push(Json(Plain(key.At)));
					one.Push(Json(Plain(key.Value)));

					if (key.Ease != KeyEase::Smooth)
					{
						one.Push(Json(Swim::Animation::ToString(key.Ease)));
					}

					keys.Push(std::move(one));
				}

				json["channels"][channel.Name] = std::move(keys);
			}
		}

		if (at)
		{
			json["values"] = Json::MakeObject();

			for (const RigChannel& channel : GetRig().Channels)
			{
				json["values"][channel.Name] = Plain(Swim::Animation::SampleRig(of, channel, *at));
			}
		}

		return json;
	}

	void AnimationDesk::RegisterTools(const AddTool& add)
	{
		const auto where = [] { return Schema::String("Such as Assets/Animations/Run.swimanim. Without it: the one that is open."); };
		const auto any = [](std::string_view description)
		{
			Json schema = Json::MakeObject();
			schema["description"] = description;
			return schema;
		};
		const auto state = [this]
		{
			Json json = Json::MakeObject();
			json["path"] = editor.shownAsset;
			json["at"] = Plain(time);
			json["playing"] = playing;
			json["unsavedChanges"] = editor.session.IsDirty();
			const PluginAnimationStage* stage = editor.plugins.FindAnimationStage(path);
			json["character"] = stage ? Json(stage->Characters[static_cast<std::size_t>(character)]) : Json();
			return json;
		};

		add("animation_list", "The animations (.swimanim) of the project: movement as channels of keys.",
			Schema::Object({ { "folder", Schema::String("Only in here, such as Assets/Animations/Kicks.") } }),
			[this](const Json& a)
			{
				editor.ToolNeeds(false);
				const std::string folder = a["folder"].AsString("Assets");
				const std::filesystem::path root = editor.project->Resolve(folder);
				std::vector<std::string> found;
				std::error_code code;

				for (std::filesystem::recursive_directory_iterator it(root, code), end; !root.empty() && !code && it != end; it.increment(code))
				{
					const std::string name = PathToUtf8(it->path().lexically_relative(editor.project->GetFolder()));

					if (IsClip(name))
					{
						found.push_back(name);
					}
				}

				std::sort(found.begin(), found.end());
				Json json = Json::MakeObject();
				json["animations"] = Json::MakeArray();

				for (std::string& name : found)
				{
					std::replace(name.begin(), name.end(), '\\', '/');
					json["animations"].Push(Json(name));
				}

				return json;
			});

		add("animation_read",
			"One animation: its keys by channel as [time, value] or [time, value, \"Linear\" or \"Hold\"], settings and events, and what the channels, marks and characters of its "
			"kind are. Opens it in the editor. Times of a loop go from 0 to 1.",
			Schema::Object({ { "path", where() }, { "at", Schema::Number("Also every channel's value at this time.") }, { "describe", Schema::Boolean("What channels there are, with their ranges.") } }),
			[this](const Json& a)
			{
				NeedClip(a["path"].AsString());
				Json json = Describe(path, clip, true, a.Contains("at") ? std::optional(a["at"].AsFloat()) : std::nullopt);
				json["marks"] = Json::MakeArray();

				for (const auto& mark : GetRig().Marks)
				{
					Json one = Json::MakeObject();
					one["at"] = Plain(mark.At);
					one["name"] = mark.Name;
					json["marks"].Push(std::move(one));
				}

				if (const auto* stage = editor.plugins.FindAnimationStage(path))
				{
					json["characters"] = Json::MakeArray();

					for (const std::string& who : stage->Characters)
					{
						json["characters"].Push(Json(who));
					}
				}

				if (a["describe"].AsBool())
				{
					json["rig"] = Json::MakeObject();

					for (const RigChannel& channel : GetRig().Channels)
					{
						Json one = Json::MakeObject();
						one["group"] = channel.Group;
						one["least"] = Plain(channel.Least);
						one["most"] = Plain(channel.Most);
						one["rest"] = Plain(channel.Rest);

						if (!channel.Tooltip.empty())
						{
							one["means"] = channel.Tooltip;
						}

						json["rig"][channel.Name] = std::move(one);
					}
				}

				return json;
			});

		add("animation_edit",
			"Changes an animation, all in one undo step: keys that are set or deleted, whole channels, settings, events, left for right. Opens it. scene_save writes the file.",
			Schema::Object({ { "path", where() }, { "set", any("{ \"Right Leg Knee\": [[0.5, 90], [1, 10, \"Linear\"]] }: keys that are added or changed at these times.") },
				{ "delete", any("{ \"Right Leg Knee\": [0.5] }: the keys at these times; [] deletes the channel.") },
				{ "loop", Schema::Number("Seconds for once round; 0: played once.") }, { "blend", Schema::Number("Seconds into it.") },
				{ "settings", any("{ \"Gaze\": 0.4 }: null deletes one.") }, { "events", any("All of them anew: [{ \"at\": 0.5, \"name\": \"Step\", \"value\": 0 }].") },
				{ "mirror", Schema::Boolean("Left for right, after the other changes.") },
				{ "create", Schema::Boolean("Makes the file if there is none: a loop of one second without keys.") } }),
			[this, state](const Json& a)
			{
				if (a["create"].AsBool())
				{
					editor.ToolNeeds(false);
					const std::string given = a["path"].AsString();
					const std::string asset = given.starts_with("Assets/") ? given : "Assets/" + given;
					const std::filesystem::path file = editor.project->Resolve(asset);
					std::error_code code;
					std::string error;

					if (file.empty() || !IsClip(asset) || !Engine::IsUsableName(PathToUtf8(file.stem())))
					{
						throw ToolError("The path has to be under Assets and end with .swimanim.");
					}

					if (!std::filesystem::exists(file, code))
					{
						std::filesystem::create_directories(file.parent_path(), code);

						if (!Swim::Platform::WriteFileAtomic(file, MakeNew(), &error))
						{
							throw ToolError("The file could not be written: " + error);
						}

						editor.ScanAssets();
					}
				}

				NeedClip(a["path"].AsString());
				const Rig rig = GetRig();
				const bool knows = editor.plugins.FindAnimationStage(path) != nullptr;
				Clip next = clip;
				const auto time = [&](const Json& number)
				{
					const float at = number.AsFloat(-1.0f);

					if (!number.IsNumber() || !std::isfinite(at) || at < 0.0f || (next.Loop > 0.0f && at > 1.0f))
					{
						throw ToolError("A time is a number from 0, and in a loop up to 1.");
					}

					return at;
				};

				if (a.Contains("loop"))
				{
					next.Loop = std::max(a["loop"].AsFloat(), 0.0f);
				}

				if (a.Contains("blend"))
				{
					next.Blend = std::max(a["blend"].AsFloat(), 0.0f);
				}

				for (const auto& [channel, times] : a["delete"].GetObject())
				{
					ClipChannel* found = next.Find(channel);

					if (!found || !times.IsArray())
					{
						throw ToolError(found ? "\"delete\" needs an array of times for " + channel + "." : "The animation has no channel " + channel + ".");
					}

					for (const Json& number : times.GetArray())
					{
						const float at = time(number);

						if (std::erase_if(found->Keys, [at](const ChannelKey& key) { return std::abs(key.At - at) < 1.0e-4f; }) == 0)
						{
							throw ToolError(channel + " has no key at " + number.Dump() + ".");
						}
					}

					if (times.Size() == 0 || found->Keys.empty())
					{
						std::erase_if(next.Channels, [&channel = channel](const ClipChannel& one) { return one.Name == channel; });
					}
				}

				for (const auto& [channel, keys] : a["set"].GetObject())
				{
					if (knows && !rig.Find(channel))
					{
						throw ToolError("There is no channel " + channel + ". animation_read with describe: true shows them.");
					}

					for (const Json& key : keys.GetArray())
					{
						const auto& parts = key.GetArray();

						if (parts.size() < 2 || parts.size() > 3 || !parts[1].IsNumber())
						{
							throw ToolError("A key of " + channel + " is [time, value] or [time, value, \"Smooth\", \"Linear\" or \"Hold\"].");
						}

						const float at = time(parts[0]);
						Swim::Animation::SetChannelKey(next, rig, channel, at, parts[1].AsFloat());

						if (parts.size() == 3)
						{
							const std::string& ease = parts[2].AsString();

							if (ease != "Smooth" && ease != "Linear" && ease != "Hold")
							{
								throw ToolError("How a key goes on is \"Smooth\", \"Linear\" or \"Hold\".");
							}

							for (ChannelKey& one : next.Find(channel)->Keys)
							{
								one.Ease = one.At != at ? one.Ease : ease == "Smooth" ? KeyEase::Smooth : ease == "Linear" ? KeyEase::Linear : KeyEase::Hold;
							}
						}
					}
				}

				for (const auto& [setting, value] : a["settings"].GetObject())
				{
					if (value.IsNull())
					{
						next.Settings.erase(setting);
					}
					else
					{
						next.Settings.insert_or_assign(setting, value.IsBool() ? ClipSetting(value.AsBool()) : value.IsNumber() ? ClipSetting(value.AsFloat()) : ClipSetting(value.AsString()));
					}
				}

				if (a.Contains("events"))
				{
					next.Events.clear();

					for (const Json& event : a["events"].GetArray())
					{
						next.Events.push_back({ time(event["at"]), event["name"].AsString(), event["value"].AsFloat() });
					}
				}

				if (a["mirror"].AsBool())
				{
					next = Swim::Animation::MirrorClip(next, rig);
				}

				chosen.clear();
				Put(std::move(next), "Agent: Change Animation");
				Seal();
				return state();
			});

		add("animation_show",
			"Shows an animation at a time on one of its characters, held there or playing. Then screenshot gives the picture (the figure stands at the origin; from and at choose the side).",
			Schema::Object({ { "path", where() }, { "at", Schema::Number("The time.") }, { "character", Schema::String("One of the characters of animation_read.") },
				{ "play", Schema::Boolean("Goes on from there.") }, { "speed", Schema::Number("1 by default.") } }),
			[this, state](const Json& a)
			{
				NeedClip(a["path"].AsString());

				if (a.Contains("character"))
				{
					const auto* stage = editor.plugins.FindAnimationStage(path);
					const auto found = stage ? std::find(stage->Characters.begin(), stage->Characters.end(), a["character"].AsString()) : std::vector<std::string>::const_iterator();

					if (!stage || found == stage->Characters.end())
					{
						throw ToolError(stage ? "There is no such character: animation_read shows them." : "No plugin of the project shows a character for this animation (plugin_list says whether one is still being built).");
					}

					character = static_cast<int>(found - stage->Characters.begin());
				}

				if (a.Contains("at"))
				{
					SetTime(a["at"].AsFloat());
				}

				speed = std::clamp(a["speed"].AsFloat(speed), 0.05f, 4.0f);
				Play(a["play"].AsBool());
				return state();
			});
	}

} // namespace SwimEditor
