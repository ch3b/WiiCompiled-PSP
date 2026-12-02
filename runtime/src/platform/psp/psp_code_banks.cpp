#include "psp_code_banks.h"
#include "psp_menu_timing.h"
#if defined(MKW_PSP_BOOT_SAMPLER)
#include "guest_abi/cpu_context.h"
#endif

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <cstdlib>
#include <cstdio>
#include <stdexcept>
#include <utility>

#if defined(MKW_PSP_RUNTIME)
#include <pspiofilemgr.h>
#include <pspsysmem.h>
#include <psputils.h>
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
#include <pspthreadman.h>
#endif
namespace PspGx {
bool TrimDecodedTextureCache() __attribute__((weak));
}
#endif

#if defined(MKW_PSP_RUNTIME) && (defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF))
extern "C" int g_gxFrameCount;
#endif

namespace {
#if defined(MKW_PSP_BOOT_SAMPLER)
const char* StartupTraceTarget(uint32_t address)
{
#if defined(MKW_PSP_BOOT_ENTRY_LIST_APPEND)
    if (address == MKW_PSP_BOOT_ENTRY_LIST_APPEND) return "List_Append";
#endif
#if defined(MKW_PSP_BOOT_ENTRY_METER)
    if (address == MKW_PSP_BOOT_ENTRY_METER) return "ProcessMeter";
#endif
#if defined(MKW_PSP_BOOT_ENTRY_8E7C)
    if (address == MKW_PSP_BOOT_ENTRY_8E7C) return "80008E7C";
#endif
#if defined(MKW_PSP_BOOT_ENTRY_8E80)
    if (address == MKW_PSP_BOOT_ENTRY_8E80) return "80008E80";
#endif
    return "";
}
bool traceStartupCalls = false;
void TraceStartupBankCall(const char* phase, uint32_t linked, uint32_t address) noexcept
{
    static unsigned records = 0;
    const char* target = StartupTraceTarget(linked);
    if (records >= 4096 || (!traceStartupCalls && !*target)) return;
    ++records;
    const auto* cpu = TryGetCpuContext();
    if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
        std::fprintf(log, "bank call %s linked=%08lx native=%08lx lr=%08lx sp=%08lx %s\n",
                     phase, static_cast<unsigned long>(linked), static_cast<unsigned long>(address),
                     static_cast<unsigned long>(cpu ? cpu->lr : 0),
                     static_cast<unsigned long>(cpu ? cpu->gpr[1] : 0), target);
        std::fclose(log);
    }
}
#endif

#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
bool profileRaceBanks = false;
bool preferRaceBankBufferReuse = false;

bool traceRaceBankAccess = false;
bool traceRaceBankEntries = false;

void TraceRaceBankAccess(size_t bank, uint32_t linkedEntry)
{
    // Consecutive requests to the same bank cannot change an ideal or LRU
    // simulation. Capture a bounded window past the opening fade.
    constexpr int firstFrame = 615, lastFrame = 617;
    constexpr size_t capacity = 8192;
    static_assert(PspCode::kMaxBanks <= 256);
    static std::array<uint8_t, capacity> sequence{};
    static int frame = -1;
    static size_t count = 0, buffered = 0, written = 0;
    static size_t previous = PspCode::kMaxBanks;
    static std::FILE* capture = nullptr;
    const size_t recordSize = traceRaceBankEntries ? 4 : 1;
    const auto flush = [&] {
        if (capture && buffered)
            written += std::fwrite(sequence.data(), 1, buffered, capture);
        buffered = 0;
    };

    const int current = g_gxFrameCount;
    if (current != frame) {
        if (frame >= firstFrame && frame <= lastFrame) {
            flush();
            if (capture && std::fclose(capture) != 0) written = 0;
            capture = nullptr;
            char line[112];
            std::snprintf(line, sizeof(line),
                          "[psp race bank access] frame=%d transitions=%zu written=%zu record_bytes=%zu\n",
                          frame, count, written, recordSize);
            std::fputs(line, stderr);
        }
        frame = current;
        count = buffered = written = 0;
        previous = PspCode::kMaxBanks;
        if (current >= firstFrame && current <= lastFrame) {
            char path[64];
            std::snprintf(path, sizeof(path), "race-bank-%s-%d.bin",
                          traceRaceBankEntries ? "entries" : "access", current);
            capture = std::fopen(path, "wb");
        }
    }
    if (current < firstFrame || current > lastFrame || bank == previous) return;
    previous = bank;
    const uint32_t value = traceRaceBankEntries ? linkedEntry : static_cast<uint32_t>(bank);
    for (size_t byte = 0; byte < recordSize; ++byte)
        sequence[buffered++] = static_cast<uint8_t>(value >> (8 * byte));
    ++count;
    if (buffered == capacity) flush();
}

void ProfileRaceBankMiss(size_t bank, uint32_t entry, size_t bytes, bool evictedOther,
                         unsigned idleReleases, bool reusedBuffer)
{
    if (!profileRaceBanks) return;
    struct Miss {
        uint32_t count, bytes, entry;
    };
    static std::array<Miss, PspCode::kMaxBanks> misses{};
    static unsigned total = 0, replacements = 0, pressureReleases = 0, reused = 0;
    static int firstFrame = 0;
    if (bank >= misses.size()) return;
    if (!total) firstFrame = g_gxFrameCount;
    auto& record = misses[bank];
    ++record.count;
    record.bytes += static_cast<uint32_t>(bytes);
    record.entry = entry;
    replacements += evictedOther;
    pressureReleases += idleReleases;
    reused += reusedBuffer;
    if (++total < 4096) return;

    char line[384];
    size_t used = std::snprintf(line, sizeof(line),
                               "[psp race banks] frames=%d-%d misses=%u replacements=%u pressure_releases=%u reused=%u top=",
                               firstFrame, g_gxFrameCount, total, replacements, pressureReleases, reused);
    for (size_t rank = 0; rank < 8; ++rank) {
        const auto hottest = std::max_element(misses.begin(), misses.end(), [](const Miss& a, const Miss& b) {
            return a.count < b.count;
        });
        if (!hottest->count) break;
        const int wrote = std::snprintf(line + used, sizeof(line) - used,
                                       "%s%zu:%u:%u:%08x", rank ? "," : "",
                                       static_cast<size_t>(hottest - misses.begin()), hottest->count,
                                       hottest->bytes / 1024, hottest->entry);
        if (wrote < 0 || static_cast<size_t>(wrote) >= sizeof(line) - used - 1) break;
        used += static_cast<size_t>(wrote);
        hottest->count = 0;
    }
    line[used++] = '\n';
    line[used] = '\0';
    std::fputs(line, stderr);
    misses.fill({});
    total = replacements = pressureReleases = reused = 0;
}
#endif

