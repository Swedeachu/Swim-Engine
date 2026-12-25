#include "Engine/Systems/Audio/AudioSystemImpl.h"

#include "Engine/IO/Pack.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Project/ProjectFiles.h"

#include <cstring>

namespace Engine
{

	using namespace AudioDetail;

#if SWIM_AUDIO_MINIAUDIO
	namespace
	{

		// An open file of FileAccess: one on disk, or the bytes of one from a pack.
		struct SoundFile
		{
			ma_vfs_file Disk = nullptr;
			std::vector<std::byte> Bytes;
			std::size_t At = 0;
		};

	} // namespace

	void AudioSystem::Impl::StartFileAccess()
	{
		ma_default_vfs_init(&fileAccess.Disk, nullptr);
		auto& callbacks = fileAccess.Callbacks;
		callbacks.onOpen = [](ma_vfs* vfs, const char* path, ma_uint32 mode, ma_vfs_file* out) -> ma_result
		{
			auto& access = *static_cast<FileAccess*>(vfs);
			auto file = std::make_unique<SoundFile>();

			if (std::string_view(path).starts_with(PackedPrefix))
			{
				std::shared_ptr<const ProjectFiles> files;
				{
					const std::lock_guard lock(access.Lock);
					files = access.Files;
				}

				auto bytes = files && (mode & MA_OPEN_MODE_WRITE) == 0 ? files->Read(std::string_view(path).substr(PackedPrefix.size())) : std::nullopt;

				if (!bytes)
				{
					return MA_DOES_NOT_EXIST;
				}

				file->Bytes = std::move(*bytes);
			}
			else if (const ma_result result = ma_vfs_open(&access.Disk, path, mode, &file->Disk); result != MA_SUCCESS)
			{
				return result;
			}

			*out = file.release();
			return MA_SUCCESS;
		};
		callbacks.onOpenW = [](ma_vfs* vfs, const wchar_t* path, ma_uint32 mode, ma_vfs_file* out) -> ma_result
		{
			auto& access = *static_cast<FileAccess*>(vfs);
			const std::wstring_view text(path);

			if (text.size() > PackedPrefix.size() && std::equal(PackedPrefix.begin(), PackedPrefix.end(), text.begin(),
														 [](char a, wchar_t b) { return static_cast<wchar_t>(a) == b; }))
			{
				return access.Callbacks.onOpen(vfs, Swim::Platform::PathToUtf8(std::filesystem::path(text)).c_str(), mode, out);
			}

			auto file = std::make_unique<SoundFile>();

			if (const ma_result result = ma_vfs_open_w(&access.Disk, path, mode, &file->Disk); result != MA_SUCCESS)
			{
				return result;
			}

			*out = file.release();
			return MA_SUCCESS;
		};
		callbacks.onClose = [](ma_vfs* vfs, ma_vfs_file handle) -> ma_result
		{
			const std::unique_ptr<SoundFile> file(static_cast<SoundFile*>(handle));
			return file->Disk ? ma_vfs_close(&static_cast<FileAccess*>(vfs)->Disk, file->Disk) : MA_SUCCESS;
		};
		callbacks.onRead = [](ma_vfs* vfs, ma_vfs_file handle, void* out, std::size_t size, std::size_t* read) -> ma_result
		{
			auto& file = *static_cast<SoundFile*>(handle);

			if (file.Disk)
			{
				return ma_vfs_read(&static_cast<FileAccess*>(vfs)->Disk, file.Disk, out, size, read);
			}

			const std::size_t count = std::min(size, file.Bytes.size() - file.At);
			std::memcpy(out, file.Bytes.data() + file.At, count);
			file.At += count;

			if (read)
			{
				*read = count;
			}

			return count == 0 && size > 0 ? MA_AT_END : MA_SUCCESS;
		};
		callbacks.onWrite = [](ma_vfs* vfs, ma_vfs_file handle, const void* bytes, std::size_t size, std::size_t* written) -> ma_result
		{
			auto& file = *static_cast<SoundFile*>(handle);
			return file.Disk ? ma_vfs_write(&static_cast<FileAccess*>(vfs)->Disk, file.Disk, bytes, size, written) : MA_ACCESS_DENIED;
		};
		callbacks.onSeek = [](ma_vfs* vfs, ma_vfs_file handle, ma_int64 offset, ma_seek_origin origin) -> ma_result
		{
			auto& file = *static_cast<SoundFile*>(handle);

			if (file.Disk)
			{
				return ma_vfs_seek(&static_cast<FileAccess*>(vfs)->Disk, file.Disk, offset, origin);
			}

			const auto size = static_cast<ma_int64>(file.Bytes.size());
			const ma_int64 to = offset + (origin == ma_seek_origin_start ? 0 : origin == ma_seek_origin_current ? static_cast<ma_int64>(file.At) : size);

			if (to < 0 || to > size)
			{
				return MA_BAD_SEEK;
			}

			file.At = static_cast<std::size_t>(to);
			return MA_SUCCESS;
		};
		callbacks.onTell = [](ma_vfs* vfs, ma_vfs_file handle, ma_int64* at) -> ma_result
		{
			auto& file = *static_cast<SoundFile*>(handle);

			if (file.Disk)
			{
				return ma_vfs_tell(&static_cast<FileAccess*>(vfs)->Disk, file.Disk, at);
			}

			*at = static_cast<ma_int64>(file.At);
			return MA_SUCCESS;
		};
		callbacks.onInfo = [](ma_vfs* vfs, ma_vfs_file handle, ma_file_info* info) -> ma_result
		{
			auto& file = *static_cast<SoundFile*>(handle);

			if (file.Disk)
			{
				return ma_vfs_info(&static_cast<FileAccess*>(vfs)->Disk, file.Disk, info);
			}

			info->sizeInBytes = file.Bytes.size();
			return MA_SUCCESS;
		};
	}

