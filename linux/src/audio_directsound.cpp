#include "linux_port/native_audio_factory.h"
#include "linux_port/native_com.h"
#include "linux_port/win32_sync.h"
#include "linux_port/native_primitives.h"
#include "linux_port/audio_backend.h"
#include "ole2.h"
#include "mmreg.h"
#include "dsound.h"
#include "unknwn.h"
#include <mutex>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace {

constexpr HRESULT kPointer = static_cast<HRESULT>(0x80004003u);

bool valid_pcm_format(const WAVEFORMATEX& format) {
  const bool pcm = format.wFormatTag == WAVE_FORMAT_PCM &&
      (format.wBitsPerSample == 8 || format.wBitsPerSample == 16 ||
       format.wBitsPerSample == 24 || format.wBitsPerSample == 32);
  const bool ieee = format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT && format.wBitsPerSample == 32;
  return (format.nChannels == 1 || format.nChannels == 2) && (pcm || ieee) &&
      format.nSamplesPerSec != 0 &&
      format.nBlockAlign == format.nChannels * (format.wBitsPerSample / 8u) &&
      std::uint64_t(format.nSamplesPerSec) * format.nBlockAlign == format.nAvgBytesPerSec;
}

bool guid_equal(const GUID& a, const GUID& b) {
  return a == b;
}

static bool valid_ds3d_apply(DWORD dwApply) {
  return dwApply == DS3D_IMMEDIATE || dwApply == DS3D_DEFERRED;
}

struct ListenerState {
  float x{0}, y{0}, z{0};
  float vx{0}, vy{0}, vz{0};
  float front_x{0}, front_y{0}, front_z{1};
  float top_x{0}, top_y{1}, top_z{0};
  float distance_factor{1.0f}, doppler_factor{1.0f}, rolloff_factor{1.0f};
  bool pending{};

  // Pending values are separate from committed values. DS3D_DEFERRED changes
  // only become visible to active voices after CommitDeferredSettings(); DS3D_IMMEDIATE
  // applies immediately by committing immediately.
  float p_x{0}, p_y{0}, p_z{0};
  float p_vx{0}, p_vy{0}, p_vz{0};
  float p_front_x{0}, p_front_y{0}, p_front_z{1};
  float p_top_x{0}, p_top_y{1}, p_top_z{0};
  float p_distance_factor{1.0f}, p_doppler_factor{1.0f}, p_rolloff_factor{1.0f};
};

void commit_listener_now(ListenerState& listener) {
  if (!listener.pending) return;
  listener.pending = false;
  listener.x = listener.p_x;
  listener.y = listener.p_y;
  listener.z = listener.p_z;
  listener.vx = listener.p_vx;
  listener.vy = listener.p_vy;
  listener.vz = listener.p_vz;
  listener.front_x = listener.p_front_x;
  listener.front_y = listener.p_front_y;
  listener.front_z = listener.p_front_z;
  listener.top_x = listener.p_top_x;
  listener.top_y = listener.p_top_y;
  listener.top_z = listener.p_top_z;
  listener.distance_factor = listener.p_distance_factor;
  listener.doppler_factor = listener.p_doppler_factor;
  listener.rolloff_factor = listener.p_rolloff_factor;
}

float gain_for_volume(long volume) {
  volume = std::clamp(volume, -10000L, 0L);
  return std::pow(10.0f, static_cast<float>(volume) / 2000.0f);
}

class NativeSoundBuffer;
static std::vector<NativeSoundBuffer*> live_buffers;

class NativeDirectSound final : public IDirectSound {
 public:
  NativeDirectSound();
  ~NativeDirectSound() = default;

  HRESULT QueryInterface(REFGUID riid, void** ppvObject) override;
  ULONG AddRef() override { return ++refs_; }
  ULONG Release() override {
    const ULONG n = refs_ ? --refs_ : 0;
    if (n == 0) delete this;
    return n;
  }

  HRESULT CreateSoundBuffer(LPCDSBUFFERDESC lpcDSBufferDesc,
                            LPLPDIRECTSOUNDBUFFER lplpDirectSoundBuffer,
                            IUnknown* pUnkOuter) override;
  HRESULT GetCaps(LPDSCAPS lpDSCaps) override;
  HRESULT DuplicateSoundBuffer(LPDIRECTSOUNDBUFFER lpDsbOriginal,
                               LPLPDIRECTSOUNDBUFFER lplpDsbDuplicate) override;
  HRESULT SetCooperativeLevel(HWND hwnd, DWORD dwLevel) override;
  HRESULT Compact() override;
  HRESULT GetSpeakerConfig(LPDWORD lpdwSpeakerConfig) override;
  HRESULT SetSpeakerConfig(DWORD dwSpeakerConfig) override;
  HRESULT Initialize(LPCGUID lpcGuid) override;

 private:
  ULONG refs_{0};
  HWND window_{};
  DWORD cooperative_level_{0};
  DWORD speaker_config_{DSSPEAKER_STEREO};
  std::shared_ptr<ListenerState> listener_{};
};