#if defined(MKW_PSP_RUNTIME) && (defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF))
void ProfileMenuMiss(uint32_t entry)
{
    static const bool traceClassNavigation = [] {
        auto* file = std::fopen("qa-profile-class-bank-misses", "rb");
        if (!file) return false;
        std::fclose(file);
        return true;
    }();
    if (traceClassNavigation && g_gxFrameCount >= 230 && g_gxFrameCount <= 440) {
        char line[112];
        std::snprintf(line, sizeof(line), "[psp class bank miss] gx=%d linked=%08lx\n",
                      g_gxFrameCount, static_cast<unsigned long>(entry));
        std::fputs(line, stderr);
    }
    static const bool enabled = [] {
        auto* file = std::fopen("qa-profile-menu", "rb");
        if (file) std::fclose(file);
        return file != nullptr;
    }();
    if (!enabled || g_gxFrameCount < 105 || g_gxFrameCount > 570) return;
    // Sample two frames per 16. One log write aggregates up to 16 misses.
    static char line[192];
    static unsigned used = 0;
    if (g_gxFrameCount % 16 >= 2) return;
    used += std::snprintf(line + used, sizeof(line) - used, " %08lx", static_cast<unsigned long>(entry));
    if (used >= 16 * 9) {
        char message[240];
        std::snprintf(message, sizeof(message), "[menu misses] frame=%d%s\n", g_gxFrameCount, line);
        std::fputs(message, stderr);
        used = 0;
    }
}
#endif

void Read(std::FILE* file, void* bytes, std::size_t size)
{
    if (std::fread(bytes, 1, size, file) != size)
        throw std::runtime_error("Truncated PSP code bank");
}

void Seek(std::FILE* file, uint32_t offset)
{
    if (std::fseek(file, offset, SEEK_SET) != 0)
        throw std::runtime_error("Cannot seek PSP code bank");
}
}

namespace PspCode {
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
namespace {
constexpr const char* kProfiledFunctionNames[] = {
    "", "func_80078EF0", "func_8019A188", "func_8007A970", "func_8007A990",
    "func_800791F0", "func_80564D60", "func_8051B9D4",
};
void RecordHotFunctionTime(uint8_t kind, uint64_t elapsed)
{
    struct Timing {
        unsigned calls;
        uint64_t totalMicros;
        uint64_t maxMicros;
    };
    static Timing timings[std::size(kProfiledFunctionNames)]{};
    auto& timing = timings[kind];
    timing.totalMicros += elapsed;
    timing.maxMicros = std::max(timing.maxMicros, elapsed);
    const unsigned period = kind >= 3 ? 64 : 512;
    if (++timing.calls % period == 0) {
        char line[160];
        std::snprintf(line, sizeof(line), "[psp hot] %s calls=%u inclusive_ms=%llu max_us=%llu\n",
                     kProfiledFunctionNames[kind],
                     timing.calls, static_cast<unsigned long long>(timing.totalMicros / 1000),
                     static_cast<unsigned long long>(timing.maxMicros));
        std::fputs(line, stderr);
    }
}
}
#endif

Banks::Banks(const char* path) : file_(nullptr)
{
    static_assert(sizeof(Bank) == 20);
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path, "rb"), std::fclose);
    if (!file || std::fseek(file.get(), 0, SEEK_END) != 0)
        throw std::runtime_error("Cannot open PSP code bank file");
    const auto length = std::ftell(file.get());
    Seek(file.get(), 0);
    uint32_t header[4];
    Read(file.get(), header, sizeof(header));
    if (std::memcmp(header, "MKWB", 4) != 0 || (header[1] != 1 && header[1] != 2) ||
        header[2] == 0 || header[2] > banks_.size() || header[3] != header[2] * sizeof(Bank))
        throw std::runtime_error("Invalid PSP code bank header");

    compactJumps_ = header[1] == 2;
    count_ = header[2];
    Read(file.get(), banks_.data(), count_ * sizeof(Bank));
    uint64_t nextOffset = sizeof(header) + header[3];
    uint64_t lastAddress = 0;
    for (const auto& bank : std::span(banks_).first(count_)) {
        if (bank.offset != nextOffset || bank.recordOffset != nextOffset + bank.size ||
            !bank.size || bank.size % 4 || bank.address % 4 || bank.address < lastAddress)
            throw std::runtime_error("Invalid PSP code bank directory");
        lastAddress = uint64_t(bank.address) + bank.size;
        const uint32_t jumpCount = compactJumps_ ? bank.recordCount >> 16 : 0;
        const uint32_t otherCount = compactJumps_ ? bank.recordCount & 0xffffu : bank.recordCount;
        nextOffset = uint64_t(bank.recordOffset) + uint64_t(jumpCount) * 4 + uint64_t(otherCount) * 12;
        if (lastAddress > UINT32_MAX || length < 0 || nextOffset > uint64_t(length))
            throw std::runtime_error("PSP code bank outside its address or file bounds");
    }
    if (nextOffset != uint64_t(length))
        throw std::runtime_error("Unexpected data at end of PSP code bank file");