	std::optional<std::uint64_t> AudioSystem::Impl::GetSoundSize(const std::filesystem::path& path)
	{
		if (const std::string text = Swim::Platform::PathToUtf8(path); text.starts_with(PackedPrefix))
		{
			const std::lock_guard lock(fileAccess.Lock);
			const auto* pack = fileAccess.Files ? fileAccess.Files->GetPack().get() : nullptr;
			const auto* entry = pack ? pack->Find(std::string_view(text).substr(PackedPrefix.size())) : nullptr;
			return entry ? std::optional(entry->RawSize) : std::nullopt;
		}

		std::error_code error;
		const auto size = std::filesystem::file_size(path, error);
		return error ? std::nullopt : std::optional<std::uint64_t>(size);
	}

	void AudioSystem::Impl::DataCallback(ma_device* device, void* output, const void*, ma_uint32 frameCount)
	{
		auto* self = static_cast<Impl*>(device->pUserData);
		using Nanoseconds = std::chrono::nanoseconds;
		const auto start = std::chrono::duration_cast<Nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		const bool hold = self->held.load(std::memory_order_relaxed);

		if (hold && self->holding)
		{
			std::memset(output, 0, std::size_t(frameCount) * device->playback.channels * sizeof(float));
			self->lastCallback = start;
			return;
		}

		ma_engine_read_pcm_frames(&self->engine, output, frameCount, nullptr);

		// Held or let go: one buffer to fade, or it would click.
		if (hold != self->holding)
		{
			auto* samples = static_cast<float*>(output);
			const ma_uint32 channels = device->playback.channels;

			for (ma_uint32 frame = 0; frame < frameCount; ++frame)
			{
				const float part = float(frame) / float(frameCount);

				for (ma_uint32 channel = 0; channel < channels; ++channel)
				{
					*samples++ *= hold ? 1.0f - part : part;
				}
			}

			self->holding = hold;
		}

		const auto end = std::chrono::duration_cast<Nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		const double period = double(frameCount) * 1.0e9 / double(std::max(device->sampleRate, 1u));

		if (double(end - start) > period)
		{
			self->callbackOverruns.fetch_add(1, std::memory_order_relaxed);
		}

		// A buffer of `periods` periods: a gap longer than all of it played silence.
		if (self->lastCallback != 0 && double(start - self->lastCallback) > period * double(std::max(device->playback.internalPeriods, 2u)))
		{
			self->callbackLate.fetch_add(1, std::memory_order_relaxed);
		}

		self->lastCallback = start;
	}

