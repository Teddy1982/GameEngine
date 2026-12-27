#include "AudioManager.h"

#include <miniaudio.h>

#include <phonon.h>
#include <algorithm>
#include <array>
#include <set>
#include <utility>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <unordered_map>

#include "Camera.h"
#include "Logger.h"
#include "PrefabAssets.h"
#include "../model/PhysXWorld.h"

namespace {
constexpr int sampleRate = 48000;
constexpr int blockSize = 256;
constexpr std::size_t maxTemporaryVoices = 64;
using scripting::ScriptAudioBus;
std::optional<std::size_t> busIndex(ScriptAudioBus bus) {
  switch (bus) {
    case ScriptAudioBus::Music: return 0;
    case ScriptAudioBus::Effects: return 1;
    case ScriptAudioBus::Dialog: return 2;
  }
  return {};
}

float bounded(float v, float low, float high, float fallback) {
  return std::isfinite(v) ? std::clamp(v, low, high) : fallback;
}

bool finite(const glm::vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

IPLVector3 toIPL(const glm::vec3& v) { return {v.x, v.y, v.z}; }

// Ignore pauses, teleportation and other discontinuities rather than producing a pitch spike.
glm::vec3 velocity(glm::vec3 previous, glm::vec3 current, float dt) {
  if (dt < 0.001f || dt > 0.2f) return {};
  const auto v = (current - previous) / dt;
  return glm::dot(v, v) < 100.0f * 100.0f ? v : glm::vec3(0.0f);
}

std::filesystem::path fromUtf8(const std::string& path) {
  return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

std::string utf8(const std::filesystem::path& path) {
  const auto text = path.generic_u8string();
  return {text.begin(), text.end()};
}

struct Sound {
  ma_sound value{};
  bool ready = false;
  ~Sound() { if (ready) ma_sound_uninit(&value); }

  bool load(ma_engine& engine, const std::string& path, ma_node* destination,
            bool stream, bool spatialFallback = false, bool mono = false, bool loop = false) {
    auto cfg = ma_sound_config_init_2(&engine);
#ifdef _WIN32
    const auto nativePath = fromUtf8(path);
    cfg.pFilePathW = nativePath.c_str();
#else
    cfg.pFilePath = path.c_str();
#endif
    cfg.pInitialAttachment = destination;
    cfg.flags = stream ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE;
    if (loop) cfg.flags |= MA_SOUND_FLAG_LOOPING;
    if (!spatialFallback) cfg.flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
    if (mono) cfg.channelsOut = 1;
    const auto result = ma_sound_init_ex(&engine, &cfg, &value);
    ready = result == MA_SUCCESS;
    if (!ready) Logger::log(1, "Audio: could not open '%s' (%s)\n", path.c_str(), ma_result_description(result));
    return ready;
  }
  bool attach(ma_engine& engine, ma_data_source* source, ma_node* destination, bool spatialFallback, bool mono) {
    auto cfg = ma_sound_config_init_2(&engine);
    cfg.pDataSource = source;
    cfg.pInitialAttachment = destination;
    if (!spatialFallback) cfg.flags = MA_SOUND_FLAG_NO_SPATIALIZATION;
    if (mono) cfg.channelsOut = 1;
    ready = ma_sound_init_ex(&engine, &cfg, &value) == MA_SUCCESS;
    return ready;
  }
  bool start() { return ma_sound_start(&value) == MA_SUCCESS; }

  void restart(bool loop) {
    ma_sound_set_looping(&value, loop);
    ma_sound_seek_to_pcm_frame(&value, 0);
    start();
  }
};

const glm::vec3 defaultTransmission{0.32f, 0.12f, 0.035f};

struct AcousticParams {
  IPLVector3 direction{0, 0, -1};
  float distance = 1.0f;
  std::array<float, IPL_NUM_BANDS> air{1.0f, 1.0f, 1.0f};
  float visibility = 1.0f;
  glm::vec3 transmission = defaultTransmission;
};

// Mono input -> Steam Audio direct-path filtering -> binaural stereo. All DSP state lives
// on the mixing thread; PhysX and parameter computation stay on the main thread.
class SpatialNode {
public:
  ~SpatialNode() {
    if (mReady) ma_node_uninit(&mNode.base, nullptr);
    if (mBinaural) iplBinauralEffectRelease(&mBinaural);
    if (mDirect) iplDirectEffectRelease(&mDirect);
  }

  bool init(ma_engine& engine, IPLContext context, IPLHRTF hrtf, ma_node* destination) {
    mHrtf = hrtf;
    IPLAudioSettings settings{sampleRate, blockSize};
    IPLDirectEffectSettings directSettings{1};
    IPLBinauralEffectSettings binauralSettings{hrtf};
    if (iplDirectEffectCreate(context, &settings, &directSettings, &mDirect) != IPL_STATUS_SUCCESS ||
        iplBinauralEffectCreate(context, &settings, &binauralSettings, &mBinaural) != IPL_STATUS_SUCCESS) return false;

    static const ma_node_vtable vtable{process, nullptr, 1, 1,
        MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT};
    constexpr ma_uint32 mono = 1, stereo = 2;
    auto config = ma_node_config_init();
    config.vtable = &vtable;
    config.pInputChannels = &mono;
    config.pOutputChannels = &stereo;
    mNode.owner = this;
    mReady = ma_node_init(ma_engine_get_node_graph(&engine), &config, nullptr, &mNode.base) == MA_SUCCESS;
    return mReady && ma_node_attach_output_bus(&mNode.base, 0, destination, 0) == MA_SUCCESS;
  }

  ma_node* node() { return &mNode.base; }
  void publish(const AcousticParams& params) {
    const std::lock_guard lock(mMutex);
    mPending = params;
  }

private:
  struct Node { ma_node_base base{}; SpatialNode* owner = nullptr; } mNode;
  IPLDirectEffect mDirect = nullptr;
  IPLBinauralEffect mBinaural = nullptr;
  IPLHRTF mHrtf = nullptr;
  bool mReady = false;
  std::mutex mMutex;
  AcousticParams mPending, mCurrent;
  std::array<float, blockSize> mInput{}, mFiltered{}, mLeft{}, mRight{};
  int mPosition = 0;

  static void process(ma_node* node, const float** in, ma_uint32* countIn, float** out, ma_uint32* countOut) {
    auto& fx = *reinterpret_cast<Node*>(node)->owner;
    const auto count = std::min(*countIn, *countOut);
    // Steam Audio requires an exact block size, even if miniaudio requests a partial block.
    for (ma_uint32 i = 0; i < count; ++i) {
      const int p = fx.mPosition;
      out[0][2 * i] = fx.mLeft[p];
      out[0][2 * i + 1] = fx.mRight[p];
      fx.mInput[p] = in ? in[0][i] : 0.0f;
      if (++fx.mPosition == blockSize) {
        fx.renderBlock();
        fx.mPosition = 0;
      }
    }
    *countIn = *countOut = count;
  }

  void renderBlock() {
    // Never block the audio callback on the game thread. A missed update uses the last parameters.
    if (const std::unique_lock lock(mMutex, std::try_to_lock); lock.owns_lock()) mCurrent = mPending;
    IPLDirectEffectParams direct{};
    direct.flags = static_cast<IPLDirectEffectFlags>(IPL_DIRECTEFFECTFLAGS_APPLYDISTANCEATTENUATION |
        IPL_DIRECTEFFECTFLAGS_APPLYAIRABSORPTION | IPL_DIRECTEFFECTFLAGS_APPLYOCCLUSION |
        IPL_DIRECTEFFECTFLAGS_APPLYTRANSMISSION);
    direct.transmissionType = IPL_TRANSMISSIONTYPE_FREQDEPENDENT;
    direct.distanceAttenuation = mCurrent.distance;
    direct.occlusion = mCurrent.visibility;
    std::copy(mCurrent.air.begin(), mCurrent.air.end(), direct.airAbsorption);
    for (int band = 0; band < IPL_NUM_BANDS; ++band) {
      direct.transmission[band] = mCurrent.transmission[std::min(band, 2)];
    }
    float* in[] = {mInput.data()};
    float* filtered[] = {mFiltered.data()};
    float* stereo[] = {mLeft.data(), mRight.data()};
    IPLAudioBuffer input{1, blockSize, in}, mono{1, blockSize, filtered}, output{2, blockSize, stereo};
    iplDirectEffectApply(mDirect, &direct, &input, &mono);
    IPLBinauralEffectParams binaural{mCurrent.direction, IPL_HRTFINTERPOLATION_BILINEAR, 1.0f, mHrtf, nullptr};
    iplBinauralEffectApply(mBinaural, &binaural, &mono, &output);
  }
};

struct Stream {
  ma_resource_manager_data_source value{};
  bool ready = false;
  ~Stream() { if (ready) ma_resource_manager_data_source_uninit(&value); }
  bool open(ma_engine& engine, const std::string& path) {
    auto cfg = ma_resource_manager_data_source_config_init();
    const auto nativePath = fromUtf8(path);
    cfg.pFilePathW = nativePath.c_str();
    cfg.flags = MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_STREAM | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC;
    ready = ma_resource_manager_data_source_init_ex(ma_engine_get_resource_manager(&engine), &cfg, &value) == MA_SUCCESS;
    return ready;
  }
};

struct Voice {
  std::unique_ptr<SpatialNode> spatial; // sound must be detached before the downstream node is released
  Stream stream; // Uninit after Sound detaches from its data source.
  Sound sound;
};

struct Source {
  std::unique_ptr<Voice> voice;
  std::string file;
  std::string asset;
  std::string lastVariant;
  std::string eventAsset;
  std::string activeState;
  bool stateVoice = false;
  glm::vec3 transmission = defaultTransmission;
  glm::vec3 transmissionTarget = defaultTransmission;
  AudioSourceType type = AudioSourceType::sound3D;
  bool queued = false;
  bool preview = false;
  bool autoStarted = false;
  bool failed = false;
  bool hasPosition = false;
  glm::vec3 position{};
  float visibility = 1.0f;
  float rayCooldown = 0.0f;
  float visibilityTarget = 1.0f;
  float endTime = 0.0f;
  std::optional<float> gainOverride, pitchOverride;
  std::optional<bool> loopOverride;
  std::optional<glm::vec3> positionOverride;
  bool paused = false;
  float envelope = 1.0f;
  struct Fade { float from, to, elapsed, seconds; };
  std::optional<Fade> fade;
  std::optional<float> fadeInOnStart;
  std::string crossFadeFrom;
  void fadeTo(float to, float seconds) { fade = Fade{envelope, to, 0, seconds}; }
};

using Sources = std::map<std::string, Source, std::less<>>;
struct TemporaryVoice {
  std::weak_ptr<AssimpInstance> owner;
  std::string file;
  std::optional<glm::vec3> position;
  std::size_t bus = 1;
  Source source;
};
struct Emitter {
  std::weak_ptr<AssimpInstance> instance;
  Sources sources;
  bool seen = false;
  std::string_view activity{};
  bool grounded = false;
  bool levelContact = false;
  unsigned clip = static_cast<unsigned>(-1);
  float phase = 0.0f;
  float stepTimer = 0.0f;
};

AcousticParams wallAcoustics(const PhysXWorld& physics, const glm::vec3& listener, const glm::vec3& source,
                            const AssimpInstance* emitter, const AssimpInstance* listenerBody,
                            const AudioManager::SurfaceLookup& surfaceAt) {
  // Five short-spread rays approximate partial visibility near doorways and corners.
  const auto direction = source - listener;
  auto side = glm::cross(direction, glm::vec3(0, 1, 0));
  if (glm::dot(side, side) < 1e-6f) side = {1, 0, 0};
  side = 0.18f * glm::normalize(side);
  const glm::vec3 up(0, 0.18f, 0);
  const std::array<glm::vec3, 5> offsets{glm::vec3(0), side, -side, up, -up};
  AcousticParams result;
  glm::vec3 total(0.0f);
  int blocked = 0;
  for (const auto& offset : offsets) {
    if (const auto face = physics.traceAudioPath(listener, source + offset, emitter, listenerBody)) {
      const auto* material = *face >= 0 && surfaceAt ? surfaceAt(*face) : nullptr;
      auto bands = material ? material->transmission : defaultTransmission;
      for (int band = 0; band < 3; ++band) bands[band] = bounded(bands[band], 0, 1, defaultTransmission[band]);
      total += bands;
      ++blocked;
    }
  }
  result.visibility = 1.0f - blocked / static_cast<float>(offsets.size());
  if (blocked != 0) result.transmission = total / static_cast<float>(blocked);
  return result;
}
} // namespace

struct AudioManager::State {
  ma_engine engine{};
  bool engineReady = false, offline = false, scriptPlay = false;
  std::array<ma_sound_group, 3> buses{};
  std::size_t busCount = 0;
  std::array<std::optional<float>, 3> scriptBusGains;
  std::array<bool, 3> scriptBusMuted{};
  std::map<std::string, std::string, std::less<>> projectAudio;
  std::vector<TemporaryVoice> temporary;
  IPLContext context = nullptr;
  IPLHRTF hrtf = nullptr;
  std::unordered_map<const AssimpInstance*, Emitter> emitters;
  const Camera* previousCamera = nullptr;
  glm::vec3 previousListener{};
  bool wasPlaying = false;
  SoundAssetMap assets;
  std::shared_ptr<const SoundAssetMap> playSceneAssets;
  SurfaceLookup surfaceAt;
  std::set<std::pair<int, int>> contacts;
  std::set<std::pair<int, int>> triggers;
  std::mt19937 random{std::random_device{}()};

  std::string chooseFile(const AudioSourceSettings& settings, const Source& source) {
    for (const auto* key : std::array<const std::string*, 2>{&source.eventAsset, &settings.asset}) {
      if (key->empty()) continue;
      const SoundAsset* asset = nullptr;
      if (playSceneAssets) {
        const auto local = playSceneAssets->find(*key);
        if (local != playSceneAssets->end()) asset = &local->second;
      }
      if (!asset) {
        const auto authored = assets.find(*key);
        if (authored != assets.end()) asset = &authored->second;
      }
      if (!asset) continue;
      const auto& files = asset->files;
      std::vector<const std::string*> choices;
      for (const auto& file : files) if (!file.empty() && file != source.lastVariant) choices.push_back(&file);
      if (!choices.empty()) return *choices[std::uniform_int_distribution<std::size_t>(0, choices.size()-1)(random)];
      for (const auto& file : files) if (!file.empty()) return file;
    }
    return settings.file;
  }
  std::vector<std::string> playlist;
  std::unordered_map<std::string, std::string> musicPaths;
  std::unique_ptr<Sound> music, walk, run;
  Sound* footsteps = nullptr;
  int playlistPosition = 0;
  bool paused = false;

  ~State() {
    temporary.clear();
    emitters.clear();
    music.reset();
    walk.reset();
    run.reset();
    while (busCount) ma_sound_group_uninit(&buses[--busCount]);
    if (engineReady) ma_engine_uninit(&engine);
    if (hrtf) iplHRTFRelease(&hrtf);
    if (context) iplContextRelease(&context);
  }

  ma_sound_group* bus(AudioSourceType type) {
    if (type == AudioSourceType::music2D) return &buses[0];
    if (type == AudioSourceType::sound3D) return &buses[1];
    return &buses[2];
  }

  Emitter& addEmitter(const std::shared_ptr<AssimpInstance>& instance) {
    auto& entry = emitters[instance.get()];
    if (entry.instance.expired()) {
      entry = Emitter{};
      entry.instance = instance;
    }
    return entry;
  }

  Source* findSource(const AssimpInstance& instance, std::string_view name) {
    const auto e = emitters.find(&instance);
    if (e == emitters.end() || e->second.instance.expired()) return nullptr;
    const auto source = e->second.sources.find(name);
    return source == e->second.sources.end() ? nullptr : &source->second;
  }

  ma_node* attachSpatial(Voice& voice, bool spatial, ma_node* destination) {
    if (spatial && hrtf) {
      voice.spatial = std::make_unique<SpatialNode>();
      if (voice.spatial->init(engine, context, hrtf, destination)) return voice.spatial->node();
      voice.spatial.reset();
    }
    return destination;
  }
  static void configureFallback(ma_sound& sound) {
    ma_sound_set_attenuation_model(&sound, ma_attenuation_model_none);
    ma_sound_set_doppler_factor(&sound, 0.0f); // Doppler pitch is shared with the Steam Audio path.
  }
  std::unique_ptr<Voice> loadVoice(const AudioSourceSettings& settings, bool loop) {
    auto voice = std::make_unique<Voice>();
    const auto destination = attachSpatial(*voice, settings.isSpatial(), bus(settings.type));
    const bool fallback = settings.isSpatial() && !voice->spatial;
    // Streaming keeps long music and dialogue clips out of the decoded sound cache.
    if (!voice->sound.load(engine, settings.file, destination, settings.type != AudioSourceType::sound3D,
                           fallback, voice->spatial != nullptr, loop)) return {};
    if (fallback) configureFallback(voice->sound.value);
    return voice;
  }
};

AudioManager::AudioManager() = default;
AudioManager::~AudioManager() = default;

bool AudioManager::init(bool noDevice) {
  if (mState) return true;
  auto state = std::make_unique<State>();
  auto config = ma_engine_config_init();
  config.channels = 2;
  config.noDevice = noDevice ? MA_TRUE : MA_FALSE;
  state->offline = noDevice;
  config.sampleRate = sampleRate;
  config.periodSizeInFrames = blockSize;
  config.defaultVolumeSmoothTimeInPCMFrames = 2 * blockSize;
  const auto result = ma_engine_init(&config, &state->engine);
  if (result != MA_SUCCESS) {
    Logger::log(1, "Audio: miniaudio initialization failed (%s)\n", ma_result_description(result));
    return false;
  }
  state->engineReady = true;
  for (auto& bus : state->buses) {
    if (ma_sound_group_init(&state->engine, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &bus) != MA_SUCCESS) return false;
    ++state->busCount;
  }
  IPLContextSettings contextSettings{};
  contextSettings.version = STEAMAUDIO_VERSION;
  if (iplContextCreate(&contextSettings, &state->context) == IPL_STATUS_SUCCESS) {
    IPLAudioSettings audioSettings{sampleRate, blockSize};
    IPLHRTFSettings hrtfSettings{};
    hrtfSettings.type = IPL_HRTFTYPE_DEFAULT;
    hrtfSettings.volume = 1.0f;
    if (iplHRTFCreate(state->context, &audioSettings, &hrtfSettings, &state->hrtf) != IPL_STATUS_SUCCESS) {
      state->hrtf = nullptr;
    }
  }
  if (!state->hrtf) Logger::log(1, "Audio: Steam Audio HRTF unavailable; using miniaudio spatialization\n");
  mState = std::move(state);
  setMusicVolume(mMusicVolume);
  setSoundVolume(mSoundVolume);
  setDialogVolume(mDialogVolume);
  return true;
}

bool AudioManager::isInitialized() const { return mState != nullptr; }
void AudioManager::cleanup() { mState.reset(); }
bool AudioManager::renderOffline(std::span<float> samples) {
  if (!mState || !mState->offline || samples.empty() || samples.size() % 2 != 0) return false;
  return ma_engine_read_pcm_frames(&mState->engine, samples.data(), samples.size() / 2, nullptr) == MA_SUCCESS;
}

void AudioManager::clearScene() {
  if (!mState) return;
  clearSceneVoices();
  mState->playSceneAssets.reset();
  mState->projectAudio.clear();
  mState->scriptPlay = false;
  mState->scriptBusGains = {};
  mState->scriptBusMuted = {};
  for (std::size_t i = 0; i < 3; ++i) refreshBus(i);
}

void AudioManager::clearSceneVoices() {
  if (!mState) return;
  mState->temporary.clear();
  mState->emitters.clear();
  mState->previousCamera = nullptr;
  mState->wasPlaying = false;
  mState->contacts.clear();
  mState->triggers.clear();
  stopFootsteps();
}

bool AudioManager::supportsPersistentSources(const AudioSourceSettingsMap& sources) {
  return std::ranges::all_of(sources, [](const auto& entry) {
    const auto& source = entry.second;
    return !source.isSpatial() && !source.file.empty() && source.asset.empty() &&
        source.event.empty() && source.stateLoop.empty();
  });
}

void AudioManager::replacePlaySceneAudio(std::shared_ptr<const SoundAssetMap> assets,
                                        std::span<const AssimpInstance* const> retained) {
  if (!mState || !mState->scriptPlay) return;
  auto& state = *mState;
  state.temporary.clear();
  std::erase_if(state.emitters, [&](const auto& entry) {
    if (std::ranges::find(retained, entry.first) == retained.end()) return true;
    const auto owner = entry.second.instance.lock();
    return !owner || owner->scriptInactive || !supportsPersistentSources(owner->getAudioSources());
  });
  // Contacts and listener history belong to the outgoing scene. Keep wasPlaying
  // so the next update does not reset named voices on the retained emitters.
  state.previousCamera = nullptr;
  state.contacts.clear();
  state.triggers.clear();
  stopFootsteps();
  state.playSceneAssets = std::move(assets);
}

void AudioManager::beginPlay(const std::filesystem::path& project) {
  if (!mState) return;
  clearScene();
  mState->scriptPlay = true;
  if (project.empty()) return;
  namespace fs = std::filesystem;
  std::error_code ec;
  const auto root = fs::canonical(project, ec);
  if (ec) return;
  const auto assets = root / "Assets";
  if (fs::weakly_canonical(assets, ec) != assets || ec) return;
  // Bounded discovery at Play start, never in a playback callback.
  unsigned visited = 0;
  for (fs::recursive_directory_iterator it(assets, fs::directory_options::skip_permission_denied, ec), end;
       !ec && it != end && visited++ < 4096; it.increment(ec)) {
    if (it.depth() >= 12) it.disable_recursion_pending();
    const auto path = it->path();
    std::error_code typeError;
    if (it->is_directory(typeError)) {
      if (fs::weakly_canonical(path, typeError) != path || typeError) it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file(typeError)) continue;
    auto ext = utf8(path.extension());
    for (auto& ch : ext) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    if (ext != ".wav" && ext != ".ogg" && ext != ".flac" && ext != ".mp3") continue;
    const auto key = utf8(path.lexically_relative(assets));
    if (const auto file = prefab::ResolveAsset(root, key)) mState->projectAudio.emplace(key, utf8(*file));
  }
}

bool AudioManager::queueOneShot(const std::shared_ptr<AssimpInstance>& owner, std::string_view reference,
                                std::optional<glm::vec3> position, ScriptAudioBus bus) {
  const auto index = busIndex(bus);
  if (!mState || !mState->scriptPlay || !owner || owner->scriptInactive || !index ||
      (position && !finite(*position)) || mState->temporary.size() >= maxTemporaryVoices) return false;
  const auto file = mState->projectAudio.find(reference);
  if (file == mState->projectAudio.end()) return false;
  mState->temporary.push_back({owner, file->second, position, *index});
  return true;
}
std::size_t AudioManager::temporaryVoiceCount() const { return mState ? mState->temporary.size() : 0; }

std::optional<float> AudioManager::sourceVolume(const AssimpInstance& owner, std::string_view name) const {
  if (!mState) return {};
  const auto& authored = owner.getAudioSources();
  const auto found = authored.find(std::string(name));
  if (found == authored.end()) return {};
  const auto* source = mState->findSource(owner, name);
  if (source && source->gainOverride) return source->gainOverride;
  return bounded(found->second.volume, 0, 2, 1);
}

std::optional<float> AudioManager::scriptBusVolume(ScriptAudioBus bus) const {
  const auto index = busIndex(bus);
  if (!mState || !index) return {};
  const std::array gains{mMusicVolume, mSoundVolume, mDialogVolume};
  return mState->scriptBusGains[*index].value_or(gains[*index] / 128.0f);
}
void AudioManager::refreshBus(std::size_t index) {
  if (!mState) return;
  const std::array gains{mMusicVolume, mSoundVolume, mDialogVolume};
  const auto volume = mState->scriptBusGains[index].value_or(gains[index] / 128.0f);
  ma_sound_group_set_volume(&mState->buses[index], mState->scriptBusMuted[index] ? 0.0f : volume);
}

bool AudioManager::applyScriptAudio(const std::shared_ptr<AssimpInstance>& owner, const scripting::detail::AudioCommand& c) {
  using Op = scripting::detail::AudioOp;
  if (!mState || !mState->scriptPlay || !owner || owner->scriptInactive) return false;
  if (c.op == Op::BusVolume || c.op == Op::BusMute) {
    const auto index = busIndex(c.bus);
    if (!index) return false;
    if (c.op == Op::BusVolume) {
      if (!std::isfinite(c.value) || c.value < 0 || c.value > 2) return false;
      mState->scriptBusGains[*index] = c.value;
    } else mState->scriptBusMuted[*index] = c.flag;
    refreshBus(*index);
    return true;
  }
  if (c.name.empty() || c.name.size() > 256 || c.destination.size() > 256) return false;
  const std::string name(c.name);
  const auto& configs = owner->getAudioSources();
  const auto it = configs.find(name);
  if (it == configs.end()) return false;
  auto& sources = mState->addEmitter(owner).sources;
  auto& source = sources[name];
  auto* live = source.voice ? &source.voice->sound.value : nullptr;
  const auto status = getSourceState(*owner, name);
  const bool durationValid = std::isfinite(c.value) && c.value >= 0.001f && c.value <= 120;
  switch (c.op) {
    case Op::Pause:
      if (status != SourceState::playing || ma_sound_stop(live) != MA_SUCCESS) return false;
      source.paused = true;
      return true;
    case Op::Resume:
      if (status != SourceState::paused || !source.voice->sound.start()) return false;
      source.paused = false;
      source.hasPosition = false;
      return true;
    case Op::Pitch:
      if (!std::isfinite(c.value) || c.value < 0.25f || c.value > 4) return false;
      source.pitchOverride = c.value;
      return true;
    case Op::Loop:
      source.loopOverride = c.flag;
      return true;
    case Op::Position:
      if (!it->second.isSpatial() || !finite(c.position)) return false;
      source.positionOverride = c.position;
      source.hasPosition = false;
      source.rayCooldown = 0;
      return true;
    case Op::FadeIn:
      if (!durationValid || !playSource(owner, name)) return false;
      source.fadeInOnStart = c.value;
      return true;
    case Op::FadeOut:
      if (!durationValid || status != SourceState::playing) return false;
      source.fadeTo(0, c.value);
      return true;
    case Op::CrossFade: {
      if (!durationValid || status != SourceState::playing || c.destination == name) return false;
      const std::string to(c.destination);
      if (!playSource(owner, to)) return false;
      auto& destination = sources.at(to);
      destination.fadeInOnStart = c.value;
      destination.crossFadeFrom = name;
      return true;
    }
    default: return false;
  }
}

bool AudioManager::playSource(const std::shared_ptr<AssimpInstance>& instance, const std::string& name) {
  if (!mState || !instance) return false;
  const auto& settings = instance->getAudioSources();
  const auto config = settings.find(name);
  if (config == settings.end() || (config->second.file.empty() && config->second.asset.empty())) return false;
  auto& source = mState->addEmitter(instance).sources[name];
  source.queued = true;
  source.eventAsset.clear();
  source.failed = source.paused = false;
  source.fadeInOnStart.reset();
  source.crossFadeFrom.clear();
  return true;
}

void AudioManager::stopSource(const AssimpInstance& instance, const std::string& name) {
  if (!mState) return;
  if (auto* source = mState->findSource(instance, name)) {
    source->voice.reset();
    source->queued = source->failed = source->paused = false;
    source->fade.reset();
    source->fadeInOnStart.reset();
    source->crossFadeFrom.clear();
    source->envelope = 1.0f;
    source->autoStarted = true;
  }
}

AudioManager::SourceState AudioManager::getSourceState(const AssimpInstance& instance, std::string_view name) const {
  if (auto* source = mState ? mState->findSource(instance, name) : nullptr) {
    if (source->queued) return SourceState::queued;
    if (source->failed) return SourceState::loadFailed;
    if (source->voice && !ma_sound_at_end(&source->voice->sound.value)) {
      if (source->paused) return SourceState::paused;
      if (ma_sound_is_playing(&source->voice->sound.value)) return SourceState::playing;
    }
  }
  return SourceState::stopped;
}

bool AudioManager::setSourceVolume(const std::shared_ptr<AssimpInstance>& instance, const std::string& name, float gain) {
  if (!mState || !instance || !instance->getAudioSources().contains(name) || !std::isfinite(gain)) return false;
  mState->addEmitter(instance).sources[name].gainOverride = std::clamp(gain, 0.0f, 2.0f);
  return true;
}

void AudioManager::resetSourceVolume(const AssimpInstance& instance, const std::string& name) {
  if (auto* source = mState ? mState->findSource(instance, name) : nullptr) source->gainOverride.reset();
}

namespace {
constexpr std::array<std::string_view, static_cast<std::size_t>(moveState::NUM)> activities{
    "idle", "walk", "run", "hop", "jump", "punch", "pick", "roll", "kick", "interact", "wave"};
}

bool AudioManager::emitEvent(const std::shared_ptr<AssimpInstance>& instance, std::string_view event) {
  if (!mState || !instance || event.empty()) return false;
  bool matched = false;
  for (const auto& [name, settings] : instance->getAudioSources()) {
    if (!settings.stateLoop.empty() || settings.event != event) continue;
    auto& source = mState->addEmitter(instance).sources[name];
    if (!source.queued) { source.fadeInOnStart.reset(); source.crossFadeFrom.clear(); }
    source.queued = true;
    source.eventAsset.clear();
    matched = true;
  }
  return matched;
}

bool AudioManager::hasFootstepBinding(const AssimpInstance& instance) const {
  for (const auto& [name, settings] : instance.getAudioSources()) {
    if (settings.event == "footstep" || settings.event == "footstep.walk" || settings.event == "footstep.run" ||
        settings.stateLoop == "walk" || settings.stateLoop == "run") return true;
  }
  return false;
}

void AudioManager::setSoundAssets(const SoundAssetMap& assets) { if (mState) mState->assets = assets; }
void AudioManager::setSurfaceLookup(SurfaceLookup lookup) { if (mState) mState->surfaceAt = std::move(lookup); }

void AudioManager::updateEvents(const std::vector<std::shared_ptr<AssimpInstance>>& instances, const PhysXWorld& physics,
                                float dt, const SurfaceLookup& surfaceAt) {
  if (!mState) return;
  auto contacts = physics.getInstanceContacts();
  for (const auto& pair : contacts) {
    if (mState->contacts.contains(pair)) continue;
    for (int id : {pair.first, pair.second}) {
      if (id > 0 && static_cast<std::size_t>(id) < instances.size()) {
        emitEvent(instances[id], "collision.begin");
        emitEvent(instances[id], "collision.object");
      }
    }
  }
  mState->contacts = std::move(contacts);
  auto triggers = physics.getTriggerOverlaps();
  const auto emitTrigger = [&](const std::pair<int, int>& pair, std::string_view event) {
    if (pair.first > 0 && static_cast<std::size_t>(pair.first) < instances.size()) emitEvent(instances[pair.first], event);
  };
  for (const auto& pair : triggers) {
    if (!mState->triggers.contains(pair)) emitTrigger(pair, "trigger.enter");
  }
  for (const auto& pair : mState->triggers) {
    if (!triggers.contains(pair)) emitTrigger(pair, "trigger.exit");
  }
  mState->triggers = std::move(triggers);
  for (std::size_t i = 1; i < instances.size(); ++i) {
    const auto& instance = instances[i];
    if (!instance || instance->scriptInactive || instance->getAudioSources().empty()) continue;
    auto& entry = mState->addEmitter(instance);
    const auto index = static_cast<std::size_t>(instance->getAudioMoveState());
    const auto activity = index < activities.size() ? activities[index] : activities.front();
    const int groundFace = instance->getCurrentGroundTriangleIndex();
    const auto model = instance->getModel();
    const bool hasCollider = model && model->getPhysXSettings().hasSimulationShape();
    const bool usesFootstep = activity == "walk" || activity == "run" || !instance->getAudioAnimationMarkers().empty();
    const auto fallbackFloor = !hasCollider && usesFootstep ?
        physics.raycastLevel(instance->getWorldPosition() + glm::vec3(0, 0.12f, 0), 0.32f) : std::nullopt;
    const bool grounded = instance->isAudioGrounded() || (fallbackFloor && fallbackFloor->normal.y > 0.5f);
    const int footstepFace = groundFace >= 0 ? groundFace : (fallbackFloor ? fallbackFloor->triangleIndex : -1);
    const auto step = [&](std::string_view event) {
      if (!emitEvent(instance, event)) return;
      const auto* surface = footstepFace >= 0 && surfaceAt ? surfaceAt(footstepFace) : nullptr;
      if (!surface || surface->footstepAsset.empty()) return;
      for (const auto& [name, settings] : instance->getAudioSources()) {
        if (settings.event == event && settings.stateLoop.empty()) entry.sources[name].eventAsset = surface->footstepAsset;
      }
    };
    if (entry.activity != activity) {
      if (!entry.activity.empty()) emitEvent(instance, "leave." + std::string(entry.activity));
      emitEvent(instance, "enter." + std::string(activity));
      entry.activity = activity;
      entry.stepTimer = 0.0f;
    }
    const bool levelContact = physics.hasLevelContact(instance.get());
    if (levelContact && !entry.levelContact) {
      emitEvent(instance, "collision.begin");
      emitEvent(instance, "collision.level");
    }
    if (grounded && !entry.grounded && mState->wasPlaying) emitEvent(instance, "land");
    entry.levelContact = levelContact;
    entry.grounded = grounded;

    const unsigned clip = instance->getAudioClip();
    const float duration = model && clip < model->getAnimClips().size() ? model->getMaxClipDuration() : 0.0f;
    const float time = instance->getAudioClipTime();
    bool markerFootstep = false;
    if (duration > 0.0f && std::isfinite(time)) {
      const float phase = std::clamp(time / duration, 0.0f, 1.0f);
      for (const auto& marker : instance->getAudioAnimationMarkers()) {
        if (marker.clip < 0 || static_cast<unsigned>(marker.clip) != clip || marker.event.empty()) continue;
        const bool foot = marker.event == "footstep" || marker.event == "footstep.walk" || marker.event == "footstep.run";
        markerFootstep |= foot && (marker.event == "footstep" ||
            (marker.event == "footstep.walk" && activity == "walk") || (marker.event == "footstep.run" && activity == "run"));
        const float at = marker.phase;
        if (!std::isfinite(at) || at < 0.0f || at > 1.0f) continue;
        // The animation lookup resamples every clip to the shared model timeline.
        const bool crossed = entry.clip != clip ? (at == 0.0f || at == phase) :
            (phase >= entry.phase ? at > entry.phase && at <= phase : at > entry.phase || at <= phase);
        if (!crossed) continue;
        if (foot) { if (grounded) step(marker.event); }
        else emitEvent(instance, marker.event);
      }
      entry.phase = phase;
      entry.clip = clip;
    }
    if (!markerFootstep && grounded && instance->isAudioMoving() && (activity == "walk" || activity == "run")) {
      entry.stepTimer -= dt;
      if (entry.stepTimer <= 0.0f) {
        step("footstep");
        step(activity == "walk" ? "footstep.walk" : "footstep.run");
        entry.stepTimer = activity == "walk" ? 0.48f : 0.3f;
      }
    } else {
      entry.stepTimer = 0.0f;
    }
  }
}

namespace {
template<class State> void updateVoice(State& state, Source& source, const AudioSourceSettings& settings,
    const PhysXWorld& physics, const AssimpInstance* emitter, const AssimpInstance* listenerBody,
    glm::vec3 position, glm::vec3 listener, glm::vec3 forward, glm::vec3 up, glm::vec3 listenerVelocity,
    float dt, bool listenerValid, bool cameraChanged, bool start) {
  auto& sound = source.voice->sound.value;
  float gain = source.gainOverride.value_or(bounded(settings.volume, 0, 2, 1));
  float dopplerPitch = 1.0f;
  if (settings.isSpatial() && listenerValid) {
    if (!finite(position)) position = listener;
    const auto relative = position - listener;
    const float distance = glm::length(relative);
    const float nearDistance = bounded(settings.minDistance, 0.1f, 9999.0f, 1.0f);
    const float farDistance = bounded(settings.maxDistance, nearDistance + 0.1f, 10000.0f, std::max(nearDistance + 0.1f, 50.0f));
    const float fade = std::clamp((farDistance - distance) / std::max(0.1f, 0.15f * (farDistance - nearDistance)), 0.0f, 1.0f);
    const auto sourceVelocity = source.hasPosition && !cameraChanged ? velocity(source.position, position, dt) : glm::vec3(0);
    source.position = position;
    source.hasPosition = true;
    const auto direction = distance > 0.001f ? relative / distance : forward;
    const float factor = bounded(settings.doppler, 0.0f, 2.0f, 1.0f);
    const float pitch = std::clamp((343.0f + factor * glm::dot(listenerVelocity, direction)) /
                                   (343.0f + factor * glm::dot(sourceVelocity, direction)), 0.5f, 2.0f);
    dopplerPitch = pitch;

    source.rayCooldown -= dt;
    if (!settings.occlusion || distance >= farDistance) {
      source.visibilityTarget = 1.0f;
      source.rayCooldown = 0.0f;
    } else if (start || cameraChanged || source.rayCooldown <= 0.0f) {
      const auto wall = wallAcoustics(physics, listener, position, emitter, listenerBody, state.surfaceAt);
      source.visibilityTarget = wall.visibility;
      source.transmissionTarget = wall.transmission;
      source.rayCooldown = 0.08f;
    }
    const float smooth = (start || cameraChanged) ? 1.0f : 1.0f - std::exp(-12.0f * dt);
    source.visibility = glm::mix(source.visibility, source.visibilityTarget, smooth);
    source.transmission = glm::mix(source.transmission, source.transmissionTarget, smooth);
    if (source.voice->spatial) {
      AcousticParams params;
      const auto s = toIPL(position), l = toIPL(listener);
      if (distance > 0.001f) params.direction = iplCalculateRelativeDirection(state.context, s, l, toIPL(forward), toIPL(up));
      IPLDistanceAttenuationModel falloff{IPL_DISTANCEATTENUATIONTYPE_INVERSEDISTANCE, nearDistance};
      params.distance = iplDistanceAttenuationCalculate(state.context, s, l, &falloff) * fade;
      IPLAirAbsorptionModel air{};
      air.type = IPL_AIRABSORPTIONTYPE_DEFAULT;
      iplAirAbsorptionCalculate(state.context, s, l, &air, params.air.data());
      params.visibility = source.visibility;
      params.transmission = source.transmission;
      source.voice->spatial->publish(params);
    } else {
      ma_sound_set_position(&sound, position.x, position.y, position.z);
      gain *= fade * nearDistance / std::max(nearDistance, distance) * glm::mix(source.transmission.y, 1.0f, source.visibility);
    }
  } else if (settings.isSpatial()) {
    gain = 0.0f;
  }
  ma_sound_set_pitch(&sound, std::clamp(source.pitchOverride.value_or(1.0f) * dopplerPitch, 0.125f, 8.0f));
  ma_sound_set_volume(&sound, gain * source.envelope);
}
}

void AudioManager::updateScene(const std::vector<std::shared_ptr<AssimpInstance>>& instances, Camera& camera,
                               const PhysXWorld& physics, float dt, bool playing) {
  if (!mState) return;
  dt = std::isfinite(dt) ? std::max(dt, 0.0f) : 0.0f;
  auto& state = *mState;
  if (playing) updateEvents(instances, physics, dt, state.surfaceAt);
  else if (state.wasPlaying) {
    state.contacts.clear();
    state.triggers.clear();
    for (auto& [instance, entry] : state.emitters) {
      entry.activity = {};
      entry.grounded = entry.levelContact = false;
      entry.clip = static_cast<unsigned>(-1);
      entry.stepTimer = 0.0f;
    }
  }
  const auto listener = camera.getWorldPosition();
  const auto forward = camera.mViewDirection;
  const auto up = camera.mUpDirection;
  const bool listenerValid = finite(listener) && finite(forward) && finite(up) &&
      glm::dot(forward, forward) > 0.5f && glm::dot(up, up) > 0.5f;
  const auto listenerBody = camera.getCameraType() == cameraType::free ? nullptr : camera.getActiveFollowTarget();
  const bool cameraChanged = state.previousCamera != &camera || state.wasPlaying != playing;
  const auto listenerVelocity = listenerValid && !cameraChanged ? velocity(state.previousListener, listener, dt) : glm::vec3(0);
  if (listenerValid) {
    ma_engine_listener_set_position(&state.engine, 0, listener.x, listener.y, listener.z);
    ma_engine_listener_set_direction(&state.engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&state.engine, 0, up.x, up.y, up.z);
    state.previousListener = listener;
  }
  state.previousCamera = listenerValid ? &camera : nullptr;
  for (auto& item : state.emitters) item.second.seen = false;

  // Index zero is the renderer's sentinel, not a GameObject.
  for (std::size_t i = 1; i < instances.size(); ++i) {
    const auto& instance = instances[i];
    if (!instance || instance->scriptInactive || instance->getAudioSources().empty()) continue;
    auto& entry = state.addEmitter(instance);
    entry.seen = true;
    const auto& configs = instance->getAudioSources();
    std::erase_if(entry.sources, [&](const auto& item) { return !configs.contains(item.first); });
    std::vector<std::pair<std::string, float>> crossFades;
    for (const auto& [name, settings] : configs) {
      auto& source = entry.sources[name];
      if (state.wasPlaying != playing) {
        source.voice.reset();
        source.autoStarted = false;
        source.activeState.clear();
        source.hasPosition = false;
      }
      if (source.file != settings.file || source.asset != settings.asset || source.type != settings.type) {
        source.voice.reset();
        source.file = settings.file;
        source.asset = settings.asset;
        source.activeState.clear();
        source.type = settings.type;
        source.autoStarted = source.failed = source.hasPosition = false;
      }
      const bool stateActive = playing && !settings.stateLoop.empty() && settings.stateLoop == entry.activity;
      if (source.stateVoice && (!stateActive || source.activeState != settings.stateLoop)) source.voice.reset();
      const bool stateStart = stateActive && source.activeState != settings.stateLoop;
      if (stateActive) source.activeState = settings.stateLoop;
      else source.activeState.clear();
      const bool autoPlay = playing && settings.stateLoop.empty() && settings.event.empty() && settings.playOnStart && !source.autoStarted &&
          (!settings.asset.empty() || !settings.file.empty());
      const bool start = source.queued || stateStart || autoPlay;
      std::optional<float> fadeIn;
      std::string crossFrom;
      if (start) {
        fadeIn = std::exchange(source.fadeInOnStart, {});
        crossFrom = std::exchange(source.crossFadeFrom, {});
        source.paused = false;
        source.envelope = fadeIn ? 0.0f : 1.0f;
        source.fade.reset();
        if (fadeIn) source.fadeTo(1, *fadeIn);
        source.preview = !playing;
        source.autoStarted = playing;
        source.queued = false;
        // Recreate the DSP on retrigger so the previous clip cannot leak into this one.
        source.voice.reset();
        auto clip = settings;
        clip.file = state.chooseFile(settings, source);
        source.eventAsset.clear();
        source.lastVariant = clip.file;
        source.stateVoice = stateActive;
        const bool repeat = !source.preview && source.loopOverride.value_or(stateActive || (settings.event.empty() && settings.loop));
        if (!clip.file.empty()) source.voice = state.loadVoice(clip, repeat);
        source.failed = !source.voice;
        source.hasPosition = false;
        source.endTime = 0.0f;
      }
      if (!source.voice) continue;
      auto& sound = source.voice->sound.value;
      if (!start && ma_sound_at_end(&sound)) {
        // Let the short HRTF/filter tail drain before detaching the graph nodes.
        source.endTime += dt;
        if (source.endTime >= 0.08f) source.voice.reset();
        continue;
      }
      const bool loop = !source.preview && source.loopOverride.value_or(stateActive || (settings.event.empty() && settings.loop));
      if ((ma_sound_is_looping(&sound) != MA_FALSE) != loop) ma_sound_set_looping(&sound, loop);
      if (!start && !source.paused && source.fade) {
        auto& fade = *source.fade;
        fade.elapsed = std::min(fade.elapsed + dt, fade.seconds);
        source.envelope = std::lerp(fade.from, fade.to, fade.elapsed / fade.seconds);
        if (fade.elapsed == fade.seconds) {
          const bool stop = fade.to == 0;
          source.fade.reset();
          if (stop) {
            source.voice.reset();
            source.envelope = 1;
            continue;
          }
        }
      }
      const auto position = source.positionOverride.value_or(instance->getWorldPosition() +
          (finite(settings.offset) ? settings.offset : glm::vec3(0)));
      updateVoice(state, source, settings, physics, instance.get(), listenerBody.get(), position,
          listener, forward, up, listenerVelocity, dt, listenerValid, cameraChanged, start);
      if (start) {
        if (!source.voice->sound.start()) { source.voice.reset(); source.failed = true; }
        else if (fadeIn && !crossFrom.empty()) crossFades.emplace_back(std::move(crossFrom), *fadeIn);
      }
    }
    for (const auto& [from, seconds] : crossFades) {
      auto* source = state.findSource(*instance, from);
      if (source && getSourceState(*instance, from) == SourceState::playing) source->fadeTo(0, seconds);
    }
  }
  std::erase_if(state.emitters, [](const auto& item) { return !item.second.seen; });

  const auto temporaryOwnerLive = [&instances](const auto& owner) {
    return owner && !owner->scriptInactive && std::ranges::find(instances, owner) != instances.end();
  };
  unsigned streamBudget = 8;
  std::erase_if(state.temporary, [&](auto& shot) {
    const auto owner = shot.owner.lock();
    if (!playing || !temporaryOwnerLive(owner)) return true;
    auto& source = shot.source;
    if (!source.voice) {
      if (!streamBudget) return false;
      --streamBudget;
      source.voice = std::make_unique<Voice>();
      // Queue decoding through miniaudio's resource worker without waiting for metadata.
      if (!source.voice->stream.open(state.engine, shot.file)) return true;
    }
    auto& voice = *source.voice;
    const auto result = ma_resource_manager_data_source_result(&voice.stream.value);
    if (result == MA_BUSY) return false;
    if (result != MA_SUCCESS) {
      Logger::log(1, "Audio: one-shot load failed for '%s' (%s)\n", shot.file.c_str(), ma_result_description(result));
      return true;
    }
    const bool start = !voice.sound.ready;
    if (start) {
      auto* destination = state.attachSpatial(voice, shot.position.has_value(), &state.buses[shot.bus]);
      const bool fallback = shot.position && !voice.spatial;
      if (!voice.sound.attach(state.engine, reinterpret_cast<ma_data_source*>(&voice.stream.value), destination,
                              fallback, voice.spatial != nullptr)) return true;
      if (fallback) State::configureFallback(voice.sound.value);
    }
    if (!start && ma_sound_at_end(&voice.sound.value)) {
      source.endTime += dt;
      return source.endTime >= 0.08f;
    }
    AudioSourceSettings settings;
    settings.type = shot.position ? AudioSourceType::sound3D : AudioSourceType::dialog2D;
    updateVoice(state, source, settings, physics, nullptr, listenerBody.get(), shot.position.value_or(listener),
        listener, forward, up, listenerVelocity, dt, listenerValid, cameraChanged, start);
    return start && !voice.sound.start();
  });
  state.wasPlaying = playing;
}

bool AudioManager::loadMusicFromFolder(std::string folderName, std::string extension) {
  if (!mState) return false;
  if (!extension.empty() && extension.front() != '.') extension.insert(extension.begin(), '.');
  bool loaded = false;
  std::error_code error;
  for (std::filesystem::directory_iterator it(fromUtf8(folderName), error), end;
       !error && it != end; it.increment(error)) {
    auto suffix = utf8(it->path().extension());
    std::transform(suffix.begin(), suffix.end(), suffix.begin(), [](unsigned char ch) {
      return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
    });
    if (suffix == extension && it->is_regular_file(error)) {
      loaded = loadMusicTitle(utf8(it->path())) || loaded;
    }
  }
  return loaded;
}

bool AudioManager::loadMusicTitle(std::string fileName) {
  if (!mState) return false;
  const auto title = utf8(fromUtf8(fileName).filename());
  std::error_code error;
  if (!std::filesystem::is_regular_file(fromUtf8(fileName), error)) return false;
  if (mState->musicPaths.try_emplace(title, std::move(fileName)).second) mState->playlist.push_back(title);
  return true;
}

std::vector<std::string> AudioManager::getPlayList() const { return mState ? mState->playlist : std::vector<std::string>{}; }

void AudioManager::shuffleMusicTitles() {
  if (!mState) return;
  const auto title = getCurrentTitle();
  std::mt19937 random{std::random_device{}()};
  auto& list = mState->playlist;
  std::shuffle(list.begin(), list.end(), random);
  const auto it = std::find(list.begin(), list.end(), title);
  mState->playlistPosition = it == list.end() ? 0 : static_cast<int>(it - list.begin());
}

void AudioManager::clearAllMusic() {
  if (!mState) return;
  stopMusic();
  mState->playlist.clear();
  mState->musicPaths.clear();
  mState->playlistPosition = 0;
}

void AudioManager::setMusicVolume(int volume) {
  mMusicVolume = std::clamp(volume, 0, 128);
  refreshBus(0);
}
void AudioManager::setSoundVolume(int volume) {
  mSoundVolume = std::clamp(volume, 0, 128);
  refreshBus(1);
}
void AudioManager::setDialogVolume(int volume) {
  mDialogVolume = std::clamp(volume, 0, 128);
  refreshBus(2);
}
int AudioManager::getMusicVolume() const { return mMusicVolume; }
int AudioManager::getSoundVolume() const { return mSoundVolume; }
int AudioManager::getDialogVolume() const { return mDialogVolume; }

void AudioManager::doPlayMusic(int step) {
  if (!mState || mState->playlist.empty()) return;
  stopMusic();
  auto& state = *mState;
  const auto count = static_cast<int>(state.playlist.size());
  for (int attempt = 0; attempt < count; ++attempt) {
    auto sound = std::make_unique<Sound>();
    const auto& path = state.musicPaths.at(state.playlist[state.playlistPosition]);
    if (sound->load(state.engine, path, &state.buses[0], true)) {
      sound->start();
      state.music = std::move(sound);
      return;
    }
    state.playlistPosition = (state.playlistPosition + step + count) % count;
  }
}

void AudioManager::playRandomMusic() {
  if (!mState || mState->playlist.empty()) return;
  shuffleMusicTitles();
  mState->playlistPosition = 0;
  doPlayMusic(1);
}
void AudioManager::playTitle(std::string title) {
  if (!mState) return;
  const auto it = std::find(mState->playlist.begin(), mState->playlist.end(), title);
  if (it == mState->playlist.end()) return;
  mState->playlistPosition = static_cast<int>(it - mState->playlist.begin());
  doPlayMusic(1);
}
void AudioManager::playNextTitle() {
  if (!mState || mState->playlist.empty()) return;
  mState->playlistPosition = (mState->playlistPosition + 1) % static_cast<int>(mState->playlist.size());
  doPlayMusic(1);
}
void AudioManager::playPrevTitle() {
  if (!mState || mState->playlist.empty()) return;
  const auto count = static_cast<int>(mState->playlist.size());
  mState->playlistPosition = (mState->playlistPosition + count - 1) % count;
  doPlayMusic(-1);
}
void AudioManager::pauseMusic(bool pause) {
  if (!mState || !mState->music || pause == mState->paused) return;
  mState->paused = pause;
  if (pause) ma_sound_stop(&mState->music->value);
  else ma_sound_start(&mState->music->value);
}
void AudioManager::stopMusic() {
  if (!mState) return;
  mState->music.reset();
  mState->paused = false;
}
std::string AudioManager::getCurrentTitle() const {
  return !mState || mState->playlist.empty() ? std::string{} : mState->playlist[mState->playlistPosition];
}
bool AudioManager::isMusicPaused() const { return mState && mState->paused; }
bool AudioManager::isMusicPlaying() const { return mState && mState->music; }
void AudioManager::updateMusic() {
  if (isMusicPlaying() && !isMusicPaused() && ma_sound_at_end(&mState->music->value)) playNextTitle();
}

bool AudioManager::loadWalkFootsteps(std::string fileName) {
  if (!mState) return false;
  auto sound = std::make_unique<Sound>();
  if (!sound->load(mState->engine, fileName, &mState->buses[1], false)) return false;
  if (mState->footsteps == mState->walk.get()) stopFootsteps();
  mState->walk = std::move(sound);
  return true;
}
bool AudioManager::loadRunFootsteps(std::string fileName) {
  if (!mState) return false;
  auto sound = std::make_unique<Sound>();
  if (!sound->load(mState->engine, fileName, &mState->buses[1], false)) return false;
  if (mState->footsteps == mState->run.get()) stopFootsteps();
  mState->run = std::move(sound);
  return true;
}
void AudioManager::playFootsteps(bool run, bool looping) {
  if (!mState) return;
  auto* sound = (run ? mState->run : mState->walk).get();
  if (!sound || (mState->footsteps == sound && ma_sound_is_playing(&sound->value))) return;
  stopFootsteps();
  mState->footsteps = sound;
  sound->restart(looping);
}
void AudioManager::playWalkFootsteps(bool looping) { playFootsteps(false, looping); }
void AudioManager::playRunFootsteps(bool looping) { playFootsteps(true, looping); }
void AudioManager::stopFootsteps() {
  if (!mState || !mState->footsteps) return;
  ma_sound_stop(&mState->footsteps->value);
  mState->footsteps = nullptr;
}