#if defined(MKW_PSP_RUNTIME)
    codeFile_ = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (codeFile_ < 0)
        throw std::runtime_error("Cannot open PSP code bank for bulk reads");
#endif
    file_ = file.release();
}

Banks::~Banks()
{
#if defined(MKW_PSP_RUNTIME)
    sceIoClose(codeFile_);
#endif
    std::fclose(file_);
}

size_t Banks::FindBank(uint32_t linkedEntry) const
{
    if (linkedEntry % 4)
        throw std::out_of_range("PSP entry outside code banks");
    if (lastFoundBank_ < count_) {
        const auto& last = banks_[lastFoundBank_];
        if (linkedEntry >= last.address && linkedEntry - last.address < last.size)
            return lastFoundBank_;
    }
    // The file reader verifies that banks are sorted and cannot overlap.
    const auto after = std::upper_bound(banks_.begin(), banks_.begin() + count_, linkedEntry,
        [](uint32_t address, const Bank& bank) { return address < bank.address; });
    if (after == banks_.begin())
        throw std::out_of_range("PSP entry outside code banks");
    const auto& bank = *(after - 1);
    if (linkedEntry - bank.address >= bank.size)
        throw std::out_of_range("PSP entry outside code banks");
    lastFoundBank_ = static_cast<size_t>(after - banks_.begin() - 1);
    return lastFoundBank_;
}

size_t Banks::Size(size_t index) const
{
    if (index >= count_) throw std::out_of_range("PSP code bank index");
    return banks_[index].size;
}

uint32_t Banks::Address(size_t index) const
{
    if (index >= count_) throw std::out_of_range("PSP code bank index");
    return banks_[index].address;
}

void Banks::Load(size_t index, std::span<uint32_t> buffer, uint32_t address,
                 uint32_t globalPointerDelta, uint32_t residentBase,
                 ResolveAddress resolve, void* context)
{
    const size_t size = Size(index);
    const auto& bank = banks_[index];
    if (size > buffer.size_bytes() || address % 4 || uint64_t(address) + size > UINT32_MAX || !resolve)
        throw std::runtime_error("Invalid PSP code bank destination");

    {
        PSP_TIME_SCOPE(codeBankRead);
#if defined(MKW_PSP_RUNTIME)
        // Read the instructions straight into the aligned destination. Keep
        // stdio buffering for the smaller relocation records.
        if (sceIoLseek(codeFile_, bank.offset, PSP_SEEK_SET) != bank.offset)
            throw std::runtime_error("Cannot seek PSP code bank instructions");
        auto* code = reinterpret_cast<uint8_t*>(buffer.data());
#if defined(MKW_PSP_QA_PERF)
        // Hardware diagnostic for reused executable slots. Keep the current
        // post-relocation D-cache writeback and I-cache invalidation as well.
        static const bool flushBeforeRead = [] {
            auto* marker = std::fopen("qa-bank-pre-read-cache", "rb");
            if (!marker) return false;
            std::fclose(marker);
            return true;
        }();
        if (flushBeforeRead) sceKernelDcacheWritebackInvalidateRange(code, size);
#endif
        for (size_t done = 0; done < size;) {
            const int received = sceIoRead(codeFile_, code + done, size - done);
            if (received <= 0)
                throw std::runtime_error("Truncated PSP code bank instructions");
            done += static_cast<size_t>(received);
        }
        Seek(file_, bank.recordOffset);
#else
        Seek(file_, bank.offset);
        Read(file_, buffer.data(), size);
#endif
    }
    PSP_TIME_SCOPE(codeBankReloc);
    const auto mapped = [&](uint32_t linked, uint32_t offset, uint32_t type) {
        // HI16/LO16 pairs can materialize function pointers that outlive the
        // current bank call. Resolve those through resident entry points when
        // possible so a later indirect call reacquires and pins the bank.
        if (type == 5 || type == 6) {
            const auto result = resolve(linked, context);
            if (result) return result;
        }
        if (linked >= bank.address && linked - bank.address < bank.size)
            return address + (linked - bank.address);
        const auto result = resolve(linked, context);
        if (!result) {
            std::fprintf(stderr,
                         "[PSP bank relocation] bank=%zu base=0x%08x offset=0x%08x type=%u target=0x%08x\n",
                         index, bank.address, offset, type, linked);
            std::fflush(stderr);
            throw std::runtime_error("Missing PSP code bank relocation target");
        }
        return result;
    };

    if (compactJumps_) {
        std::array<uint32_t, 384> offsets;
        for (uint32_t remaining = bank.recordCount >> 16; remaining;) {
            const size_t count = std::min<size_t>(remaining, offsets.size());
            Read(file_, offsets.data(), count * sizeof(offsets[0]));
            remaining -= count;
            for (uint32_t offset : std::span(offsets).first(count)) {
                if (offset % 4 || offset >= size)
                    throw std::runtime_error("Compact PSP bank relocation out of bounds");
                auto& word = buffer[offset / 4];
                if (word >> 26 != 2 && word >> 26 != 3)
                    throw std::runtime_error("Invalid compact PSP bank jump");
                const uint64_t target = uint64_t(residentBase) + ((word & 0x03ffffffu) << 2);
                if (target > UINT32_MAX || (target & 3) || ((address + offset + 4) ^ target) >> 28)
                    throw std::runtime_error("Compact PSP code bank jump cannot reach target");
                word = (word & 0xfc000000u) | ((target >> 2) & 0x03ffffffu);
            }
        }
    }

    struct Record { uint32_t offset, type, symbol; };
    static_assert(sizeof(Record) == 12);
    std::array<Record, 128> records;
    const uint32_t otherCount = compactJumps_ ? bank.recordCount & 0xffffu : bank.recordCount;
    for (uint32_t remaining = otherCount; remaining;) {
        const size_t count = std::min<size_t>(remaining, records.size());
        Read(file_, records.data(), count * sizeof(Record));
        remaining -= count;
        for (const auto& record : std::span(records).first(count)) {
            if (record.offset % 4 || record.offset >= size)
                throw std::runtime_error("PSP code bank relocation out of bounds");
            auto& word = buffer[record.offset / 4];
            switch (record.type) {
            case 4: // R_MIPS_26 uses the already-linked jump target, including any addend.
            case 8: { // Prelinked R_MIPS_26 target in the resident PSP module.
                if (word >> 26 != 2 && word >> 26 != 3)
                    throw std::runtime_error("Invalid PSP code bank jump");
                uint32_t target = 0;
                if (record.type == 4) {
                    const uint32_t linked = ((bank.address + record.offset + 4) & 0xf0000000u) |
                                            ((word & 0x03ffffffu) << 2);
                    target = mapped(linked, record.offset, record.type);
                } else {
                    const uint64_t absolute = uint64_t(residentBase) + record.symbol;
                    if (absolute > UINT32_MAX)
                        throw std::runtime_error("Prelinked PSP code bank target overflows address space");
                    target = static_cast<uint32_t>(absolute);
                }
                if ((target & 3) || ((address + record.offset + 4) ^ target) >> 28)
                    throw std::runtime_error("PSP code bank jump cannot reach target");
                word = (word & 0xfc000000u) | ((target >> 2) & 0x03ffffffu);
                break;
            }
            case 5: // The packer verifies that HI16/LO16 instructions have no symbol addends.
                word = (word & 0xffff0000u) | ((mapped(record.symbol, record.offset, record.type) + 0x8000u) >> 16);
                break;
            case 6:
                word = (word & 0xffff0000u) | (mapped(record.symbol, record.offset, record.type) & 0xffffu);
                break;
            case 9: // Prelinked HI16 target; HI16/LO16 addends are already folded in.
                if (uint64_t(residentBase) + record.symbol > UINT32_MAX)
                    throw std::runtime_error("Prelinked PSP code bank target overflows address space");
                word = (word & 0xffff0000u) |
                       ((residentBase + record.symbol + 0x8000u) >> 16);
                break;
            case 10:
                if (uint64_t(residentBase) + record.symbol > UINT32_MAX)
                    throw std::runtime_error("Prelinked PSP code bank target overflows address space");
                word = (word & 0xffff0000u) | ((residentBase + record.symbol) & 0xffffu);
                break;
            case 7: {
                const int64_t displacement = static_cast<int16_t>(word) +
                    int64_t(mapped(record.symbol, record.offset, record.type)) - record.symbol - static_cast<int32_t>(globalPointerDelta);
                if (displacement < INT16_MIN || displacement > INT16_MAX)
                    throw std::runtime_error("PSP code bank global pointer relocation is out of range");
                word = (word & 0xffff0000u) | (static_cast<uint32_t>(displacement) & 0xffffu);
                break;
            }
            default:
                throw std::runtime_error("Unsupported PSP code bank relocation");
            }
        }
    }
#if defined(MKW_PSP_RUNTIME)
    sceKernelDcacheWritebackRange(buffer.data(), size);
    sceKernelIcacheInvalidateRange(buffer.data(), size);
#endif
}