	void AudioSystem::Impl::NotificationCallback(const ma_device_notification* notification)
	{
		auto* self = static_cast<Impl*>(notification->pDevice->pUserData);

		if (notification->type == ma_device_notification_type_stopped && !self->closingDevice.load())
		{
			self->deviceLost.store(true);
		}
	}

	void AudioSystem::Impl::PublishDeviceName(std::string name)
	{
		while (deviceNameLock.test_and_set(std::memory_order_acquire))
		{
		}

		deviceNameShared = std::move(name);
		deviceNameLock.clear(std::memory_order_release);
	}

	std::string AudioSystem::Impl::ReadDeviceName()
	{
		while (deviceNameLock.test_and_set(std::memory_order_acquire))
		{
		}

		auto copy = deviceNameShared;
		deviceNameLock.clear(std::memory_order_release);
		return copy;
	}

	void AudioSystem::Impl::CloseDevice()
	{
		if (deviceReady)
		{
			closingDevice.store(true);
			ma_device_uninit(&outputDevice);
			deviceReady = false;
			closingDevice.store(false);
		}
	}

	bool AudioSystem::Impl::OpenDevice(const std::string& name)
	{
		CloseDevice();

		if (!contextReady)
		{
			return false;
		}

		ma_device_info* playback = nullptr;
		ma_uint32 playbackCount = 0;
		const ma_device_id* id = nullptr;
		std::string opened = "default";

		if (!name.empty() && ma_context_get_devices(&context, &playback, &playbackCount, nullptr, nullptr) == MA_SUCCESS)
		{
			for (ma_uint32 i = 0; i < playbackCount; ++i)
			{
				if (name == playback[i].name)
				{
					id = &playback[i].id;
					opened = playback[i].name;
				}
			}
		}

		ma_device_config config = ma_device_config_init(ma_device_type_playback);
		// 3 x 20 ms: enough slack for the mix to ride out a loaded CPU, still 60 ms at most.
		config.performanceProfile = ma_performance_profile_conservative;
		config.periodSizeInMilliseconds = 20;
		config.periods = 3;
		config.playback.format = ma_format_f32;
		config.playback.channels = desc.Channels;
		config.playback.pDeviceID = id;
		config.sampleRate = desc.SampleRate;
		config.dataCallback = &DataCallback;
		config.notificationCallback = &NotificationCallback;
		config.pUserData = this;

		if (ma_device_init(&context, &config, &outputDevice) != MA_SUCCESS)
		{
			return false;
		}

		deviceReady = true;

		if (ma_device_start(&outputDevice) != MA_SUCCESS)
		{
			CloseDevice();
			return false;
		}

		if (!id)
		{
			ma_device_info info{};

			if (ma_device_get_info(&outputDevice, ma_device_type_playback, &info) == MA_SUCCESS)
			{
				opened = info.name;
			}
		}

		deviceName = opened;
		PublishDeviceName(opened);
		return true;
	}

	bool AudioSystem::Impl::StartBackend()
	{
		// Two decoding threads, so one slow stream page does not hold up the others.
		ma_resource_manager_config resources = ma_resource_manager_config_init();
		resources.decodedFormat = ma_format_f32;
		resources.decodedChannels = desc.Channels;
		resources.decodedSampleRate = desc.SampleRate;
		resources.jobThreadCount = 2;
		StartFileAccess();
		resources.pVFS = &fileAccess;
		resourceManagerReady = ma_resource_manager_init(&resources, &resourceManager) == MA_SUCCESS;
		ma_engine_config config = ma_engine_config_init();
		config.pResourceManager = resourceManagerReady ? &resourceManager : nullptr;
		config.noDevice = MA_TRUE;
		config.channels = desc.Channels;
		config.sampleRate = desc.SampleRate;
		config.listenerCount = 1;

		if (ma_engine_init(&config, &engine) != MA_SUCCESS)
		{
			return false;
		}

		engineReady = true;
		sampleRate.store(ma_engine_get_sample_rate(&engine));

		if (output == AudioOutput::Device)
		{
			// The device thread runs at the highest priority: a mix that starts late under a
			// loaded CPU is heard as a periodic chug.
			ma_context_config contextConfig = ma_context_config_init();
			contextConfig.threadPriority = ma_thread_priority_highest;
			contextReady = ma_context_init(nullptr, 0, &contextConfig, &context) == MA_SUCCESS;

			if (!OpenDevice(wantedDevice) && !OpenDevice({}))
			{
				std::cerr << "[Audio] No output device could be opened; using the null output.\n";
				output = AudioOutput::Null;
			}
		}

		if (output == AudioOutput::Null)
		{
			PublishDeviceName("null");
		}

		CreateBus(0, UINT32_MAX);
		return true;
	}