class NativeSoundBuffer final : public IDirectSoundBuffer,
                               public IDirectSoundNotify,
                               public IDirectSound3DListener,
                               public IDirectSound3DBuffer,
                               public IKsPropertySet {
 public:
  NativeSoundBuffer(const DSBUFFERDESC* desc,
                    std::shared_ptr<ListenerState> listener);
  ~NativeSoundBuffer();

 public:
   bool registered_{false};
   void register_buffer();
   void unregister_buffer();

  HRESULT QueryInterface(REFGUID riid, void** ppvObject) override;
  ULONG AddRef() override { return ++refs_; }
  ULONG Release() override {
    const ULONG n = refs_ ? --refs_ : 0;
    if (n == 0) delete this;
    return n;
  }

  HRESULT GetCaps(LPDSBCAPS lpDSBufferCaps) override;
  HRESULT GetCurrentPosition(LPDWORD lpdwCurrentPlayCursor,
                             LPDWORD lpdwCurrentWriteCursor) override;
  HRESULT GetFormat(LPWAVEFORMATEX lpwfxFormat, DWORD dwSizeAllocated,
                    LPDWORD lpdwSizeWritten) override;
  HRESULT GetVolume(LPLONG lplVolume) override;
  HRESULT GetPan(LPLONG lplPan) override;
  HRESULT GetFrequency(LPDWORD lpdwFrequency) override;
  HRESULT GetStatus(LPDWORD lpdwStatus) override;
  HRESULT Initialize(LPDIRECTSOUND lpDirectSound,
                     LPCDSBUFFERDESC lpcDSBufferDesc) override;
  HRESULT Lock(DWORD dwOffset, DWORD dwBytes, LPVOID* ppvAudioPtr1, LPDWORD pdwAudioBytes1,
               LPVOID* ppvAudioPtr2, LPDWORD pdwAudioBytes2, DWORD dwFlags) override;
  HRESULT Play(DWORD dwReserved1, DWORD dwReserved2, DWORD dwFlags) override;
  HRESULT SetCurrentPosition(DWORD dwNewPosition) override;
  HRESULT SetFormat(LPCWAVEFORMATEX lpcfxFormat) override;
  HRESULT SetVolume(LONG lVolume) override;
  HRESULT SetPan(LONG lPan) override;
  HRESULT SetFrequency(DWORD dwFrequency) override;
  HRESULT Stop() override;
  HRESULT Unlock(LPVOID pvAudioPtr1, DWORD dwAudioBytes1, LPVOID pvAudioPtr2,
                 DWORD dwAudioBytes2) override;
  HRESULT Restore() override;

  HRESULT SetNotificationPositions(DWORD cPositionNotifies,
                                   LPCDSBPOSITIONNOTIFY lpcPositionNotifies) override;

  HRESULT GetAllParameters(LPDS3DLISTENER lpListener) override;
  HRESULT GetDistanceFactor(LPD3DVALUE lpflDistanceFactor) override;
  HRESULT GetDopplerFactor(LPD3DVALUE lpflDopplerFactor) override;
  HRESULT GetOrientation(LPD3DVECTOR lpvOrientFront, LPD3DVECTOR lpvOrientTop) override;
  HRESULT GetPosition(LPD3DVECTOR lpvPosition) override;
  HRESULT GetRolloffFactor(LPD3DVALUE lpflRolloffFactor) override;
  HRESULT GetVelocity(LPD3DVECTOR lpvVelocity) override;
  HRESULT SetAllParameters(LPCDS3DLISTENER lpcListener, DWORD dwApply) override;
  HRESULT SetDistanceFactor(D3DVALUE flDistanceFactor, DWORD dwApply) override;
  HRESULT SetDopplerFactor(D3DVALUE flDopplerFactor, DWORD dwApply) override;
  HRESULT SetOrientation(D3DVALUE xFront, D3DVALUE yFront, D3DVALUE zFront,
                         D3DVALUE xTop, D3DVALUE yTop, D3DVALUE zTop, DWORD dwApply) override;
  HRESULT SetPosition(D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD dwApply) override;
  HRESULT SetRolloffFactor(D3DVALUE flRolloffFactor, DWORD dwApply) override;
  HRESULT SetVelocity(D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD dwApply) override;
  HRESULT CommitDeferredSettings() override;

  HRESULT GetAllParameters(LPDS3DBUFFER lpDs3dBuffer) override;
  HRESULT GetConeAngles(LPDWORD lpdwInsideConeAngle, LPDWORD lpdwOutsideConeAngle) override;
  HRESULT GetConeOrientation(LPD3DVECTOR lpvOrientation) override;
  HRESULT GetConeOutsideVolume(LPLONG lplConeOutsideVolume) override;
  HRESULT GetMaxDistance(LPD3DVALUE lpflMaxDistance) override;
  HRESULT GetMinDistance(LPD3DVALUE lpflMinDistance) override;
  HRESULT GetMode(LPDWORD lpdwMode) override;
  HRESULT SetAllParameters(LPCDS3DBUFFER lpcDs3dBuffer, DWORD dwApply) override;
  HRESULT SetConeAngles(DWORD dwInsideConeAngle, DWORD dwOutsideConeAngle, DWORD dwApply) override;
  HRESULT SetConeOrientation(D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD dwApply) override;
  HRESULT SetConeOutsideVolume(LONG lConeOutsideVolume, DWORD dwApply) override;
  HRESULT SetMaxDistance(D3DVALUE flMaxDistance, DWORD dwApply) override;
  HRESULT SetMinDistance(D3DVALUE flMinDistance, DWORD dwApply) override;
  HRESULT SetMode(DWORD dwMode, DWORD dwApply) override;

  HRESULT Get(REFGUID rgid, ULONG x1, LPVOID p1, ULONG x2, LPVOID p2, ULONG x3,
              ULONG* px4) override;
  HRESULT Set(REFGUID rgid, ULONG x1, LPVOID p1, ULONG x2, LPVOID p2, ULONG x3) override;
  HRESULT QuerySupport(REFGUID rgid, ULONG x1, ULONG* px2) override;

 private:
  ULONG refs_{0};
  DWORD flags_{0};
  DWORD frequency_{0};
  DWORD play_cursor_{0};
  DWORD write_cursor_{0};
  LONG volume_{0};
  LONG pan_{0};
  int voice_{-1};
  WAVEFORMATEX format_{};
  friend class NativeDirectSound;
  std::vector<unsigned char> bytes_;
  std::shared_ptr<fl_port::AudioRingSource> ring_source_;
  std::vector<unsigned char> staging_;
  std::size_t last_backend_consumed_bytes_{0};
  DWORD last_lock_offset_{0};
  std::shared_ptr<ListenerState> listener_{};
  std::vector<DWORD> notification_offsets_{};
  std::vector<std::shared_ptr<fl_port::AudioNotifyHandle>> notification_events_{};
  std::shared_ptr<fl_port::AudioNotifyGroup> notify_group_{};
  bool has_stop_marker_{false};
  std::chrono::steady_clock::time_point started_{};

  float x_{0}, y_{0}, z_{0};
  float vx_{0}, vy_{0}, vz_{0};
  float min_distance_{DS3D_DEFAULTMINDISTANCE};
  float max_distance_{DS3D_DEFAULTMAXDISTANCE};
  DWORD mode_{DS3DMODE_NORMAL};
  DWORD inside_cone_{DS3D_DEFAULTCONEANGLE};
  DWORD outside_cone_{DS3D_DEFAULTCONEANGLE};
  float cone_x_{0}, cone_y_{0}, cone_z_{1};
  LONG cone_volume_{DS3D_DEFAULTCONEOUTSIDEVOLUME};
  bool playing_{false};
  bool looping_{false};

  float p_x_{0}, p_y_{0}, p_z_{0};
  float p_vx_{0}, p_vy_{0}, p_vz_{0};
  float p_min_distance_{DS3D_DEFAULTMINDISTANCE};
  float p_max_distance_{DS3D_DEFAULTMAXDISTANCE};
  DWORD p_mode_{DS3DMODE_NORMAL};
  DWORD p_inside_cone_{DS3D_DEFAULTCONEANGLE};
  DWORD p_outside_cone_{DS3D_DEFAULTCONEANGLE};
  float p_cone_x_{0}, p_cone_y_{0}, p_cone_z_{1};
  LONG p_cone_volume_{DS3D_DEFAULTCONEOUTSIDEVOLUME};
  bool source_pending_{};

  bool primary_buffer() const;
  void stop_stream_voice();
  void cleanup_object();
  void init_ring_source();
  void update_ring_format();
  HRESULT query_backend_cursor(DWORD* play_cursor, DWORD* total_consumed, bool* playing) const;
  bool attach_notify_to_voice();
  void clear_notification_records();
  void signal_stop_marker();
  void refresh_voice();
  void refresh_other_voices() const;
  void commit_listener_and_propagate();
  void commit_source_settings();
  void commit_listener_settings();
  bool spatialization_enabled() const;
  float distance_gain() const;
  float spatial_pan() const;
  std::vector<float> decoded_pcm() const;
  DWORD current_status() const;
};

NativeSoundBuffer::NativeSoundBuffer(const DSBUFFERDESC* desc,
                                     std::shared_ptr<ListenerState> listener)
    : listener_(listener ? std::move(listener) : std::make_shared<ListenerState>()) {
  if (desc) {
    flags_ = desc->dwFlags;
    if (desc->lpwfxFormat) format_ = *desc->lpwfxFormat;
    if (desc->dwBufferBytes) bytes_.resize(desc->dwBufferBytes);
  }
  if (primary_buffer()) {
    format_.nChannels = 2;
    format_.nBlockAlign = 4;
    format_.nSamplesPerSec = 44100;
    format_.nAvgBytesPerSec = 44100 * 4;
    format_.wBitsPerSample = 16;
    format_.wFormatTag = WAVE_FORMAT_PCM;
  }
  init_ring_source();
  register_buffer();
}

NativeSoundBuffer::~NativeSoundBuffer() {
  cleanup_object();
}

void NativeSoundBuffer::register_buffer() {
  if (registered_) return;
  registered_ = true;
  live_buffers.push_back(this);
}

void NativeSoundBuffer::unregister_buffer() {
  if (!registered_) return;
  registered_ = false;
  const auto it = std::find(live_buffers.begin(), live_buffers.end(), this);
  if (it != live_buffers.end()) live_buffers.erase(it);
}

void NativeSoundBuffer::init_ring_source() {
  if (primary_buffer() || bytes_.empty()) {
    ring_source_.reset();
    staging_.clear();
    return;
  }
  const unsigned channels = format_.nChannels ? format_.nChannels : 2;
  const std::uint32_t block_align = format_.nBlockAlign ? format_.nBlockAlign : channels * (format_.wBitsPerSample ? format_.wBitsPerSample / 8 : 2);
  auto ring = std::make_shared<fl_port::AudioRingSource>();
  if (ring->set_format(bytes_.size(), channels, block_align, format_.wFormatTag,
                       format_.wBitsPerSample)) {
    ring_source_ = std::move(ring);
    staging_.assign(bytes_.size(), 0);
  }
}