BankCache::BankCache(Banks& banks, std::span<uint32_t> memory, uint32_t base,
                     size_t slotCount, uint32_t globalPointerDelta, uint32_t residentBase,
                     Banks::ResolveAddress resolve, void* context)
    : banks_(banks), memory_(memory), base_(base), slotCount_(slotCount), slotLimit_(slotCount),
      preferredSlots_(slotCount),
      gpDelta_(globalPointerDelta), residentBase_(residentBase), resolve_(resolve), context_(context)
{
    for (size_t i = 0; i < banks_.Count(); ++i)
        slotWords_ = std::max(slotWords_, (banks_.Size(i) + 63) / 64 * 16);
    if (!slotCount_ || slotCount_ > slots_.size() || slotCount_ > memory_.size() / slotWords_ ||
        base_ % 64 || uint64_t(base_) + uint64_t(slotCount_) * slotWords_ * 4 > UINT32_MAX ||
        !resolve_)
        throw std::runtime_error("Invalid PSP code cache layout");
}

BankCache::BankCache(Banks& banks, size_t preferredSlots, size_t slotCount,
                     uint32_t globalPointerDelta, uint32_t residentBase,
                     Banks::ResolveAddress resolve, void* context)
    : banks_(banks), slotCount_(slotCount), slotLimit_(slotCount), preferredSlots_(preferredSlots),
      gpDelta_(globalPointerDelta), residentBase_(residentBase),
      resolve_(resolve), context_(context)
{
    if (!preferredSlots_ || preferredSlots_ > slotCount_ || slotCount_ > slots_.size() || !resolve_)
        throw std::runtime_error("Invalid PSP code cache layout");
}

BankCache::Lease::Lease(Lease&& other) noexcept
    : cache_(std::exchange(other.cache_, nullptr)), slot_(other.slot_), entry_(other.entry_),
      profileStart_(other.profileStart_), profileKind_(std::exchange(other.profileKind_, 0))
{
}

BankCache::Lease::~Lease()
{
    if (!cache_) return;
    auto& slot = cache_->slots_[slot_];
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    if (profileKind_)
        RecordHotFunctionTime(profileKind_, sceKernelGetSystemTimeWide() - profileStart_);
#endif
#if defined(MKW_PSP_BOOT_SAMPLER)
    const auto linked = cache_->banks_.Address(slot.bank) + (entry_ - slot.address);
    TraceStartupBankCall("releasing", linked, entry_);
#endif
    --slot.users;
    if (!slot.users && slot_ >= cache_->slotLimit_) cache_->ReleaseSlot(slot_);
#if defined(MKW_PSP_BOOT_SAMPLER)
    if (*StartupTraceTarget(linked)) TraceStartupBankCall("released", linked, entry_);
#endif
}

