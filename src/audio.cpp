#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTau = kPi * 2.0f;
}

bool Audio::init() {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
    SDL_AudioSpec want{};
    SDL_AudioSpec have{};
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = &Audio::audioCallback;
    want.userdata = this;
    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (device_ == 0) return false;
    sampleRate_ = have.freq > 0 ? have.freq : 44100;
    SDL_PauseAudioDevice(device_, 0);
    return true;
}

void Audio::shutdown() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
    voices_.clear();
}

void Audio::addVoice(float startFreq, float endFreq, float duration, float volume,
                     int wave, float delay) {
    if (device_ == 0) return;
    Voice voice;
    voice.freq = startFreq;
    voice.endFreq = endFreq;
    voice.duration = duration;
    voice.volume = volume;
    voice.wave = wave;
    voice.delay = delay;
    SDL_LockAudioDevice(device_);
    if (voices_.size() < 48) voices_.push_back(voice);
    SDL_UnlockAudioDevice(device_);
}

void Audio::audioCallback(void* userdata, Uint8* stream, int length) {
    auto* audio = static_cast<Audio*>(userdata);
    auto* out = reinterpret_cast<Sint16*>(stream);
    int frames = length / (sizeof(Sint16) * 2);
    float sampleRate = static_cast<float>(audio->sampleRate_);
    for (int frame = 0; frame < frames; ++frame) {
        float mix = 0.0f;
        for (Voice& voice : audio->voices_) {
            voice.age += 1.0f / sampleRate;
            float t = voice.age - voice.delay;
            if (t < 0.0f) continue;
            if (t >= voice.duration) continue;
            float progress = t / voice.duration;
            float frequency = voice.freq + (voice.endFreq - voice.freq) * progress;
            voice.phase += kTau * frequency / sampleRate;
            if (voice.phase > kTau) voice.phase -= kTau;
            float wave = voice.wave == 1 ? std::sin(voice.phase)
                                         : (std::sin(voice.phase) >= 0.0f ? 1.0f : -1.0f);
            float attack = std::min(1.0f, t / 0.008f);
            float envelope = attack * (1.0f - progress) * (1.0f - progress);
            mix += wave * envelope * voice.volume;
        }
        mix = std::clamp(mix, -1.0f, 1.0f);
        Sint16 value = static_cast<Sint16>(mix * 26000.0f);
        out[frame * 2] = value;
        out[frame * 2 + 1] = value;
    }
    audio->voices_.erase(
        std::remove_if(audio->voices_.begin(), audio->voices_.end(),
                       [](const Voice& voice) {
                           return voice.age >= voice.delay + voice.duration + 0.02f;
                       }),
        audio->voices_.end());
}

void Audio::chomp() {
    float frequency = (chompFlip_++ % 2 == 0) ? 205.0f : 310.0f;
    addVoice(frequency, frequency * 0.82f, 0.055f, 0.16f, 0);
}

void Audio::power() {
    addVoice(520.0f, 110.0f, 0.38f, 0.22f, 1);
    addVoice(270.0f, 720.0f, 0.32f, 0.10f, 0, 0.05f);
}

void Audio::ghost() {
    addVoice(760.0f, 1500.0f, 0.19f, 0.18f, 0);
    addVoice(1500.0f, 980.0f, 0.13f, 0.10f, 1, 0.16f);
}

void Audio::death() {
    addVoice(620.0f, 72.0f, 0.85f, 0.24f, 0);
    addVoice(310.0f, 45.0f, 0.9f, 0.12f, 1, 0.06f);
}

void Audio::level() {
    addVoice(523.0f, 523.0f, 0.12f, 0.13f, 1, 0.0f);
    addVoice(659.0f, 659.0f, 0.12f, 0.13f, 1, 0.11f);
    addVoice(784.0f, 784.0f, 0.12f, 0.13f, 1, 0.22f);
    addVoice(1046.0f, 1046.0f, 0.22f, 0.13f, 1, 0.33f);
}

void Audio::gameOver() {
    addVoice(392.0f, 392.0f, 0.18f, 0.15f, 0, 0.0f);
    addVoice(330.0f, 330.0f, 0.18f, 0.15f, 0, 0.18f);
    addVoice(262.0f, 262.0f, 0.22f, 0.15f, 0, 0.36f);
    addVoice(196.0f, 98.0f, 0.55f, 0.18f, 0, 0.58f);
}

void Audio::start() {
    addVoice(523.0f, 523.0f, 0.09f, 0.12f, 1, 0.0f);
    addVoice(659.0f, 659.0f, 0.09f, 0.12f, 1, 0.08f);
    addVoice(784.0f, 784.0f, 0.09f, 0.12f, 1, 0.16f);
    addVoice(1046.0f, 1046.0f, 0.16f, 0.12f, 1, 0.24f);
}

void Audio::click() {
    addVoice(660.0f, 520.0f, 0.045f, 0.09f, 0);
}
