// COVENANT link: the shared-memory transport (ADR-001 section 1).
//
// ALPHA 0.17 kept its covenant::Bus in a static inside its own plugin binary. A separate OMEGA binary can never
// see that static, even in the same host process, so the two plugins need one named memory block. This header is
// that block, shared verbatim by ALPHA and OMEGA. The covenant::Bus layout, magic and kVersion (1) are unchanged:
// this is the same v1 protocol on a transport both binaries can reach, not a second protocol.
//
// Block = covenant::Bus followed by appended fields: OMEGA's heartbeat (ALPHA 0.17 only knew "omegaOwner != 0"; with
// the heartbeat a crashed OMEGA is seen as gone after kOmegaStaleMs and a new OMEGA can take over) and the block's
// open/close bookkeeping. Appending keeps every v1 offset identical.
//
// SESSION SCOPE: one block per host PROCESS (the segment name carries the process id). A DAW session is one process,
// so ALPHA and OMEGA in the same session always meet, and two sessions on one machine (two DAWs, a DAW and a separate
// bounce/render process) can never see each other's tracks or leader. Within one process, link groups 1..8 split
// further. Limit: a host that runs ALPHA and OMEGA in different sandbox processes does not link (link off, safe).
// The last user of a block unlinks its name, so nothing is left behind after a normal close.
//
// THREADING: open()/close() on the message thread only (system calls). The mapped memory itself follows
// CovenantBus.h's real-time contract. Nothing here is ever called from an audio thread.
//
// FAILURE MODES (all leave the plugin working normally, link off):
//   Unavailable  - shm refused (e.g. a sandboxed host), or mapping failed
//   Incompatible - the segment exists with a different size, magic or version (another protocol generation)
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include "CovenantBus.h"

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#else
  #include <fcntl.h>
  #include <sys/mman.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace covenant {

constexpr uint64_t kOmegaStaleMs = 3000;   // OMEGA heartbeat older than this = OMEGA gone
constexpr int kMaxGroups = 8;              // link groups 1..8 (ADR: per user + group)

struct SharedBlock {
    Bus bus;
    alignas(64) std::atomic<uint64_t> omegaHeartbeat{0};   // steady-clock ms, written by the leading OMEGA
    std::atomic<uint32_t> openLock{0};   // guards refs/closing (open/close only, never audio)
    std::atomic<uint32_t> refs{0};       // live mappings in this process
    std::atomic<uint32_t> closing{0};    // name already unlinked: whoever still opens it must start a new one
};
static_assert(sizeof(SharedBlock) > sizeof(Bus), "heartbeat is appended after the v1 bus");

enum class LinkStatus : int { Off = 0, Ok = 1, Unavailable = 2, Incompatible = 3 };

inline uint32_t processId() noexcept {
#if defined(_WIN32)
    return (uint32_t) GetCurrentProcessId();
#else
    return (uint32_t) ::getpid();
#endif
}

// Segment name: per host process, per group, carries the protocol generation. <= 31 chars (macOS PSHMNAMLEN).
inline void segmentName(int group, char* out, size_t cap, uint32_t pid = processId()) noexcept {
    if (group < 1) group = 1;
    if (group > kMaxGroups) group = kMaxGroups;
#if defined(_WIN32)
    std::snprintf(out, cap, "Local\\316cov%u.p%u.g%d", (unsigned) kVersion, (unsigned) pid, group);
#else
    std::snprintf(out, cap, "/316cov%u.p%u.g%d", (unsigned) kVersion, (unsigned) pid, group);
#endif
}

// open/close bookkeeping lock. Only message/worker threads take it, for a few instructions. A block left behind by a
// crashed process whose id was later reused could hold it forever, so after ~200 ms it is taken anyway.
inline void lockBlock(SharedBlock& b) noexcept {
    for (int i = 0; b.openLock.exchange(1, std::memory_order_acquire) != 0; ++i) {
        if (i > 200000) { b.openLock.store(1, std::memory_order_relaxed); return; }
        std::atomic_thread_fence(std::memory_order_seq_cst);
#if defined(_WIN32)
        if ((i & 1023) == 1023) Sleep(0);
#else
        if ((i & 1023) == 1023) ::usleep(1000);
#endif
    }
}
inline void unlockBlock(SharedBlock& b) noexcept { b.openLock.store(0, std::memory_order_release); }

class SharedBusMapping {
public:
    SharedBusMapping() = default;
    SharedBusMapping(const SharedBusMapping&) = delete;
    SharedBusMapping& operator=(const SharedBusMapping&) = delete;
    ~SharedBusMapping() { close(); }