void BankCache::DeleteBuffer::operator()(uint32_t* buffer) const noexcept
{
#if defined(MKW_PSP_RUNTIME)
    if (partitionBlock >= 0) {
        sceKernelFreePartitionMemory(partitionBlock);
        return;
    }
    std::free(buffer);
#else
    delete[] buffer;
#endif
}

void BankCache::SetSlotLimit(size_t slotLimit) noexcept
{
    if (!slotLimit || slotLimit > slotCount_) return;
    slotLimit_ = slotLimit;
    if (preferredSlots_ > slotLimit_) preferredSlots_ = slotLimit_;
    for (size_t i = slotLimit_; i < slotCount_; ++i) {
        auto& slot = slots_[i];
        if (slot.users || !slot.allocation) continue;
        ReleaseSlot(i);
    }
}

void BankCache::ReleaseSlot(size_t index) noexcept
{
    if (index >= slotCount_) return;
    auto& slot = slots_[index];
    if (slot.users) return;
    if (slot.bank < kMaxBanks && bankSlots_[slot.bank] == index + 1)
        bankSlots_[slot.bank] = 0;
#if defined(MKW_PSP_QA_PERF)
    PspMenuTiming::bankCacheBytes -= static_cast<uint32_t>(slot.allocatedWords * sizeof(uint32_t));
#endif
    slot.bank = SIZE_MAX;
    slot.allocation.reset();
    slot.allocatedWords = 0;
}

void BankCache::LogActiveCodeBanks() const noexcept
{
    size_t active = 0;
    size_t bytes = 0;
    for (const auto& slot : std::span(slots_).first(slotCount_)) {
        if (!slot.users) continue;
        ++active;
        bytes += slot.allocatedWords * sizeof(uint32_t);
    }
    std::fprintf(stderr, "PSP code cache active=%zu slots=%zu limit=%zu pinned=%zu bytes\n",
                 active, slotCount_, slotLimit_, bytes);
    for (size_t i = 0; i < slotCount_; ++i) {
        const auto& slot = slots_[i];
        if (slot.users)
            std::fprintf(stderr, "  slot=%zu bank=%zu bytes=%zu calls=%zu\n",
                         i, slot.bank, slot.allocatedWords * sizeof(uint32_t), slot.users);
    }
}

#if defined(MKW_PSP_QA_BANK_CANARY)
BankCache::ReturnSite BankCache::CaptureReturnSite(uintptr_t address) const noexcept
{
    if (address < 8 || (address & 3)) return {};
    for (size_t index = 0; index < slotCount_; ++index) {
        const auto& slot = slots_[index];
        if (slot.bank == SIZE_MAX || address - 8 < slot.address) continue;
        const auto offset = address - 8 - slot.address;
        if (offset + 16ull > banks_.Size(slot.bank)) continue;
        ReturnSite site{address, index, slot.bank};
        const auto* instructions = reinterpret_cast<const volatile uint32_t*>(address - 8);
        for (size_t word = 0; word < site.words.size(); ++word)
            site.words[word] = instructions[word];
        return site;
    }
    return {};
}

void BankCache::VerifyReturnSite(const ReturnSite& site) const noexcept
{
    if (site.slot == SIZE_MAX) return;
    const auto actual = CaptureReturnSite(site.address);
    if (site.slot == actual.slot && site.bank == actual.bank && site.words == actual.words) return;
    if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
        std::fprintf(log, "bank return canary failed ra=%08lx slot=%zu bank=%zu actual=%zu:%zu\n",
                     static_cast<unsigned long>(site.address), site.slot, site.bank,
                     actual.slot, actual.bank);
        std::fclose(log);
    }
    std::abort();
}
#endif

bool BankCache::ReleaseOldestIdleAllocation() noexcept
{
    Slot* oldest = nullptr;
    for (auto& slot : std::span(slots_).first(slotCount_)) {
        if (!slot.users && slot.bank != SIZE_MAX && slot.allocation &&
            (!oldest || slot.lastUse < oldest->lastUse))
            oldest = &slot;
    }
    if (!oldest) return false;
    if (oldest->bank < kMaxBanks && bankSlots_[oldest->bank] ==
        static_cast<uint8_t>(oldest - slots_.data() + 1))
        bankSlots_[oldest->bank] = 0;
#if defined(MKW_PSP_QA_PERF)
    PspMenuTiming::bankCacheBytes -= static_cast<uint32_t>(oldest->allocatedWords * sizeof(uint32_t));
#endif
    oldest->bank = SIZE_MAX;
    oldest->allocation.reset();
    oldest->allocatedWords = 0;
    return true;
}

size_t BankCache::ReleaseAllIdleAllocations(size_t& releasedBytes) noexcept
{
    size_t released = 0;
    releasedBytes = 0;
    for (const auto& slot : std::span(slots_).first(slotCount_))
        if (!slot.users && slot.allocation) releasedBytes += slot.allocatedWords * sizeof(uint32_t);
    while (ReleaseOldestIdleAllocation()) ++released;
    return released;
}

