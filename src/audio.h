#pragma once

#include <SDL2/SDL.h>

#include <vector>

class Audio {
public:
    bool init();
    void shutdown();

    void chomp();
    void power();
    void ghost();
    void death();
    void level();
    void gameOver();
    void start();
    void click();

private:
    struct Voice {
        float phase = 0.0f;
        float freq = 440.0f;
        float endFreq = 440.0f;
        float age = 0.0f;
        float delay = 0.0f;
        float duration = 0.1f;
        float volume = 0.15f;
        int wave = 0;  // 0 square, 1 sine
    };

    SDL_AudioDeviceID device_ = 0;
    int sampleRate_ = 44100;
    std::vector<Voice> voices_;
    int chompFlip_ = 0;

    void addVoice(float startFreq, float endFreq, float duration, float volume,
                  int wave, float delay = 0.0f);
    static void audioCallback(void* userdata, Uint8* stream, int length);
};
