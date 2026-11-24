#if defined(FL_LINUX_32BIT)

#include "linux_port/alsa_audio_backend.h"
#include "linux_port/audio_wav.h"

#include <alsa/asoundlib.h>
#include <cstring>
#include <iostream>
#include <fstream>
#include <iterator>
#include <vector>

namespace fl_port {

AlsaAudioBackend::AlsaAudioBackend() = default;
AlsaAudioBackend::~AlsaAudioBackend() { shutdown(); }

bool AlsaAudioBackend::init(const AudioConfig& config) {
  if (config.channels != 1 && config.channels != 2) return false;
  if (config.sample_rate <= 0 || config.buffer_frames <= 0) return false;
  config_ = config;
  snd_pcm_t* pcm = nullptr;
  const std::string device_name = config.device_name.empty() ? std::string("default") : config.device_name;
  int rc = snd_pcm_open(&pcm, device_name.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
  if (rc < 0) {
    std::cerr << "[alsa] snd_pcm_open failed: " << snd_strerror(rc) << "\n";
    return false;
  }

  snd_pcm_hw_params_t* params = nullptr;
  snd_pcm_hw_params_alloca(&params);

  auto fail_close = [pcm](const char* what, int code) {
    std::cerr << "[alsa] " << what << " failed: " << snd_strerror(code) << "\n";
    snd_pcm_close(pcm);
    return false;
  };

  if (snd_pcm_hw_params_any(pcm, params) < 0) return fail_close("snd_pcm_hw_params_any", -1);
  if (snd_pcm_hw_params_set_access(pcm, params, SND_PCM_ACCESS_RW_INTERLEAVED) < 0)
    return fail_close("snd_pcm_hw_params_set_access", -1);
  if (snd_pcm_hw_params_set_format(pcm, params, SND_PCM_FORMAT_FLOAT_LE) < 0)
    return fail_close("snd_pcm_hw_params_set_format", -1);
  if (snd_pcm_hw_params_set_channels(pcm, params, (unsigned int)config.channels) < 0)
    return fail_close("snd_pcm_hw_params_set_channels", -1);

  unsigned int rate = (unsigned int)config.sample_rate;
  int dir = 0;
  if (snd_pcm_hw_params_set_rate_near(pcm, params, &rate, &dir) < 0)
    return fail_close("snd_pcm_hw_params_set_rate_near", -1);

  snd_pcm_uframes_t period = (snd_pcm_uframes_t)config.buffer_frames;
  dir = 0;
  if (snd_pcm_hw_params_set_period_size_near(pcm, params, &period, &dir) < 0)
    return fail_close("snd_pcm_hw_params_set_period_size_near", -1);

  if (snd_pcm_hw_params(pcm, params) < 0) return fail_close("snd_pcm_hw_params", -1);

  unsigned int accepted_channels = 0;
  unsigned int accepted_rate = 0;
  snd_pcm_uframes_t accepted_period = 0;
  dir = 0;
  if (snd_pcm_hw_params_get_channels(params, &accepted_channels) < 0)
    return fail_close("snd_pcm_hw_params_get_channels", -1);
  if (snd_pcm_hw_params_get_rate(params, &accepted_rate, &dir) < 0)
    return fail_close("snd_pcm_hw_params_get_rate", -1);
  if (snd_pcm_hw_params_get_period_size(params, &accepted_period, &dir) < 0)
    return fail_close("snd_pcm_hw_params_get_period_size", -1);
  if (accepted_channels == 0 || accepted_rate == 0 || accepted_period == 0) {
    return fail_close("accepted device parameters", -1);
  }

  pcm_ = pcm;
  initialized_ = true;
  master_volume_ = config.master_volume;
  mixer_.set_master_gain(master_volume_);
  mixer_.configure_output(accepted_channels, accepted_rate);
  device_channels_ = accepted_channels;
  device_sample_rate_ = accepted_rate;
  device_frames_ = (std::size_t)accepted_period;
  return true;
}

void AlsaAudioBackend::shutdown() {
  if (pcm_) {
    snd_pcm_close((snd_pcm_t*)pcm_);
    pcm_ = nullptr;
  }
  initialized_ = false;
}

int AlsaAudioBackend::play_sound(const std::string& name, float volume, bool loop) {
  std::ifstream file(name, std::ios::binary);
  if (!file) return -1;
  const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
  AudioPcmData pcm;
  if (!decode_wav(bytes.data(), bytes.size(), pcm)) return -1;
  return play_pcm(pcm.samples.data(), pcm.samples.size() / pcm.channels, pcm.channels,
                  volume, 0.0f, loop, pcm.sample_rate);
}

int AlsaAudioBackend::play_pcm(const float* samples, std::size_t frames, unsigned channels,
                               float volume, float pan, bool loop, std::uint32_t sample_rate) {
  if (!initialized_ || (channels != 1 && channels != 2)) return -1;
  return mixer_.play(samples, frames, channels, loop, volume, pan, sample_rate);
}

void AlsaAudioBackend::stop_sound(int handle) { mixer_.stop(handle); }
void AlsaAudioBackend::stop_all() { mixer_.stop_all(); }
void AlsaAudioBackend::set_master_volume(float v) {
  master_volume_ = v;
  if (v < 0.0f) master_volume_ = 0.0f;
  if (v > 1.0f) master_volume_ = 1.0f;
  mixer_.set_master_gain(master_volume_);
}

void AlsaAudioBackend::update() {
  if (!pcm_ || !initialized_ || device_frames_ == 0 || device_channels_ == 0) return;
  const std::size_t requested_frames = device_frames_;
  const unsigned channels = device_channels_;
  std::vector<float> buf(requested_frames * channels, 0.0f);
  mixer_.mix(buf.data(), requested_frames);
  last_update_frames_ = requested_frames;
  last_update_channels_ = channels;
  last_output_bytes_ = 0;

  snd_pcm_t* dev = (snd_pcm_t*)pcm_;
  std::size_t submitted_frames = 0;
  while (submitted_frames < requested_frames) {
    const void* p = buf.data() + submitted_frames * channels;
    const snd_pcm_uframes_t remaining = (snd_pcm_uframes_t)(requested_frames - submitted_frames);
    snd_pcm_sframes_t written = snd_pcm_writei(dev, p, remaining);
    if (written > 0) {
      submitted_frames += (std::size_t)written;
      last_output_bytes_ = submitted_frames * channels * sizeof(float);
    } else if (written == 0) {
      const int recover = snd_pcm_recover(dev, 0, 1);
      if (recover < 0) {
        std::cerr << "[alsa] snd_pcm_writei returned 0; snd_pcm_recover failed: "
                  << snd_strerror(recover) << "\n";
        break;
      }
    } else {
      const int recover = snd_pcm_recover(dev, (int)written, 0);
      if (recover < 0) {
        std::cerr << "[alsa] snd_pcm_writei failed: " << snd_strerror((int)written)
                  << "; snd_pcm_recover failed: " << snd_strerror(recover) << "\n";
        break;
      }
    }
  }
  if (submitted_frames != requested_frames) {
    std::cerr << "[alsa] incomplete PCM write: " << submitted_frames << " of "
              << requested_frames << " frames\n";
  }
}

}  // namespace fl_port

#endif  // FL_LINUX_32BIT