BankCache::Lease BankCache::Acquire(uint32_t linkedEntry)
{
    const size_t bank = banks_.FindBank(linkedEntry);
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
    if (traceRaceBankAccess) TraceRaceBankAccess(bank, linkedEntry);
#endif

    size_t selected = bankSlots_[bank] ? bankSlots_[bank] - 1u : slotCount_;
    if (selected == slotCount_) {
        size_t preferred = slotCount_;
        size_t overflow = slotCount_;
        for (size_t i = 0; i < slotLimit_; ++i) {
            const auto& slot = slots_[i];
            if (slot.users == 0) {
                auto& candidate = i < preferredSlots_ ? preferred : overflow;
                if (candidate == slotCount_ || slot.lastUse < slots_[candidate].lastUse)
                    candidate = i;
            }
        }
        // Preserve correctness if a call tree pins every slot below the
        // target. Overflow slots are temporary headroom; their idle buffers
        // are released above the limit and never become the steady-state cache.
        if (preferred == slotCount_ && overflow == slotCount_) {
            for (size_t i = slotLimit_; i < slotCount_; ++i) {
                const auto& slot = slots_[i];
                if (!slot.users && (overflow == slotCount_ || slot.lastUse < slots_[overflow].lastUse))
                    overflow = i;
            }
        }
        selected = preferred != slotCount_ ? preferred : overflow;
    }
    if (selected == slotCount_)
        throw std::runtime_error("All PSP code cache slots are active");
    constexpr size_t kMaxReuseSlackWords = 16 * 1024 / sizeof(uint32_t);
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
    // Keep the same cache slots and allocation slack. When a replacement
    // would resize a buffer, prefer a cold idle slot already of the right size.
    if (preferRaceBankBufferReuse && memory_.empty() && selected < preferredSlots_ &&
        slots_[selected].bank != bank && slots_[selected].allocation) {
        const size_t words = banks_.Size(bank) / sizeof(uint32_t);
        const auto compatible = [words](const Slot& slot) {
            return slot.allocatedWords >= words && slot.allocatedWords - words <= kMaxReuseSlackWords;
        };
        if (!compatible(slots_[selected])) {
            size_t reusable = slotCount_;
            for (size_t i = 0; i < preferredSlots_; ++i) {
                const auto& candidate = slots_[i];
                if (!candidate.users && compatible(candidate) &&
                    clock_ - candidate.lastUse >= 128 &&
                    (reusable == slotCount_ || candidate.lastUse < slots_[reusable].lastUse)) {
                    reusable = i;
                }
            }
            if (reusable != slotCount_) selected = reusable;
        }
    }
#endif
    auto& slot = slots_[selected];
    if (slot.bank != bank) {
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
        const bool evictedOther = slot.bank < kMaxBanks;
        unsigned pressureReleases = 0;
        bool reused = false;
#endif
        if (slot.bank < kMaxBanks && bankSlots_[slot.bank] == selected + 1)
            bankSlots_[slot.bank] = 0;
#if defined(MKW_PSP_RUNTIME)
        static unsigned bootLoads = 0;
        const unsigned loadNumber = ++bootLoads;
#if defined(MKW_PSP_BOOT_SAMPLER)
        if (loadNumber == 40) traceStartupCalls = true;
#endif
        const bool recordBootLoad = loadNumber <= 128 ||
            (loadNumber <= 4096 && (loadNumber & (loadNumber - 1)) == 0);
        if (recordBootLoad) {
            if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
                std::fprintf(log, "preparing PSP code bank %zu for %08lx (load %u)\n",
                             bank, static_cast<unsigned long>(linkedEntry), loadNumber);
                std::fclose(log);
            }
        }
#endif
        // Failed reads may partially overwrite a slot. Keep it unpublished.
        slot.bank = SIZE_MAX;
        std::span<uint32_t> destination;
        if (!memory_.empty()) {
            slot.address = base_ + selected * slotWords_ * 4;
            destination = memory_.subspan(selected * slotWords_, slotWords_);
        } else {
            const size_t words = banks_.Size(bank) / 4;
            // Reusing an oversized buffer pins its slack for the lifetime
            // of every call into the newly loaded bank.
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
            reused = slot.allocatedWords >= words && slot.allocatedWords - words <= kMaxReuseSlackWords;
#endif
            if (slot.allocatedWords < words || slot.allocatedWords > words + kMaxReuseSlackWords) {
#if defined(MKW_PSP_QA_PERF)
                PspMenuTiming::bankCacheBytes -= static_cast<uint32_t>(slot.allocatedWords * sizeof(uint32_t));
#endif
                slot.allocation.reset();
                slot.allocation.get_deleter().partitionBlock = -1;
                slot.allocatedWords = 0;
                const auto tryAllocate = [&] {
#if defined(MKW_PSP_RUNTIME)
                    // Avoid invoking the global new handler before checking
                    // whether the kernel pool can hold this bank. malloc may
                    // return an unaligned pointer, so retain worst-case
                    // alignment slack on that path.
                    const size_t payloadBytes = words * sizeof(uint32_t);
                    const size_t paddedBytes = payloadBytes + 63;
                    constexpr int kUserPartition = 2;
                    const auto tryPartition = [&](size_t bytes) {
                        const int block = sceKernelAllocPartitionMemory(kUserPartition, "Wii code",
                            PSP_SMEM_Low, bytes, nullptr);
                        if (block < 0) return false;
                        auto* buffer = static_cast<uint32_t*>(sceKernelGetBlockHeadAddr(block));
                        if (buffer && (reinterpret_cast<uintptr_t>(buffer) & 63u) == 0) {
                            slot.allocation.get_deleter().partitionBlock = block;
                            slot.allocation.reset(buffer);
                            return true;
                        }
                        sceKernelFreePartitionMemory(block);
                        return false;
                    };
                    // Kernel partition blocks are normally 64-byte aligned.
                    // Try the exact code size first: this matters when a bank
                    // fits the largest free block but alignment slack does not.
                    const auto partition = [&] {
                        return sceKernelMaxFreeMemSize() >= payloadBytes &&
                            (tryPartition(payloadBytes) || tryPartition(paddedBytes));
                    };
#if defined(MKW_PSP_QA_PERF)
                    const bool partitionFirst = g_gxFrameCount >= 573 && [] {
                        static const bool enabled = [] {
                            auto* marker = std::fopen("qa-race-bank-partition-first", "rb");
                            if (marker) std::fclose(marker);
                            return marker != nullptr;
                        }();
                        return enabled;
                    }();
                    if (partitionFirst && partition()) return;
#endif
                    slot.allocation.reset(static_cast<uint32_t*>(std::malloc(paddedBytes)));
                    if (!slot.allocation
#if defined(MKW_PSP_QA_PERF)
                        && !partitionFirst
#endif
                    ) partition();
#else
                    slot.allocation.reset(new (std::nothrow) uint32_t[words + 15]);
#endif
                };
                tryAllocate();
                while (!slot.allocation && ReleaseOldestIdleAllocation()) {
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
                    ++pressureReleases;
#endif
                    tryAllocate();
                }
#if defined(MKW_PSP_RUNTIME)
                if (!slot.allocation && PspGx::TrimDecodedTextureCache &&
                    PspGx::TrimDecodedTextureCache()) {
                    std::fputs("[psp banks] reclaimed decoded textures under memory pressure\n", stderr);
                    tryAllocate();
                }
#endif
                if (!slot.allocation) {
#if defined(MKW_PSP_RUNTIME)
                    std::fprintf(stderr, "PSP kernel free bytes: %u total, %u largest block\n",
                                 static_cast<unsigned>(sceKernelTotalFreeMemSize()),
                                 static_cast<unsigned>(sceKernelMaxFreeMemSize()));
#endif
                    size_t activeBytes = 0;
                    size_t activeBanks = 0;
                    for (const auto& active : std::span(slots_).first(slotCount_)) {
                        if (active.users) {
                            ++activeBanks;
                            activeBytes += active.allocatedWords * sizeof(uint32_t);
                        }
                    }
                    std::fprintf(stderr,
                                 "PSP code bank %zu needs %zu bytes while %zu banks pin %zu bytes\n",
                                 bank, words * sizeof(uint32_t), activeBanks, activeBytes);
                    for (const auto& active : std::span(slots_).first(slotCount_)) {
                        if (active.users) {
                            std::fprintf(stderr, "PSP active bank %zu: %zu bytes, %zu calls\n",
                                         active.bank, active.allocatedWords * sizeof(uint32_t),
                                         static_cast<size_t>(active.users));
                        }
                    }
#if defined(MKW_PSP_BOOT_SAMPLER)
                    if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
                        std::fprintf(log,
                                     "bank allocation failed bank=%zu need=%zu pinned_banks=%zu pinned_bytes=%zu free=%d largest=%d\n",
                                     bank, words * sizeof(uint32_t), activeBanks, activeBytes,
                                     sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize());
                        for (const auto& active : std::span(slots_).first(slotCount_)) {
                            if (active.users)
                                std::fprintf(log, "pinned bank=%zu bytes=%zu users=%zu\n", active.bank,
                                             active.allocatedWords * sizeof(uint32_t),
                                             static_cast<size_t>(active.users));
                        }
                        std::fclose(log);
                    }
#endif
                    throw std::runtime_error("PSP heap cannot fit another active code bank");
                }
                slot.allocatedWords = words;
#if defined(MKW_PSP_QA_PERF)
                PspMenuTiming::bankCacheBytes += static_cast<uint32_t>(words * sizeof(uint32_t));
#endif
            }
            const auto raw = reinterpret_cast<uintptr_t>(slot.allocation.get());
            const auto aligned = (raw + 63) & ~uintptr_t(63);
            if (aligned > UINT32_MAX)
                throw std::runtime_error("PSP code cache address is outside 32-bit memory");
            slot.address = static_cast<uint32_t>(aligned);
            destination = {reinterpret_cast<uint32_t*>(aligned), words};
        }
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_BOOT_TRACE)
        const auto loadStart = sceKernelGetSystemTimeWide();