	void AudioSystem::Impl::StopBackend()
	{
		CloseDevice();

		for (auto& slot : slots)
		{
			if (slot.Live)
			{
				ReleaseSlot(slot);
				slot.Live = false;
			}
		}

		for (std::uint32_t i = MaxBuses; i-- > 0;)
		{
			if (groupReady[i])
			{
				busEffects[i] = InsertEffects(nullptr, nullptr, busEffects[i], nullptr);
				ma_sound_group_uninit(&groupsBackend[i]);
				groupReady[i] = false;
			}
		}

		if (engineReady)
		{
			ma_engine_uninit(&engine);
			engineReady = false;
		}

		if (resourceManagerReady)
		{
			ma_resource_manager_uninit(&resourceManager);
			resourceManagerReady = false;
		}

		if (contextReady)
		{
			ma_context_uninit(&context);
			contextReady = false;
		}
	}

	void AudioSystem::Impl::CreateBus(std::uint32_t bus, std::uint32_t parent)
	{
		if (bus >= MaxBuses || groupReady[bus])
		{
			return;
		}

		ma_sound_group* parentGroup = parent < MaxBuses && groupReady[parent] ? &groupsBackend[parent] : nullptr;
		groupReady[bus] = ma_sound_group_init(&engine, 0, parentGroup, &groupsBackend[bus]) == MA_SUCCESS;
		busParents[bus] = parent;
	}

	struct EffectNode
	{
		ma_node_base Base{}; // First: miniaudio sees the node as its base.
		std::shared_ptr<AudioEffectChain> Chain;
	};

	namespace
	{

		void ProcessEffects(ma_node* node, const float** input, ma_uint32*, float** output, ma_uint32* outputFrames)
		{
			auto* effects = reinterpret_cast<EffectNode*>(node);
			const ma_uint32 frames = *outputFrames;
			const ma_uint32 channels = ma_node_get_output_channels(node, 0);
			std::memcpy(output[0], input[0], std::size_t(frames) * channels * sizeof(float));
			effects->Chain->Process(output[0], frames);
		}

		ma_node_vtable EffectVtable = { ProcessEffects, nullptr, 1, 1, 0 };

	} // namespace

	EffectNode* AudioSystem::Impl::InsertEffects(
		ma_node* source, ma_node* output, EffectNode* existing, std::shared_ptr<AudioEffectChain> chain)
	{
		// Reconnects the source directly first, so it is never left unattached.
		if (existing)
		{
			if (source && output)
			{
				ma_node_attach_output_bus(source, 0, output, 0);
			}

			ma_node_uninit(&existing->Base, nullptr);
			delete existing;
		}

		if (!chain || !source || !output || !engineReady)
		{
			return nullptr;
		}

		auto* effects = new EffectNode();
		effects->Chain = std::move(chain);
		const ma_uint32 channels = ma_engine_get_channels(&engine);
		ma_node_config config = ma_node_config_init();
		config.vtable = &EffectVtable;
		config.pInputChannels = &channels;
		config.pOutputChannels = &channels;

		if (ma_node_init(ma_engine_get_node_graph(&engine), &config, nullptr, &effects->Base) != MA_SUCCESS)
		{
			delete effects;
			return nullptr;
		}

		ma_node_attach_output_bus(&effects->Base, 0, output, 0);
		ma_node_attach_output_bus(source, 0, &effects->Base, 0);
		return effects;
	}

	void AudioSystem::Impl::ReleaseSlot(Slot& slot)
	{
		ma_sound_uninit(&slot.Sound);
		slot.Effects = InsertEffects(nullptr, nullptr, slot.Effects, nullptr);
		slot.Output = nullptr;
	}

