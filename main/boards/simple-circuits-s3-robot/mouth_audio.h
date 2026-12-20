#pragma once
#include <atomic>
#include <cstdint>

// Written by the audio output task and read by the display task.
inline std::atomic<uint32_t> jolly_mouth_level{0};
inline std::atomic<uint32_t> jolly_mouth_updated_ms{0};
inline std::atomic<int32_t> jolly_mic_peak{0};
inline std::atomic<int32_t> jolly_mic_mean{0};