#endif
#if defined(MKW_PSP_RUNTIME) && (defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF))
        ProfileMenuMiss(linkedEntry);
#endif
        {
            PSP_TIME_SCOPE(codeBankLoad);
            banks_.Load(bank, destination, slot.address, gpDelta_, residentBase_, resolve_, context_);
        }
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
        ProfileRaceBankMiss(bank, linkedEntry, banks_.Size(bank), evictedOther, pressureReleases, reused);
#endif
#if defined(MKW_PSP_RUNTIME)
        if (recordBootLoad) {
            if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
                std::fprintf(log, "loaded PSP code bank %zu\n", bank);
                std::fclose(log);
            }
        }
#endif
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_BOOT_TRACE)
        static unsigned loads = 0;
        static unsigned reloads = 0;
        static uint64_t loadMicros = 0;
        static std::array<unsigned, kMaxBanks> bankLoads{};
        ++bankLoads[bank];
        loadMicros += sceKernelGetSystemTimeWide() - loadStart;
        if (loadedBanks_.test(bank)) ++reloads;
        if (++loads % 128 == 0) {
            char message[256];
            size_t used = static_cast<size_t>(std::snprintf(message, sizeof(message),
                "[psp banks] loads=%u reloads=%u load_ms=%llu resident_kib=%zu active_slots=%zu top=",
                loads, reloads, static_cast<unsigned long long>(loadMicros / 1000),
                AllocatedBytes() / 1024, ActiveSlots()));
            std::array<bool, kMaxBanks> reported{};
            for (size_t rank = 0; rank < 8 && used < sizeof(message); ++rank) {
                size_t hottest = kMaxBanks;
                for (size_t i = 0; i < bankLoads.size(); ++i)
                    if (!reported[i] && (hottest == kMaxBanks || bankLoads[i] > bankLoads[hottest]))
                        hottest = i;
                if (hottest == kMaxBanks || bankLoads[hottest] == 0) break;
                reported[hottest] = true;
                used += static_cast<size_t>(std::snprintf(message + used, sizeof(message) - used,
                    "%s%zu:%u", rank ? "," : "", hottest, bankLoads[hottest]));
            }
            if (used < sizeof(message) - 1) message[used++] = '\n';
            message[std::min(used, sizeof(message) - 1)] = '\0';
            std::fputs(message, stderr);
        }