	ma_attenuation_model AudioSystem::Impl::Model(SoundAttenuationModel model)
	{
		switch (model)
		{
		case SoundAttenuationModel::Linear:
			return ma_attenuation_model_linear;
		case SoundAttenuationModel::Exponential:
			return ma_attenuation_model_exponential;
		default:
			return ma_attenuation_model_inverse;
		}
	}

	void AudioSystem::Impl::Finish(std::uint32_t index)
	{
		auto& slot = slots[index];

		if (slot.Live)
		{
			ReleaseSlot(slot);
			slot.Live = false;
		}

		eventQueue.Push({ EventType::Finished, index, slot.Generation, 0 });
	}

	void AudioSystem::Impl::ExecutePlay(Command& command)
	{
		auto& slot = slots[command.Slot];

		if (slot.Live)
		{
			ReleaseSlot(slot);
			slot.Live = false;
		}

		slot.Generation = command.Generation;
		const auto& params = command.Params;
		const auto size = GetSoundSize(command.Path);

		if (!size)
		{
			Finish(command.Slot);
			return;
		}

		const bool stream = params.Load == SoundLoad::Stream || (params.Load == SoundLoad::Auto && *size > StreamThreshold);
		ma_uint32 flags = MA_SOUND_FLAG_ASYNC | (stream ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE);

		if (!params.Position)
		{
			flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
		}

		ma_sound_group* group = command.Bus < MaxBuses && groupReady[command.Bus] ? &groupsBackend[command.Bus] : nullptr;
#ifdef _WIN32
		const ma_result result = ma_sound_init_from_file_w(&engine, command.Path.c_str(), flags, group, nullptr, &slot.Sound);
#else
		const ma_result result = ma_sound_init_from_file(&engine, command.Path.c_str(), flags, group, nullptr, &slot.Sound);
#endif

		if (result != MA_SUCCESS)
		{
			Finish(command.Slot);
			return;
		}

		slot.Live = true;
		slot.Output = group ? reinterpret_cast<ma_node*>(group) : ma_engine_get_endpoint(&engine);

		if (params.Effects)
		{
			slot.Effects = InsertEffects(reinterpret_cast<ma_node*>(&slot.Sound), slot.Output, nullptr, params.Effects);
		}

		slot.Paused = false;
		slot.Stream = stream;
		slot.Starved = false;
		slot.Markers = params.Markers;
		std::sort(slot.Markers.begin(), slot.Markers.end());
		slot.NextMarker = 0;
		slot.LastCursor = params.StartSeconds;
		auto* sound = &slot.Sound;
		ma_sound_set_looping(sound, params.Loop ? MA_TRUE : MA_FALSE);
		ma_sound_set_pitch(sound, std::clamp(params.Pitch, 0.05f, 8.0f));

		if (params.Position)
		{
			const auto& p = *params.Position;
			const auto& a = params.Attenuation;
			ma_sound_set_position(sound, p.x, p.y, p.z);
			ma_sound_set_velocity(sound, params.Velocity.x, params.Velocity.y, params.Velocity.z);
			ma_sound_set_attenuation_model(sound, Model(a.Model));
			ma_sound_set_min_distance(sound, std::max(a.MinDistance, 0.01f));
			ma_sound_set_max_distance(sound, std::max(a.MaxDistance, a.MinDistance));
			ma_sound_set_rolloff(sound, std::max(a.Rolloff, 0.0f));
			ma_sound_set_doppler_factor(sound, std::max(a.Doppler, 0.0f));
		}
		else
		{
			ma_sound_set_pan(sound, std::clamp(params.Pan, -1.0f, 1.0f));
		}

		if (params.StartSeconds > 0.0f)
		{
			ma_sound_seek_to_second(sound, params.StartSeconds);
		}

		PublishCursor(command.Slot, slot.Generation, std::max(params.StartSeconds, 0.0f));

		const float volume = std::max(params.Volume, 0.0f);
		ma_sound_set_fade_in_milliseconds(sound, params.FadeInSeconds > 0.0f ? 0.0f : volume, volume, Milliseconds(params.FadeInSeconds));
		ma_sound_start(sound);
	}