void NativeSoundBuffer::update_ring_format() {
  if (!ring_source_ || bytes_.empty()) return;
  const unsigned channels = format_.nChannels ? format_.nChannels : 2;
  const std::uint32_t block_align = format_.nBlockAlign ? format_.nBlockAlign : channels * (format_.wBitsPerSample ? format_.wBitsPerSample / 8 : 2);
  if (block_align == 0) return;
  ring_source_->set_format(bytes_.size(), channels, block_align, format_.wFormatTag,
                           format_.wBitsPerSample);
}

HRESULT NativeSoundBuffer::query_backend_cursor(DWORD* play_cursor,
                                                DWORD* total_consumed,
                                                bool* playing) const {
  if (voice_ < 0) {
    if (play_cursor) *play_cursor = play_cursor_;
    if (total_consumed) *total_consumed = static_cast<DWORD>(last_backend_consumed_bytes_);
    if (playing) *playing = playing_;
    return DS_OK;
  }
  fl_port::AudioBackend* backend = fl_port::default_audio_backend();
  if (!backend || !backend->is_initialized()) return DSERR_UNSUPPORTED;
  std::size_t cursor = 0;
  std::size_t consumed = 0;
  bool voice_playing = false;
  if (!backend->query_ring_byte_cursor(voice_, &cursor, &consumed, &voice_playing)) {
    return DSERR_GENERIC;
  }
  if (play_cursor) *play_cursor = static_cast<DWORD>(cursor);
  if (total_consumed) *total_consumed = static_cast<DWORD>(consumed);
  if (playing) *playing = voice_playing;
  return DS_OK;
}

void NativeSoundBuffer::commit_listener_settings() {
  commit_listener_now(*listener_);
}

void NativeSoundBuffer::stop_stream_voice() {
  if (voice_ < 0) return;
  fl_port::AudioBackend* backend = fl_port::default_audio_backend();
  if (backend) backend->stop_sound(voice_);
  voice_ = -1;
  playing_ = false;
}

void NativeSoundBuffer::cleanup_object() {
  stop_stream_voice();
  clear_notification_records();
  unregister_buffer();
}

void NativeSoundBuffer::clear_notification_records() {
  notification_offsets_.clear();
  notification_events_.clear();
  notify_group_.reset();
  has_stop_marker_ = false;
}

void NativeSoundBuffer::signal_stop_marker() {
  if (has_stop_marker_ && notify_group_) notify_group_->notify_completion();
}

bool NativeSoundBuffer::attach_notify_to_voice() {
  if (voice_ < 0 || !notify_group_) return false;
  fl_port::AudioBackend* backend = fl_port::default_audio_backend();
  if (!backend || !backend->is_initialized()) return false;
  return backend->attach_playback_notifications(voice_, notify_group_);
}

void NativeSoundBuffer::commit_listener_and_propagate() {
  commit_listener_settings();
  refresh_voice();
  refresh_other_voices();
}

void NativeSoundBuffer::refresh_other_voices() const {
  for (NativeSoundBuffer* other : live_buffers) {
    if (!other || other == this || other->primary_buffer()) continue;
    other->refresh_voice();
  }
}

void NativeSoundBuffer::commit_source_settings() {
  if (!source_pending_) return;
  source_pending_ = false;
  x_ = p_x_;
  y_ = p_y_;
  z_ = p_z_;
  vx_ = p_vx_;
  vy_ = p_vy_;
  vz_ = p_vz_;
  min_distance_ = p_min_distance_;
  max_distance_ = p_max_distance_;
  mode_ = p_mode_;
  inside_cone_ = p_inside_cone_;
  outside_cone_ = p_outside_cone_;
  cone_x_ = p_cone_x_;
  cone_y_ = p_cone_y_;
  cone_z_ = p_cone_z_;
  cone_volume_ = p_cone_volume_;
}

NativeDirectSound::NativeDirectSound()
    : listener_(std::make_shared<ListenerState>()) {}

HRESULT NativeSoundBuffer::QueryInterface(REFGUID riid, void** ppvObject) {
  if (!ppvObject) return kPointer;
  *ppvObject = nullptr;
  if (guid_equal(riid, GUID{})) {
    return DSERR_NOINTERFACE;
  }
  if (guid_equal(riid, IID_IUnknown) || guid_equal(riid, IID_IDirectSoundBuffer)) {
    *ppvObject = static_cast<IDirectSoundBuffer*>(this);
  } else if (!primary_buffer() && (flags_ & DSBCAPS_CTRL3D) != 0 &&
             guid_equal(riid, IID_IDirectSound3DBuffer)) {
    *ppvObject = static_cast<IDirectSound3DBuffer*>(this);
  } else if (primary_buffer() && guid_equal(riid, IID_IDirectSound3DListener)) {
    *ppvObject = static_cast<IDirectSound3DListener*>(this);
  } else if ((flags_ & DSBCAPS_CTRLPOSITIONNOTIFY) != 0 &&
             guid_equal(riid, IID_IDirectSoundNotify)) {
    *ppvObject = static_cast<IDirectSoundNotify*>(this);
  } else if (guid_equal(riid, IID_IKsPropertySet)) {
    *ppvObject = static_cast<IKsPropertySet*>(this);
  } else {
    return DSERR_NOINTERFACE;
  }
  AddRef();
  return DS_OK;
}

bool NativeSoundBuffer::primary_buffer() const {
  return (flags_ & DSBCAPS_PRIMARYBUFFER) != 0;
}

