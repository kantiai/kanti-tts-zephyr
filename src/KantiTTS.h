#pragma once
#include "kanti.h"

class KantiTTS {
public:
    static constexpr unsigned sampleRate = KANTI_SAMPLE_RATE;
    static kanti_result say(const char *text, int16_t *pcm, size_t capacity,
                            uint32_t seed = KANTI_SEED) {
        return kanti_say(text, seed, pcm, capacity);
    }
    static kanti_result stream(const char *text, kanti_sink sink, void *user = nullptr,
                               uint32_t seed = KANTI_SEED) {
        return kanti_stream(text, seed, sink, user);
    }
    template<class Player>
    static kanti_result speak(const char *text, Player &player, uint32_t seed = KANTI_SEED) {
        auto result = stream(text, [](const int16_t *p, size_t n, void *u) {
            return static_cast<Player *>(u)->write(p, n) ? 0 : 1;
        }, &player, seed);
        if (result.status == KANTI_OK && !player.play(sampleRate)) result.status = KANTI_SINK_ERROR;
        return result;
    }
};