	void AudioSystem::Impl::Execute(Command& command)
	{
		Slot* slot = command.Slot < MaxSlots ? &slots[command.Slot] : nullptr;
		const bool live = slot && slot->Live && slot->Generation == command.Generation;

		switch (command.Type)
		{
		case CommandType::Play:
			ExecutePlay(command);
			break;
		case CommandType::Stop:
			if (live)
			{
				slot->Paused = false;

				if (command.Seconds > 0.0f && ma_sound_is_playing(&slot->Sound))
				{
					ma_sound_stop_with_fade_in_milliseconds(&slot->Sound, Milliseconds(command.Seconds));
				}
				else
				{
					Finish(command.Slot);
				}
			}

			break;
		case CommandType::Pause:
			if (live && slot->Paused != command.Flag)
			{
				slot->Paused = command.Flag;
				command.Flag ? ma_sound_stop(&slot->Sound) : ma_sound_start(&slot->Sound);
			}

			break;
		case CommandType::Volume:
			if (live)
			{
				ma_sound_set_fade_in_milliseconds(&slot->Sound, -1.0f, std::max(command.Value, 0.0f), Milliseconds(command.Seconds));
			}

			break;
		case CommandType::Pitch:
			if (live)
			{
				ma_sound_set_pitch(&slot->Sound, std::clamp(command.Value, 0.05f, 8.0f));
			}

			break;
		case CommandType::Position:
			if (live)
			{
				const auto& p = command.Listener.Position;
				const auto& v = command.Listener.Velocity;
				ma_sound_set_position(&slot->Sound, p.x, p.y, p.z);
				ma_sound_set_velocity(&slot->Sound, v.x, v.y, v.z);
			}

			break;
		case CommandType::BusCreate:
			CreateBus(command.Bus, command.Parent);
			break;
		case CommandType::VoiceEffects:
			if (live)
			{
				slot->Effects = InsertEffects(reinterpret_cast<ma_node*>(&slot->Sound), slot->Output, slot->Effects, command.Effects);
			}

			break;
		case CommandType::BusEffects:
			if (command.Bus < MaxBuses && groupReady[command.Bus])
			{
				const std::uint32_t parent = busParents[command.Bus];
				ma_node* output = command.Bus != 0 && parent < MaxBuses && groupReady[parent]
					? reinterpret_cast<ma_node*>(&groupsBackend[parent])
					: ma_engine_get_endpoint(&engine);
				busEffects[command.Bus] = InsertEffects(
					reinterpret_cast<ma_node*>(&groupsBackend[command.Bus]), output, busEffects[command.Bus], command.Effects);
			}

			break;
		case CommandType::BusVolume:
			if (command.Bus < MaxBuses && groupReady[command.Bus])
			{
				ma_sound_group_set_volume(&groupsBackend[command.Bus], std::max(command.Value, 0.0f));
			}

			break;
		case CommandType::Listener:
		{
			const auto& l = command.Listener;
			ma_engine_listener_set_position(&engine, 0, l.Position.x, l.Position.y, l.Position.z);
			ma_engine_listener_set_direction(&engine, 0, l.Forward.x, l.Forward.y, l.Forward.z);
			ma_engine_listener_set_world_up(&engine, 0, l.Up.x, l.Up.y, l.Up.z);
			ma_engine_listener_set_velocity(&engine, 0, l.Velocity.x, l.Velocity.y, l.Velocity.z);
			break;
		}
		case CommandType::Device:
			wantedDevice = command.Text;

			if (output == AudioOutput::Device && !OpenDevice(wantedDevice) && !OpenDevice({}))
			{
				std::cerr << "[Audio] Could not open an output device.\n";
			}

			break;
		case CommandType::Preload:
#ifdef _WIN32
			ma_resource_manager_register_file_w(ma_engine_get_resource_manager(&engine), command.Path.c_str(),
				MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_DECODE | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC);
#else
			ma_resource_manager_register_file(ma_engine_get_resource_manager(&engine), command.Path.c_str(),
				MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_DECODE | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC);
#endif
			break;
		}
	}