HRESULT NativeSoundBuffer::GetCaps(LPDSBCAPS lpDSBufferCaps) {
  if (!lpDSBufferCaps) return DSERR_INVALIDPARAM;
  *lpDSBufferCaps = DSBCAPS{};
  lpDSBufferCaps->dwSize = sizeof(*lpDSBufferCaps);
  lpDSBufferCaps->dwFlags = flags_;
  lpDSBufferCaps->dwBufferBytes = static_cast<DWORD>(bytes_.size());
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetCurrentPosition(LPDWORD lpdwCurrentPlayCursor,
                                               LPDWORD lpdwCurrentWriteCursor) {
  if (lpdwCurrentPlayCursor) *lpdwCurrentPlayCursor = 0;
  if (lpdwCurrentWriteCursor) *lpdwCurrentWriteCursor = 0;
  DWORD play = 0;
  DWORD consumed = 0;
  bool playing = false;
  const HRESULT hr = query_backend_cursor(&play, &consumed, &playing);
  if (hr < 0) return hr;
  const DWORD size = static_cast<DWORD>(bytes_.size());
  if (size != 0) play %= size;
  if (lpdwCurrentPlayCursor) *lpdwCurrentPlayCursor = play;
  if (lpdwCurrentWriteCursor) *lpdwCurrentWriteCursor = size ? write_cursor_ % size : 0;
  play_cursor_ = play;
  last_backend_consumed_bytes_ = consumed;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetFormat(LPWAVEFORMATEX lpwfxFormat, DWORD dwSizeAllocated,
                                     LPDWORD lpdwSizeWritten) {
  const DWORD needed = static_cast<DWORD>(sizeof(format_));
  if (lpdwSizeWritten) *lpdwSizeWritten = needed;
  if (!lpwfxFormat) return dwSizeAllocated >= needed ? DS_OK : DSERR_BUFFERLOST;
  if (dwSizeAllocated < needed) return DSERR_BUFFERLOST;
  std::memcpy(lpwfxFormat, &format_, needed);
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetVolume(LPLONG lplVolume) {
  if (!lplVolume) return DSERR_INVALIDPARAM;
  *lplVolume = volume_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetPan(LPLONG lplPan) {
  if (!lplPan) return DSERR_INVALIDPARAM;
  *lplPan = pan_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetFrequency(LPDWORD lpdwFrequency) {
  if (!lpdwFrequency) return DSERR_INVALIDPARAM;
  *lpdwFrequency = frequency_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetStatus(LPDWORD lpdwStatus) {
  if (!lpdwStatus) return DSERR_INVALIDPARAM;
  *lpdwStatus = current_status();
  return DS_OK;
}

HRESULT NativeSoundBuffer::Initialize(LPDIRECTSOUND lpDirectSound,
                                      LPCDSBUFFERDESC lpcDSBufferDesc) {
  (void)lpDirectSound;
  if (!lpcDSBufferDesc) return DSERR_INVALIDPARAM;
  flags_ = lpcDSBufferDesc->dwFlags;
  if (lpcDSBufferDesc->lpwfxFormat) format_ = *lpcDSBufferDesc->lpwfxFormat;
  if (lpcDSBufferDesc->dwBufferBytes) bytes_.assign(lpcDSBufferDesc->dwBufferBytes, 0);
  if (!primary_buffer() && bytes_.empty()) bytes_.resize(1);
  play_cursor_ = 0;
  write_cursor_ = 0;
  init_ring_source();
  last_backend_consumed_bytes_ = 0;
  return DS_OK;
}

HRESULT NativeSoundBuffer::Lock(DWORD dwOffset, DWORD dwBytes, LPVOID* ppvAudioPtr1, LPDWORD pdwAudioBytes1,
                                LPVOID* ppvAudioPtr2, LPDWORD pdwAudioBytes2, DWORD dwFlags) {
  if (!ppvAudioPtr1 || !pdwAudioBytes1) return DSERR_INVALIDPARAM;
  if (bytes_.empty() || !ring_source_) {
    *ppvAudioPtr1 = nullptr;
    *pdwAudioBytes1 = 0;
    if (ppvAudioPtr2) *ppvAudioPtr2 = nullptr;
    if (pdwAudioBytes2) *pdwAudioBytes2 = 0;
    return DS_OK;
  }
  const DWORD size = static_cast<DWORD>(bytes_.size());
  const bool entire = (dwFlags & DSBLOCK_ENTIREBUFFER) != 0;
  last_lock_offset_ = entire ? 0 : dwOffset;
  if (entire) {
    dwOffset = 0;
    dwBytes = size;
  } else {
    if (dwOffset >= size) return DSERR_BUFFERLOST;
    DWORD play = 0;
    if (query_backend_cursor(&play, nullptr, nullptr) >= 0) {
      play %= size;
    }
    const DWORD write = write_cursor_ % size;
    const DWORD free = write < play ? play - write : (size - write) + play;
    if (dwBytes > free) return DSERR_BUFFERLOST;
    if (dwBytes == 0) {
      *ppvAudioPtr1 = nullptr;
      *pdwAudioBytes1 = 0;
      if (ppvAudioPtr2) *ppvAudioPtr2 = nullptr;
      if (pdwAudioBytes2) *pdwAudioBytes2 = 0;
      return DS_OK;
    }
  }
  if (staging_.size() < dwBytes) staging_.assign(dwBytes, 0);
  if (!ring_source_->copy_raw_to(dwOffset, staging_.data(), dwBytes)) {
    return DSERR_BUFFERLOST;
  }
  const DWORD first = std::min<DWORD>(dwBytes, size - dwOffset);
  *ppvAudioPtr1 = staging_.data();
  *pdwAudioBytes1 = first;
  const DWORD remaining = dwBytes - first;
  if (remaining != 0) {
    if (!ppvAudioPtr2 || !pdwAudioBytes2) return DSERR_BUFFERLOST;
    *ppvAudioPtr2 = staging_.data() + first;
    *pdwAudioBytes2 = std::min<DWORD>(remaining, size);
  } else {
    if (ppvAudioPtr2) *ppvAudioPtr2 = nullptr;
    if (pdwAudioBytes2) *pdwAudioBytes2 = 0;
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::Play(DWORD dwReserved1, DWORD dwReserved2, DWORD dwFlags) {
  (void)dwReserved1;
  (void)dwReserved2;
  if ((dwFlags & ~static_cast<DWORD>(DSBPLAY_LOOPING)) != 0) {
    return DSERR_INVALIDPARAM;
  }
  fl_port::AudioBackend* backend = fl_port::default_audio_backend();
  if (!backend || !backend->is_initialized()) {
    return DSERR_UNSUPPORTED;
  }
  looping_ = (dwFlags & DSBPLAY_LOOPING) != 0;
  if (primary_buffer()) {
    if (format_.nChannels == 0 || format_.nBlockAlign == 0 || format_.nSamplesPerSec == 0) {
      return DSERR_BADFORMAT;
    }
    playing_ = true;
    return DS_OK;
  }
  if (format_.nChannels == 0 || format_.nBlockAlign == 0 || format_.nSamplesPerSec == 0 ||
      !ring_source_ || !ring_source_->valid()) {
    return DSERR_BADFORMAT;
  }
  update_ring_format();
  const bool spatial = spatialization_enabled();
  const float gain = gain_for_volume(volume_) * (spatial ? distance_gain() : 1.0f);
  const float pan = spatial ? spatial_pan() : static_cast<float>(pan_) / 10000.0f;
  const std::uint32_t rate = frequency_ ? frequency_ : format_.nSamplesPerSec;
  const std::uint32_t align = ring_source_->block_align();
  if (align == 0) return DSERR_BADFORMAT;
  voice_ = backend->play_pcm_ring(ring_source_, play_cursor_, align, gain, pan, looping_, rate);
  if (voice_ < 0) {
    return DSERR_UNSUPPORTED;
  }
  if (notify_group_ && !backend->attach_playback_notifications(voice_, notify_group_)) {
    backend->stop_sound(voice_);
    voice_ = -1;
    return DSERR_UNSUPPORTED;
  }
  playing_ = true;
  last_backend_consumed_bytes_ = play_cursor_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetCurrentPosition(DWORD dwNewPosition) {
  if (bytes_.empty()) return primary_buffer() ? DS_OK : DSERR_INVALIDPARAM;
  const DWORD size = static_cast<DWORD>(bytes_.size());
  if (dwNewPosition > size) return DSERR_INVALIDPARAM;
  const DWORD new_pos = dwNewPosition == size ? 0 : dwNewPosition;
  if (voice_ >= 0) {
    fl_port::AudioBackend* backend = fl_port::default_audio_backend();
    if (backend && backend->is_initialized()) {
      if (!backend->seek_ring_voice(voice_, new_pos)) {
        if (backend->is_playing(voice_)) return DSERR_GENERIC;
        voice_ = -1;
      } else if (notify_group_ && !backend->attach_playback_notifications(voice_, notify_group_)) {
        return DSERR_GENERIC;
      }
    }
  }
  play_cursor_ = new_pos;
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetFormat(LPCWAVEFORMATEX lpcfxFormat) {
  if (!lpcfxFormat) return DSERR_INVALIDPARAM;
  if (!valid_pcm_format(*lpcfxFormat) || bytes_.size() % lpcfxFormat->nBlockAlign != 0) {
    return DSERR_BADFORMAT;
  }
  format_ = *lpcfxFormat;
  update_ring_format();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetVolume(LONG lVolume) {
  volume_ = lVolume;
  refresh_voice();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetPan(LONG lPan) {
  pan_ = lPan;
  refresh_voice();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetFrequency(DWORD dwFrequency) {
  frequency_ = dwFrequency;
  refresh_voice();
  return DS_OK;
}

HRESULT NativeSoundBuffer::Stop() {
  signal_stop_marker();
  stop_stream_voice();
  return DS_OK;
}

HRESULT NativeSoundBuffer::Unlock(LPVOID pvAudioPtr1, DWORD dwAudioBytes1, LPVOID pvAudioPtr2,
                                  DWORD dwAudioBytes2) {
  if (dwAudioBytes1 == 0 && dwAudioBytes2 == 0) return DS_OK;
  if ((dwAudioBytes1 != 0 && !pvAudioPtr1) || (dwAudioBytes2 != 0 && !pvAudioPtr2)) {
    return DSERR_INVALIDPARAM;
  }
  if (bytes_.empty() || !ring_source_) return DSERR_BUFFERLOST;
  const DWORD size = static_cast<DWORD>(bytes_.size());
  const DWORD old = write_cursor_ % size;
  const DWORD offset = last_lock_offset_ % size;
  if (dwAudioBytes1 != 0) {
    ring_source_->write_bytes_at(offset, static_cast<const unsigned char*>(pvAudioPtr1),
                                 dwAudioBytes1);
  }
  if (dwAudioBytes2 != 0) {
    const DWORD second = offset + dwAudioBytes1;
    ring_source_->write_bytes_at(second, static_cast<const unsigned char*>(pvAudioPtr2),
                                 dwAudioBytes2);
  }
  const DWORD moved = dwAudioBytes1 + dwAudioBytes2;
  write_cursor_ = size ? (old + moved) % size : 0;
  return DS_OK;
}

HRESULT NativeSoundBuffer::Restore() {
  stop_stream_voice();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetNotificationPositions(DWORD cPositionNotifies,
                                                     LPCDSBPOSITIONNOTIFY lpcPositionNotifies) {
  if (cPositionNotifies == 0) {
    notification_offsets_.clear();
    notification_events_.clear();
    notify_group_.reset();
    has_stop_marker_ = false;
    if (voice_ >= 0) {
      fl_port::AudioBackend* backend = fl_port::default_audio_backend();
      if (backend) backend->attach_playback_notifications(voice_, std::shared_ptr<fl_port::AudioNotifyGroup>());
    }
    return DS_OK;
  }
  if (!lpcPositionNotifies) return DSERR_INVALIDPARAM;
  if ((flags_ & DSBCAPS_CTRLPOSITIONNOTIFY) == 0) return DSERR_INVALIDPARAM;
  if (bytes_.empty()) return DSERR_INVALIDPARAM;
  const DWORD size = static_cast<DWORD>(bytes_.size());
  const DWORD stop_marker = static_cast<DWORD>(DSBPN_OFFSETSTOP);
  for (DWORD i = 0; i < cPositionNotifies; ++i) {
    const DWORD offset = lpcPositionNotifies[i].dwOffset;
    if (offset == stop_marker) {
      if (i + 1u != cPositionNotifies) return DSERR_INVALIDPARAM;
    } else if (offset >= size) {
      return DSERR_INVALIDPARAM;
    }
    if (!fl_sync_event_open(lpcPositionNotifies[i].hEventNotify)) return DSERR_INVALIDPARAM;
  }

  auto group = std::make_shared<fl_port::AudioNotifyGroup>(bytes_.size());
  std::vector<DWORD> new_offsets;
  std::vector<std::shared_ptr<fl_port::AudioNotifyHandle>> new_events;
  for (DWORD i = 0; i < cPositionNotifies; ++i) {
    auto event = std::make_shared<fl_port::AudioNotifyHandle>(
        lpcPositionNotifies[i].hEventNotify);
    if (!event->acquired()) {
      return DSERR_INVALIDPARAM;
    }
    new_offsets.push_back(lpcPositionNotifies[i].dwOffset);
    new_events.push_back(event);
    if (lpcPositionNotifies[i].dwOffset == stop_marker) {
      group->attach_stop(event);
      has_stop_marker_ = true;
    } else {
      group->attach(lpcPositionNotifies[i].dwOffset, event);
    }
  }

  notification_offsets_ = std::move(new_offsets);
  notification_events_ = std::move(new_events);
  notify_group_ = std::move(group);
  if (voice_ >= 0) (void)attach_notify_to_voice();
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetAllParameters(LPDS3DLISTENER lpListener) {
  if (!lpListener) return DSERR_INVALIDPARAM;
  if (!primary_buffer()) return DSERR_INVALIDPARAM;
  *lpListener = DS3DLISTENER{};
  lpListener->dwSize = sizeof(*lpListener);
  if (listener_->pending) {
    lpListener->vPosition = {listener_->p_x, listener_->p_y, listener_->p_z};
    lpListener->vVelocity = {listener_->p_vx, listener_->p_vy, listener_->p_vz};
    lpListener->vOrientFront = {listener_->p_front_x, listener_->p_front_y, listener_->p_front_z};
    lpListener->vOrientTop = {listener_->p_top_x, listener_->p_top_y, listener_->p_top_z};
    lpListener->flDistanceFactor = listener_->p_distance_factor;
    lpListener->flRolloffFactor = listener_->p_rolloff_factor;
    lpListener->flDopplerFactor = listener_->p_doppler_factor;
  } else {
    lpListener->vPosition = {listener_->x, listener_->y, listener_->z};
    lpListener->vVelocity = {listener_->vx, listener_->vy, listener_->vz};
    lpListener->vOrientFront = {listener_->front_x, listener_->front_y, listener_->front_z};
    lpListener->vOrientTop = {listener_->top_x, listener_->top_y, listener_->top_z};
    lpListener->flDistanceFactor = listener_->distance_factor;
    lpListener->flRolloffFactor = listener_->rolloff_factor;
    lpListener->flDopplerFactor = listener_->doppler_factor;
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetDistanceFactor(LPD3DVALUE lpflDistanceFactor) {
  if (!lpflDistanceFactor) return DSERR_INVALIDPARAM;
  if (!primary_buffer()) return DSERR_INVALIDPARAM;
  *lpflDistanceFactor = listener_->pending ? listener_->p_distance_factor : listener_->distance_factor;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetDopplerFactor(LPD3DVALUE lpflDopplerFactor) {
  if (!lpflDopplerFactor) return DSERR_INVALIDPARAM;
  if (!primary_buffer()) return DSERR_INVALIDPARAM;
  *lpflDopplerFactor = listener_->pending ? listener_->p_doppler_factor : listener_->doppler_factor;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetOrientation(LPD3DVECTOR lpvOrientFront, LPD3DVECTOR lpvOrientTop) {
  if (!lpvOrientFront || !lpvOrientTop) return DSERR_INVALIDPARAM;
  if (!primary_buffer()) return DSERR_INVALIDPARAM;
  if (listener_->pending) {
    *lpvOrientFront = {listener_->p_front_x, listener_->p_front_y, listener_->p_front_z};
    *lpvOrientTop = {listener_->p_top_x, listener_->p_top_y, listener_->p_top_z};
  } else {
    *lpvOrientFront = {listener_->front_x, listener_->front_y, listener_->front_z};
    *lpvOrientTop = {listener_->top_x, listener_->top_y, listener_->top_z};
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetPosition(LPD3DVECTOR lpvPosition) {
  if (!lpvPosition) return DSERR_INVALIDPARAM;
  if (primary_buffer()) {
    if (listener_->pending) {
      *lpvPosition = {listener_->p_x, listener_->p_y, listener_->p_z};
    } else {
      *lpvPosition = {listener_->x, listener_->y, listener_->z};
    }
  } else if (source_pending_) {
    *lpvPosition = {p_x_, p_y_, p_z_};
  } else {
    *lpvPosition = {x_, y_, z_};
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetRolloffFactor(LPD3DVALUE lpflRolloffFactor) {
  if (!lpflRolloffFactor) return DSERR_INVALIDPARAM;
  if (!primary_buffer()) return DSERR_INVALIDPARAM;
  *lpflRolloffFactor = listener_->pending ? listener_->p_rolloff_factor : listener_->rolloff_factor;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetVelocity(LPD3DVECTOR lpvVelocity) {
  if (!lpvVelocity) return DSERR_INVALIDPARAM;
  if (primary_buffer()) {
    if (listener_->pending) {
      *lpvVelocity = {listener_->p_vx, listener_->p_vy, listener_->p_vz};
    } else {
      *lpvVelocity = {listener_->vx, listener_->vy, listener_->vz};
    }
  } else if (source_pending_) {
    *lpvVelocity = {p_vx_, p_vy_, p_vz_};
  } else {
    *lpvVelocity = {vx_, vy_, vz_};
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetAllParameters(LPCDS3DLISTENER lpcListener, DWORD dwApply) {
  if (!lpcListener) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (!primary_buffer()) return DSERR_INVALIDPARAM;
  listener_->p_x = lpcListener->vPosition.x;
  listener_->p_y = lpcListener->vPosition.y;
  listener_->p_z = lpcListener->vPosition.z;
  listener_->p_vx = lpcListener->vVelocity.x;
  listener_->p_vy = lpcListener->vVelocity.y;
  listener_->p_vz = lpcListener->vVelocity.z;
  listener_->p_front_x = lpcListener->vOrientFront.x;
  listener_->p_front_y = lpcListener->vOrientFront.y;
  listener_->p_front_z = lpcListener->vOrientFront.z;
  listener_->p_top_x = lpcListener->vOrientTop.x;
  listener_->p_top_y = lpcListener->vOrientTop.y;
  listener_->p_top_z = lpcListener->vOrientTop.z;
  listener_->p_distance_factor = lpcListener->flDistanceFactor;
  listener_->p_rolloff_factor = lpcListener->flRolloffFactor;
  listener_->p_doppler_factor = lpcListener->flDopplerFactor;
  listener_->pending = true;
  if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetDistanceFactor(D3DVALUE flDistanceFactor, DWORD dwApply) {
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  listener_->p_distance_factor = flDistanceFactor;
  listener_->pending = true;
  if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetDopplerFactor(D3DVALUE flDopplerFactor, DWORD dwApply) {
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  listener_->p_doppler_factor = flDopplerFactor;
  listener_->pending = true;
  if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetOrientation(D3DVALUE xFront, D3DVALUE yFront, D3DVALUE zFront,
                                          D3DVALUE xTop, D3DVALUE yTop, D3DVALUE zTop,
                                          DWORD dwApply) {
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  listener_->p_front_x = xFront;
  listener_->p_front_y = yFront;
  listener_->p_front_z = zFront;
  listener_->p_top_x = xTop;
  listener_->p_top_y = yTop;
  listener_->p_top_z = zTop;
  listener_->pending = true;
  if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetPosition(D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD dwApply) {
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (primary_buffer()) {
    listener_->p_x = x;
    listener_->p_y = y;
    listener_->p_z = z;
    listener_->pending = true;
    if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  } else {
    p_x_ = x;
    p_y_ = y;
    p_z_ = z;
    source_pending_ = true;
    if (dwApply == DS3D_IMMEDIATE) {
      commit_source_settings();
      refresh_voice();
    }
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetRolloffFactor(D3DVALUE flRolloffFactor, DWORD dwApply) {
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  listener_->p_rolloff_factor = flRolloffFactor;
  listener_->pending = true;
  if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetVelocity(D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD dwApply) {
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (primary_buffer()) {
    listener_->p_vx = x;
    listener_->p_vy = y;
    listener_->p_vz = z;
    listener_->pending = true;
    if (dwApply == DS3D_IMMEDIATE) commit_listener_and_propagate();
  } else {
    p_vx_ = x;
    p_vy_ = y;
    p_vz_ = z;
    source_pending_ = true;
    if (dwApply == DS3D_IMMEDIATE) {
      commit_source_settings();
      refresh_voice();
    }
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::CommitDeferredSettings() {
  if (primary_buffer()) {
    commit_listener_and_propagate();
  } else {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetAllParameters(LPDS3DBUFFER lpDs3dBuffer) {
  if (!lpDs3dBuffer) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  *lpDs3dBuffer = DS3DBUFFER{};
  lpDs3dBuffer->dwSize = sizeof(*lpDs3dBuffer);
  if (source_pending_) {
    lpDs3dBuffer->vPosition = {p_x_, p_y_, p_z_};
    lpDs3dBuffer->vVelocity = {p_vx_, p_vy_, p_vz_};
    lpDs3dBuffer->dwInsideConeAngle = p_inside_cone_;
    lpDs3dBuffer->dwOutsideConeAngle = p_outside_cone_;
    lpDs3dBuffer->vConeOrientation = {p_cone_x_, p_cone_y_, p_cone_z_};
    lpDs3dBuffer->lConeOutsideVolume = p_cone_volume_;
    lpDs3dBuffer->flMinDistance = p_min_distance_;
    lpDs3dBuffer->flMaxDistance = p_max_distance_;
    lpDs3dBuffer->dwMode = p_mode_;
  } else {
    lpDs3dBuffer->vPosition = {x_, y_, z_};
    lpDs3dBuffer->vVelocity = {vx_, vy_, vz_};
    lpDs3dBuffer->dwInsideConeAngle = inside_cone_;
    lpDs3dBuffer->dwOutsideConeAngle = outside_cone_;
    lpDs3dBuffer->vConeOrientation = {cone_x_, cone_y_, cone_z_};
    lpDs3dBuffer->lConeOutsideVolume = cone_volume_;
    lpDs3dBuffer->flMinDistance = min_distance_;
    lpDs3dBuffer->flMaxDistance = max_distance_;
    lpDs3dBuffer->dwMode = mode_;
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetConeAngles(LPDWORD lpdwInsideConeAngle, LPDWORD lpdwOutsideConeAngle) {
  if (!lpdwInsideConeAngle || !lpdwOutsideConeAngle) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  *lpdwInsideConeAngle = source_pending_ ? p_inside_cone_ : inside_cone_;
  *lpdwOutsideConeAngle = source_pending_ ? p_outside_cone_ : outside_cone_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetConeOrientation(LPD3DVECTOR lpvOrientation) {
  if (!lpvOrientation) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (source_pending_) {
    *lpvOrientation = {p_cone_x_, p_cone_y_, p_cone_z_};
  } else {
    *lpvOrientation = {cone_x_, cone_y_, cone_z_};
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetConeOutsideVolume(LPLONG lplConeOutsideVolume) {
  if (!lplConeOutsideVolume) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  *lplConeOutsideVolume = source_pending_ ? p_cone_volume_ : cone_volume_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetMaxDistance(LPD3DVALUE lpflMaxDistance) {
  if (!lpflMaxDistance) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  *lpflMaxDistance = source_pending_ ? p_max_distance_ : max_distance_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetMinDistance(LPD3DVALUE lpflMinDistance) {
  if (!lpflMinDistance) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  *lpflMinDistance = source_pending_ ? p_min_distance_ : min_distance_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::GetMode(LPDWORD lpdwMode) {
  if (!lpdwMode) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  *lpdwMode = source_pending_ ? p_mode_ : mode_;
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetAllParameters(LPCDS3DBUFFER lpcDs3dBuffer, DWORD dwApply) {
  if (!lpcDs3dBuffer) return DSERR_INVALIDPARAM;
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  p_x_ = lpcDs3dBuffer->vPosition.x;
  p_y_ = lpcDs3dBuffer->vPosition.y;
  p_z_ = lpcDs3dBuffer->vPosition.z;
  p_vx_ = lpcDs3dBuffer->vVelocity.x;
  p_vy_ = lpcDs3dBuffer->vVelocity.y;
  p_vz_ = lpcDs3dBuffer->vVelocity.z;
  p_inside_cone_ = lpcDs3dBuffer->dwInsideConeAngle;
  p_outside_cone_ = lpcDs3dBuffer->dwOutsideConeAngle;
  p_cone_x_ = lpcDs3dBuffer->vConeOrientation.x;
  p_cone_y_ = lpcDs3dBuffer->vConeOrientation.y;
  p_cone_z_ = lpcDs3dBuffer->vConeOrientation.z;
  p_cone_volume_ = lpcDs3dBuffer->lConeOutsideVolume;
  p_min_distance_ = lpcDs3dBuffer->flMinDistance;
  p_max_distance_ = lpcDs3dBuffer->flMaxDistance;
  p_mode_ = lpcDs3dBuffer->dwMode;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetConeAngles(DWORD dwInsideConeAngle, DWORD dwOutsideConeAngle, DWORD dwApply) {
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (dwInsideConeAngle > 360u || dwOutsideConeAngle > 360u ||
      dwInsideConeAngle > dwOutsideConeAngle) {
    return DSERR_INVALIDPARAM;
  }
  p_inside_cone_ = dwInsideConeAngle;
  p_outside_cone_ = dwOutsideConeAngle;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetConeOrientation(D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD dwApply) {
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  p_cone_x_ = x;
  p_cone_y_ = y;
  p_cone_z_ = z;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetConeOutsideVolume(LONG lConeOutsideVolume, DWORD dwApply) {
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (lConeOutsideVolume < DSBVOLUME_MIN || lConeOutsideVolume > DSBVOLUME_MAX) {
    return DSERR_INVALIDPARAM;
  }
  p_cone_volume_ = lConeOutsideVolume;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetMaxDistance(D3DVALUE flMaxDistance, DWORD dwApply) {
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (!(flMaxDistance > 0.0f)) return DSERR_INVALIDPARAM;
  p_max_distance_ = flMaxDistance;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetMinDistance(D3DVALUE flMinDistance, DWORD dwApply) {
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (!(flMinDistance >= 0.0f)) return DSERR_INVALIDPARAM;
  p_min_distance_ = flMinDistance;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::SetMode(DWORD dwMode, DWORD dwApply) {
  if (primary_buffer()) return DSERR_INVALIDPARAM;
  if (!valid_ds3d_apply(dwApply)) return DSERR_INVALIDPARAM;
  if (dwMode != DS3DMODE_NORMAL && dwMode != DS3DMODE_HEADRELATIVE &&
      dwMode != DS3DMODE_DISABLE) {
    return DSERR_INVALIDPARAM;
  }
  p_mode_ = dwMode;
  source_pending_ = true;
  if (dwApply == DS3D_IMMEDIATE) {
    commit_source_settings();
    refresh_voice();
  }
  return DS_OK;
}

HRESULT NativeSoundBuffer::Get(REFGUID rgid, ULONG x1, LPVOID p1, ULONG x2, LPVOID p2,
                               ULONG x3, ULONG* px4) {
  (void)rgid;
  (void)x1;
  (void)p1;
  (void)x2;
  (void)p2;
  (void)x3;
  if (!px4) return kPointer;
  *px4 = 0;
  return DSERR_NOINTERFACE;
}

HRESULT NativeSoundBuffer::Set(REFGUID rgid, ULONG x1, LPVOID p1, ULONG x2, LPVOID p2, ULONG x3) {
  (void)rgid;
  (void)x1;
  (void)p1;
  (void)x2;
  (void)p2;
  (void)x3;
  return DSERR_NOINTERFACE;
}

HRESULT NativeSoundBuffer::QuerySupport(REFGUID rgid, ULONG x1, ULONG* px2) {
  (void)rgid;
  (void)x1;
  if (!px2) return kPointer;
  *px2 = 0;
  return DSERR_NOINTERFACE;
}

void NativeSoundBuffer::refresh_voice() {
  if (voice_ < 0) return;
  fl_port::AudioBackend* backend = fl_port::default_audio_backend();
  if (!backend || !backend->is_initialized()) return;
  const bool spatial = spatialization_enabled();
  const float gain = gain_for_volume(volume_) * (spatial ? distance_gain() : 1.0f);
  const float pan = spatial ? spatial_pan() : static_cast<float>(pan_) / 10000.0f;
  const std::uint32_t rate = frequency_ ? frequency_ : format_.nSamplesPerSec;
  backend->update_pcm(voice_, gain, pan, rate);
}

bool NativeSoundBuffer::spatialization_enabled() const {
  return (flags_ & DSBCAPS_CTRL3D) != 0 && mode_ != DS3DMODE_DISABLE;
}

float NativeSoundBuffer::distance_gain() const {
  const float dx = x_ - listener_->x;
  const float dy = y_ - listener_->y;
  const float dz = z_ - listener_->z;
  const float dist = std::sqrt(dx * dx + dy * dy + dz * dz) * listener_->distance_factor;
  if (dist <= min_distance_) return 1.0f;
  if (dist >= max_distance_) return 0.0f;
  const float span = std::max(1.0e-5f, max_distance_ - min_distance_);
  return std::clamp(1.0f - listener_->rolloff_factor * (dist - min_distance_) / span, 0.0f, 1.0f);
}

float NativeSoundBuffer::spatial_pan() const {
  const float dx = x_ - listener_->x;
  const float dz = z_ - listener_->z;
  const float distance = std::sqrt(dx * dx + dz * dz);
  if (distance <= 1.0e-5f) return 0.0f;
  const float front_length = std::sqrt(listener_->front_x * listener_->front_x +
                                       listener_->front_y * listener_->front_y +
                                       listener_->front_z * listener_->front_z);
  if (front_length <= 1.0e-5f) return 0.0f;
  const float nx = listener_->front_x / front_length;
  const float nz = listener_->front_z / front_length;
  const float right_x = -nz;
  const float right_z = nx;
  return std::clamp((dx * right_x + dz * right_z) / distance, -1.0f, 1.0f);
}

std::vector<float> NativeSoundBuffer::decoded_pcm() const {
  std::vector<float> out;
  const unsigned bits = format_.wBitsPerSample;
  if ((format_.wFormatTag != WAVE_FORMAT_PCM && format_.wFormatTag != WAVE_FORMAT_IEEE_FLOAT) ||
      bits == 0) {
    return out;
  }
  const std::size_t bytes_per_sample = bits / 8;
  if (bytes_per_sample == 0) return out;
  const std::size_t count = bytes_.size() / bytes_per_sample;
  out.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    const unsigned char* p = bytes_.data() + i * bytes_per_sample;
    float sample = 0.0f;
    if (format_.wFormatTag == WAVE_FORMAT_IEEE_FLOAT && bits == 32) {
      std::memcpy(&sample, p, sizeof(sample));
      if (!std::isfinite(sample)) sample = 0.0f;
    } else if (bits == 8) {
      sample = static_cast<float>(static_cast<int>(p[0]) - 128) / 128.0f;
    } else if (bits == 16) {
      std::int16_t value{};
      std::memcpy(&value, p, sizeof(value));
      sample = static_cast<float>(value) / 32768.0f;
    } else if (bits == 24) {
      std::int32_t value = static_cast<std::int32_t>(p[0]) |
                           (static_cast<std::int32_t>(p[1]) << 8) |
                           (static_cast<std::int32_t>(p[2]) << 16);
      if (value & 0x800000) value |= static_cast<std::int32_t>(0xff000000);
      sample = static_cast<float>(value) / 8388608.0f;
    } else if (bits == 32) {
      std::int32_t value{};
      std::memcpy(&value, p, sizeof(value));
      sample = static_cast<float>(static_cast<double>(value) / 2147483648.0);
    }
    out.push_back(std::clamp(sample, -1.0f, 1.0f));
  }
  return out;
}

DWORD NativeSoundBuffer::current_status() const {
  if (!playing_) return 0;
  if (voice_ >= 0) {
    fl_port::AudioBackend* backend = fl_port::default_audio_backend();
    if (!backend || !backend->is_playing(voice_)) return 0;
  }
  DWORD status = DSBSTATUS_PLAYING;
  if (looping_) status |= DSBSTATUS_LOOPING;
  return status;
}

} // anonymous namespace

HRESULT fl_port_directsound_factory(REFIID iid, void** output) {
  if (!output) return kPointer;
  *output = nullptr;
  if (guid_equal(iid, GUID{})) {
    return DSERR_NOINTERFACE;
  }
  if (guid_equal(iid, IID_IUnknown) || guid_equal(iid, IID_IDirectSound)) {
    NativeDirectSound* object = new (std::nothrow) NativeDirectSound();
    if (!object) return DSERR_OUTOFMEMORY;
    object->AddRef();
    *output = static_cast<IDirectSound*>(object);
    return DS_OK;
  }
  return DSERR_NOINTERFACE;
}

namespace fl_port {
namespace {
std::mutex factory_lifecycle;
bool factory_registered = false;
}

HRESULT init_directsound_factory() {
  std::lock_guard<std::mutex> lock(factory_lifecycle);
  if (factory_registered) return S_FALSE;
  if (!register_com_class(CLSID_DirectSound, &fl_port_directsound_factory)) {
    return DSERR_GENERIC;
  }
  factory_registered = true;
  return S_OK;
}

void shutdown_directsound_factory() {
  std::lock_guard<std::mutex> lock(factory_lifecycle);
  if (!factory_registered) return;
  unregister_com_class(CLSID_DirectSound);
  factory_registered = false;
}

}

HRESULT NativeDirectSound::QueryInterface(REFGUID riid, void** ppvObject) {
  if (!ppvObject) return kPointer;
  *ppvObject = nullptr;
  if (guid_equal(riid, GUID{})) {
    return DSERR_NOINTERFACE;
  }
  if (guid_equal(riid, IID_IUnknown) || guid_equal(riid, IID_IDirectSound)) {
    *ppvObject = static_cast<IDirectSound*>(this);
    AddRef();
    return DS_OK;
  }
  return DSERR_NOINTERFACE;
}

HRESULT NativeDirectSound::CreateSoundBuffer(LPCDSBUFFERDESC lpcDSBufferDesc,
                                             LPLPDIRECTSOUNDBUFFER lplpDirectSoundBuffer,
                                             IUnknown* pUnkOuter) {
  (void)pUnkOuter;
  if (!lplpDirectSoundBuffer || !lpcDSBufferDesc) return DSERR_INVALIDPARAM;
  *lplpDirectSoundBuffer = nullptr;
  if (lpcDSBufferDesc->dwSize != sizeof(DSBUFFERDESC) &&
      lpcDSBufferDesc->dwSize != sizeof(DSBUFFERDESC1)) {
    return DSERR_INVALIDPARAM;
  }
  const bool primary = (lpcDSBufferDesc->dwFlags & DSBCAPS_PRIMARYBUFFER) != 0;
  if (primary) {
    if (lpcDSBufferDesc->dwBufferBytes != 0) return DSERR_INVALIDPARAM;
    if (lpcDSBufferDesc->lpwfxFormat) {
      const WAVEFORMATEX& f = *lpcDSBufferDesc->lpwfxFormat;
      if (!valid_pcm_format(f)) {
        return DSERR_BADFORMAT;
      }
    }
  } else {
    if (lpcDSBufferDesc->dwBufferBytes == 0 || !lpcDSBufferDesc->lpwfxFormat) {
      return DSERR_INVALIDPARAM;
    }
    const WAVEFORMATEX& f = *lpcDSBufferDesc->lpwfxFormat;
    if (!valid_pcm_format(f) || lpcDSBufferDesc->dwBufferBytes % f.nBlockAlign != 0) {
      return DSERR_BADFORMAT;
    }
  }
  NativeSoundBuffer* buffer = nullptr;
  try {
    buffer = new (std::nothrow) NativeSoundBuffer(lpcDSBufferDesc, listener_);
  } catch (const std::bad_alloc&) {
    return DSERR_OUTOFMEMORY;
  }
  if (!buffer) return DSERR_OUTOFMEMORY;
  buffer->AddRef();
  *lplpDirectSoundBuffer = static_cast<IDirectSoundBuffer*>(buffer);
  return DS_OK;
}

HRESULT NativeDirectSound::GetCaps(LPDSCAPS lpDSCaps) {
  if (!lpDSCaps) return DSERR_INVALIDPARAM;
  *lpDSCaps = DSCAPS{};
  lpDSCaps->dwSize = sizeof(*lpDSCaps);
  lpDSCaps->dwFlags = DSCAPS_EMULDRIVER;
  lpDSCaps->dwPrimaryBuffers = 1;
  lpDSCaps->dwPlayCpuOverheadSwBuffers = 0;
  return DS_OK;
}

HRESULT NativeDirectSound::DuplicateSoundBuffer(LPDIRECTSOUNDBUFFER lpDsbOriginal,
                                                LPLPDIRECTSOUNDBUFFER lplpDsbDuplicate) {
  if (!lpDsbOriginal || !lplpDsbDuplicate) return DSERR_INVALIDPARAM;
  DSBCAPS original_caps{};
  if (lpDsbOriginal->GetCaps(&original_caps) < 0) return DSERR_BUFFERLOST;
  if ((original_caps.dwFlags & DSBCAPS_PRIMARYBUFFER) != 0) return DSERR_INVALIDPARAM;
  if (original_caps.dwBufferBytes == 0) return DSERR_BUFFERLOST;
  DSBUFFERDESC desc{};
  desc.dwSize = sizeof(DSBUFFERDESC);
  desc.dwFlags = original_caps.dwFlags;
  desc.dwBufferBytes = original_caps.dwBufferBytes;
  WAVEFORMATEX format{};
  DWORD written = 0;
  if (lpDsbOriginal->GetFormat(&format, sizeof(format), &written) < 0) return DSERR_BUFFERLOST;
  desc.lpwfxFormat = &format;
  NativeSoundBuffer* duplicate = new (std::nothrow) NativeSoundBuffer(&desc, listener_);
  if (!duplicate) return DSERR_OUTOFMEMORY;
  NativeSoundBuffer* original_buffer = static_cast<NativeSoundBuffer*>(lpDsbOriginal);
  if (!original_buffer->ring_source_ || !original_buffer->ring_source_->valid() ||
      original_buffer->primary_buffer() || original_buffer->bytes_.size() != original_caps.dwBufferBytes) {
    delete duplicate;
    return DSERR_BUFFERLOST;
  }
  duplicate->flags_ = original_buffer->flags_;
  duplicate->bytes_ = original_buffer->bytes_;
  duplicate->format_ = original_buffer->format_;
  duplicate->ring_source_ = original_buffer->ring_source_;
  duplicate->staging_.assign(original_buffer->bytes_.size(), 0);
  duplicate->volume_ = original_buffer->volume_;
  duplicate->pan_ = original_buffer->pan_;
  duplicate->frequency_ = original_buffer->frequency_;
  duplicate->play_cursor_ = original_buffer->play_cursor_;
  duplicate->write_cursor_ = original_buffer->write_cursor_;
  duplicate->last_lock_offset_ = original_buffer->last_lock_offset_;
  duplicate->last_backend_consumed_bytes_ = original_buffer->last_backend_consumed_bytes_;
  duplicate->AddRef();
  *lplpDsbDuplicate = static_cast<IDirectSoundBuffer*>(duplicate);
  return DS_OK;
}

HRESULT NativeDirectSound::SetCooperativeLevel(HWND hwnd, DWORD dwLevel) {
  if (dwLevel < DSSCL_NORMAL || dwLevel > DSSCL_WRITEPRIMARY) {
    return DSERR_INVALIDPARAM;
  }
  window_ = hwnd;
  cooperative_level_ = dwLevel;
  return DS_OK;
}

HRESULT NativeDirectSound::Compact() {
  return DS_OK;
}

HRESULT NativeDirectSound::GetSpeakerConfig(LPDWORD lpdwSpeakerConfig) {
  if (!lpdwSpeakerConfig) return DSERR_INVALIDPARAM;
  *lpdwSpeakerConfig = speaker_config_;
  return DS_OK;
}

HRESULT NativeDirectSound::SetSpeakerConfig(DWORD dwSpeakerConfig) {
  speaker_config_ = dwSpeakerConfig;
  return DS_OK;
}

HRESULT NativeDirectSound::Initialize(LPCGUID lpcGuid) {
  listener_ = std::make_shared<ListenerState>();
  if (lpcGuid == nullptr || guid_equal(*lpcGuid, GUID{})) {
    return DS_OK;
  }
  return DSERR_INVALIDPARAM;
}
