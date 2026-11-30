#pragma once

#include <cstddef>
#include <cstdint>

namespace WpadContract {

inline constexpr std::size_t kChannelCount = 4;
inline constexpr int32_t kStatusDisabled = 0;
inline constexpr int32_t kStatusReady = 3;
inline constexpr int32_t kErrorNoController = -1;
inline constexpr int32_t kErrorNotReady = -2;
inline constexpr int32_t kErrorBadChannel = -6;
inline constexpr int32_t kExtensionCore = 0;

class State {
public:
    void Initialize() { m_initialized = true; }
    bool IsInitialized() const { return m_initialized; }
    int32_t GetLibraryStatus() const { return m_initialized ? kStatusReady : kStatusDisabled; }

    int32_t GetDataFormat(uint32_t chan) const
    {
        if (chan >= kChannelCount) {
            return kErrorBadChannel;
        }
        return m_initialized ? 0 : kErrorNotReady;
    }

    int32_t SetDataFormat(uint32_t chan, int32_t format) const
    {
        (void)format;
        if (chan >= kChannelCount) {
            return kErrorBadChannel;
        }
        return m_initialized ? kErrorNoController : kErrorNotReady;
    }

private:
    bool m_initialized = false;
};

} // namespace WpadContract
