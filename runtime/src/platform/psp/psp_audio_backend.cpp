#include "audio_backend.h"

AudioBackend& AudioBackend::Instance()
{
    static AudioBackend instance;
    return instance;
}

bool AudioBackend::Init(uint32_t sampleRate, uint32_t channels)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_initialized = sampleRate > 0 && channels == 2;
    return m_initialized;
}

void AudioBackend::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_initialized = false;
}

// Keep guest DSP/AI timing active while PSP sound output is deferred.
bool AudioBackend::PushWiiAiSamplesBE16(const uint8_t* data, size_t bytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_initialized && data && bytes >= 4;
}

bool AudioBackend::PushSamplesLE16(const int16_t* samples, size_t sampleCount)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_initialized && samples && sampleCount >= 2;
}

void AudioBackend::SetMasterVolume(float volume)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_masterVolume = volume;
}

void AudioBackend::SetMuted(bool muted)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_muted = muted;
}