	void AudioSystem::Impl::Poll()
	{
		for (std::uint32_t i = 0; i < MaxSlots; ++i)
		{
			auto& slot = slots[i];

			if (!slot.Live || slot.Paused)
			{
				continue;
			}

			if (!ma_sound_is_playing(&slot.Sound))
			{
				Finish(i);
				continue;
			}

			if (slot.Stream)
			{
				// Counted once per dry spell: nothing decoded ahead of a stream that is not at its end.
				ma_uint64 available = 0;
				ma_uint64 cursor = 0;
				ma_uint64 length = 0;
				auto* source = slot.Sound.pResourceManagerDataSource;
				const bool known = source && ma_resource_manager_data_source_get_available_frames(source, &available) == MA_SUCCESS;
				const bool ended = ma_sound_get_cursor_in_pcm_frames(&slot.Sound, &cursor) == MA_SUCCESS &&
					ma_sound_get_length_in_pcm_frames(&slot.Sound, &length) == MA_SUCCESS && length > 0 && cursor + 64 >= length;
				const bool starved = known && available == 0 && !ended;

				if (starved && !slot.Starved)
				{
					streamStarved.fetch_add(1, std::memory_order_relaxed);
				}

				slot.Starved = starved;
			}

			float cursor = 0.0f;

			if (ma_sound_get_cursor_in_seconds(&slot.Sound, &cursor) != MA_SUCCESS)
			{
				continue;
			}

			PublishCursor(i, slot.Generation, cursor);

			if (slot.Markers.empty())
			{
				continue;
			}

			if (cursor + 0.001f < slot.LastCursor)
			{
				slot.NextMarker = 0; // Looped.
			}

			while (slot.NextMarker < slot.Markers.size() && slot.Markers[slot.NextMarker] <= cursor)
			{
				eventQueue.Push({ EventType::Marker, i, slot.Generation, slot.NextMarker++ });
			}

			slot.LastCursor = cursor;
		}
	}

	void AudioSystem::Impl::ThreadMain()
	{
		using Clock = std::chrono::steady_clock;
		auto last = Clock::now();
		auto lastRetry = last;

		while (running.load(std::memory_order_acquire))
		{
			Command command;

			while (commandQueue.Pop(command))
			{
				Execute(command);
			}

			const auto now = Clock::now();

			if (output == AudioOutput::Null)
			{
				// Advance the mix in real time so voices end and markers pass without a device.
				const auto frames = static_cast<std::uint64_t>(std::chrono::duration<double>(now - last).count() * sampleRate.load());
				nullScratch.resize(std::size_t(std::min<std::uint64_t>(frames, 48000)) * desc.Channels);

				if (frames > 0 && !held.load(std::memory_order_relaxed))
				{
					ma_engine_read_pcm_frames(&engine, nullScratch.data(), std::min<std::uint64_t>(frames, 48000), nullptr);
				}
			}
			else if (deviceLost.load() && now - lastRetry > std::chrono::seconds(1))
			{
				lastRetry = now;

				if (OpenDevice(wantedDevice) || OpenDevice({}))
				{
					deviceLost.store(false);
					std::cerr << "[Audio] Output device reopened: " << deviceName << '\n';
				}
			}

			last = now;
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	}

#endif

	void AudioSystem::Impl::Send(Command command)
	{
		if (output != AudioOutput::Off)
		{
			commandQueue.Push(std::move(command));
		}
	}

	std::uint32_t AudioSystem::Impl::CountedVoices() const
	{
		std::uint32_t count = 0;

		for (const auto& voice : voices)
		{
			count += voice.Counted ? 1u : 0u;
		}

		return count;
	}

	void AudioSystem::Impl::StopSlot(std::uint32_t index, float fadeSeconds)
	{
		auto& voice = voices[index];

		if (!voice.Active)
		{
			return;
		}

		voice.Counted = false;
		Command command;
		command.Type = CommandType::Stop;
		command.Slot = index;
		command.Generation = voice.Generation;
		command.Seconds = fadeSeconds;
		Send(std::move(command));
	}

	AudioSystem::Impl::Voice* AudioSystem::Impl::Find(VoiceHandle handle)
	{
		if (handle.Index >= MaxSlots)
		{
			return nullptr;
		}

		auto& voice = voices[handle.Index];
		return voice.Active && voice.Generation == handle.Generation ? &voice : nullptr;
	}

} // namespace Engine