    // Message thread. Maps (creating if needed) the segment for this group and validates it.
    LinkStatus open(int group) noexcept {
        close();
        for (int attempt = 0; attempt < 4; ++attempt) {
            const LinkStatus r = openOnce(group);
            if (r != LinkStatus::Ok || blk == nullptr) return r;
            lockBlock(*blk);
            const bool dying = blk->closing.load(std::memory_order_acquire) != 0;
            if (!dying) blk->refs.fetch_add(1, std::memory_order_acq_rel);
            unlockBlock(*blk);
            if (!dying) return st;
            unmap();                                   // raced with the last close: its name is gone, open a fresh one
        }
        return st = LinkStatus::Unavailable;
    }

    void close() noexcept {
        if (blk != nullptr && st == LinkStatus::Ok) {
            lockBlock(*blk);
            if (blk->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                blk->closing.store(1, std::memory_order_release);
#if !defined(_WIN32)
                char name[64]; segmentName(grp, name, sizeof name);
                ::shm_unlink(name);                    // Windows frees the mapping with its last handle
#endif
            }
            unlockBlock(*blk);
        }
        unmap();
    }

    SharedBlock* block() const noexcept { return blk; }
    LinkStatus status() const noexcept { return st; }
    int group() const noexcept { return grp; }

private:
    LinkStatus openOnce(int group) noexcept {
        char name[64];
        segmentName(group, name, sizeof name);
        const size_t want = sizeof(SharedBlock);
#if defined(_WIN32)
        HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD) want, name);
        if (h == nullptr) return st = LinkStatus::Unavailable;
        void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, want);
        if (p == nullptr) { CloseHandle(h); return st = LinkStatus::Unavailable; }
        MEMORY_BASIC_INFORMATION mi{};
        if (VirtualQuery(p, &mi, sizeof mi) == 0 || mi.RegionSize < want) { UnmapViewOfFile(p); CloseHandle(h); return st = LinkStatus::Incompatible; }
        handle = h; mem = p;
#else
        const int fd = ::shm_open(name, O_RDWR | O_CREAT, 0600);
        if (fd < 0) return st = LinkStatus::Unavailable;
        struct stat sb {};
        if (::fstat(fd, &sb) != 0) { ::close(fd); return st = LinkStatus::Unavailable; }
        if (sb.st_size == 0) {
            // new pages are zero = valid empty bus. Two threads can both see size 0; macOS lets an shm object be
            // sized only once, so the loser's ftruncate fails: re-read the size and go on if the winner sized it.
            const bool sized = ::ftruncate(fd, (off_t) want) == 0;
            if (::fstat(fd, &sb) != 0 || (!sized && sb.st_size == 0)) { ::close(fd); return st = LinkStatus::Unavailable; }
        }
        bool sizeMatches = sb.st_size >= 0 && (size_t) sb.st_size == want;
#if defined(__APPLE__)
        // Darwin rounds the allocated length returned by fstat to host pages.
        // Accept precisely that allocation, not an arbitrary longer mapping.
        const long hostPage = ::sysconf(_SC_PAGESIZE);
        if (!sizeMatches && sb.st_size >= 0 && hostPage > 0) {
            const auto page = static_cast<size_t>(hostPage);
            const auto padded = ((want + page - 1) / page) * page;
            sizeMatches = (size_t) sb.st_size == padded;
        }
#endif
        if (!sizeMatches) { ::close(fd); return st = LinkStatus::Incompatible; }   // never resize someone else's segment
        void* p = ::mmap(nullptr, want, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (p == MAP_FAILED) return st = LinkStatus::Unavailable;
        mem = p;
#endif
        blk = static_cast<SharedBlock*>(mem);
        init(blk->bus);
        if (!compatible(blk->bus)) { unmap(); return st = LinkStatus::Incompatible; }
        grp = group;
        return st = LinkStatus::Ok;
    }

    void unmap() noexcept {
#if defined(_WIN32)
        if (mem != nullptr) UnmapViewOfFile(mem);
        if (handle != nullptr) CloseHandle(handle);
        handle = nullptr;
#else
        if (mem != nullptr) ::munmap(mem, sizeof(SharedBlock));
#endif
        mem = nullptr; blk = nullptr; st = LinkStatus::Off; grp = 0;
    }

    void* mem = nullptr;
    SharedBlock* blk = nullptr;
    LinkStatus st = LinkStatus::Off;
    int grp = 0;
#if defined(_WIN32)
    HANDLE handle = nullptr;
#endif
};

} // namespace covenant