#endif
        slot.bank = bank;
        bankSlots_[bank] = static_cast<uint8_t>(selected + 1u);
        if (!loadedBanks_.test(bank)) {
            loadedBanks_.set(bank);
            std::fprintf(stderr, "PSP loaded code bank %u (%u bytes)\n",
                         static_cast<unsigned>(bank), static_cast<unsigned>(banks_.Size(bank)));
        }
    }
    slot.lastUse = ++clock_;
    ++slot.users;
    const uint32_t entry = slot.address + linkedEntry - banks_.Address(bank);
#if defined(MKW_PSP_BOOT_SAMPLER)
    TraceStartupBankCall("dispatching", linkedEntry, entry);
#endif
    uint64_t profileStart = 0;
    uint8_t profileKind = 0;
#if defined(MKW_PSP_PANE_CALC_ENTRY)
    if (linkedEntry == MKW_PSP_PANE_CALC_ENTRY) profileKind = 1;
#endif
#if defined(MKW_PSP_ROTATION_ENTRY)
    if (linkedEntry == MKW_PSP_ROTATION_ENTRY) profileKind = 2;
#endif
#if defined(MKW_PSP_LAYOUT_CALC_ENTRY)
    if (linkedEntry == MKW_PSP_LAYOUT_CALC_ENTRY) profileKind = 3;
#endif
#if defined(MKW_PSP_LAYOUT_DRAW_ENTRY)
    if (linkedEntry == MKW_PSP_LAYOUT_DRAW_ENTRY) profileKind = 4;
#endif
#if defined(MKW_PSP_PANE_DRAW_ENTRY)
    if (linkedEntry == MKW_PSP_PANE_DRAW_ENTRY) profileKind = 5;
#endif
#if defined(MKW_PSP_SCENE_MAIN_ENTRY)
    if (linkedEntry == MKW_PSP_SCENE_MAIN_ENTRY) profileKind = 6;
#endif
#if defined(MKW_PSP_SCENE_CAPTURE_ENTRY)
    if (linkedEntry == MKW_PSP_SCENE_CAPTURE_ENTRY) profileKind = 7;
#endif
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    if (profileKind) {
        static const bool enabled = [] {
            auto* marker = std::fopen("qa-profile-layout", "rb");
            if (marker) std::fclose(marker);
            return marker != nullptr;
        }();
        if (enabled) profileStart = sceKernelGetSystemTimeWide();
        else profileKind = 0;
    }
#endif
    return Lease(*this, selected, entry, profileStart, profileKind);
}

namespace {
BankCache* activeCache = nullptr;
}

void SetActiveBankCache(BankCache& cache)
{
    activeCache = &cache;
}

extern "C" bool PspReleaseIdleCodeBank() noexcept
{
    return activeCache && activeCache->ReleaseOldestIdleAllocation();
}

extern "C" size_t PspReleaseIdleCodeBanks(size_t* releasedBytes) noexcept
{
    size_t bytes = 0;
    const size_t count = activeCache ? activeCache->ReleaseAllIdleAllocations(bytes) : 0;
    if (releasedBytes) *releasedBytes = bytes;
    return count;
}

extern "C" void PspSetPreferredCodeBankSlots(size_t preferredSlots) noexcept
{
    if (activeCache) activeCache->SetPreferredSlots(preferredSlots);
}

extern "C" void PspSetCodeBankSlotLimit(size_t slotLimit) noexcept
{
    if (activeCache) activeCache->SetSlotLimit(slotLimit);
}

#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
void StartRaceBankProfile() noexcept
{
    if (auto* marker = std::fopen("qa-race-bank-access", "rb")) {
        std::fclose(marker);
        traceRaceBankAccess = true;
    }
    if (auto* marker = std::fopen("qa-race-bank-entry-access", "rb")) {
        std::fclose(marker);
        traceRaceBankAccess = true;
        traceRaceBankEntries = true;
    }
    if (auto* marker = std::fopen("qa-profile-race-banks", "rb")) {
        std::fclose(marker);
        profileRaceBanks = true;
    }
    if (auto* marker = std::fopen("qa-race-bank-reuse", "rb")) {
        std::fclose(marker);
        preferRaceBankBufferReuse = true;
    }
}
#endif

void LogActiveCodeBanks() noexcept
{
    if (activeCache) activeCache->LogActiveCodeBanks();
}

#if defined(MKW_PSP_QA_BANK_CANARY)
BankReturnGuard::BankReturnGuard(void* address) noexcept
    : site_(activeCache ? activeCache->CaptureReturnSite(reinterpret_cast<uintptr_t>(address))
                        : BankCache::ReturnSite{})
{
}

void BankReturnGuard::Verify() const noexcept
{
    if (activeCache) activeCache->VerifyReturnSite(site_);
}
#endif

BankCache::Lease AcquireBankEntry(uint32_t linkedAddress)
{
    if (!activeCache) throw std::runtime_error("PSP code cache is not initialized");
#if defined(MKW_PSP_RUNTIME)
    // A bank frame has no resident exception unwind table.
    try {
        return activeCache->Acquire(linkedAddress);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "PSP bank entry 0x%08lx: %s\n",
                     static_cast<unsigned long>(linkedAddress), error.what());
        std::fflush(stderr);
#if defined(MKW_PSP_BOOT_SAMPLER)
        if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
            const auto* cpu = TryGetCpuContext();
            std::fprintf(log, "bank failure linked=%08lx lr=%08lx sp=%08lx: %s\n",
                         static_cast<unsigned long>(linkedAddress),
                         static_cast<unsigned long>(cpu ? cpu->lr : 0),
                         static_cast<unsigned long>(cpu ? cpu->gpr[1] : 0), error.what());
            std::fclose(log);
        }
#endif
        std::abort();
    }
#else
    return activeCache->Acquire(linkedAddress);
#endif
}
}
