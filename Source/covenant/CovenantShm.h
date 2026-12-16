// COVENANT link: the shared-memory transport (ADR-001 section 1).
//
// ALPHA 0.17 kept its covenant::Bus in a static inside its own plugin binary. A separate OMEGA binary can never
// see that static, even in the same host process, so the two plugins need one named memory block. This header is
// that block, shared verbatim by ALPHA and OMEGA. The covenant::Bus layout, magic and kVersion (1) are unchanged:
// this is the same v1 protocol on a transport both binaries can reach, not a second protocol.
//
// Block = covenant::Bus followed by one appended field: OMEGA's heartbeat. ALPHA 0.17 only knew "omegaOwner != 0";
// with the heartbeat, a crashed OMEGA (owner never cleared) is seen as gone after kOmegaStaleMs, and a new OMEGA can
// take over. Appending keeps every v1 offset identical.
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
};
static_assert(sizeof(SharedBlock) > sizeof(Bus), "heartbeat is appended after the v1 bus");

enum class LinkStatus : int { Off = 0, Ok = 1, Unavailable = 2, Incompatible = 3 };

// Segment name: per user, per group, carries the protocol generation. <= 31 chars (macOS PSHMNAMLEN).
inline void segmentName(int group, char* out, size_t cap) noexcept {
    if (group < 1) group = 1;
    if (group > kMaxGroups) group = kMaxGroups;
#if defined(_WIN32)
    std::snprintf(out, cap, "Local\\316cov%u.g%d", (unsigned) kVersion, group);
#else
    std::snprintf(out, cap, "/316cov%u.u%u.g%d", (unsigned) kVersion, (unsigned) ::getuid(), group);
#endif
}

class SharedBusMapping {
public:
    SharedBusMapping() = default;
    SharedBusMapping(const SharedBusMapping&) = delete;
    SharedBusMapping& operator=(const SharedBusMapping&) = delete;
    ~SharedBusMapping() { close(); }

    // Message thread. Maps (creating if needed) the segment for this group and validates it.
    LinkStatus open(int group) noexcept {
        close();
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
            if (::ftruncate(fd, (off_t) want) != 0) { ::close(fd); return st = LinkStatus::Unavailable; }   // new pages are zero = valid empty bus
            if (::fstat(fd, &sb) != 0) { ::close(fd); return st = LinkStatus::Unavailable; }
        }
        if ((size_t) sb.st_size != want) { ::close(fd); return st = LinkStatus::Incompatible; }   // never resize someone else's segment
        void* p = ::mmap(nullptr, want, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (p == MAP_FAILED) return st = LinkStatus::Unavailable;
        mem = p;
#endif
        blk = static_cast<SharedBlock*>(mem);
        init(blk->bus);
        if (!compatible(blk->bus)) { close(); return st = LinkStatus::Incompatible; }
        grp = group;
        return st = LinkStatus::Ok;
    }

    void close() noexcept {
#if defined(_WIN32)
        if (mem != nullptr) UnmapViewOfFile(mem);
        if (handle != nullptr) CloseHandle(handle);
        handle = nullptr;
#else
        if (mem != nullptr) ::munmap(mem, sizeof(SharedBlock));
#endif
        mem = nullptr; blk = nullptr; st = LinkStatus::Off; grp = 0;
    }

    SharedBlock* block() const noexcept { return blk; }
    LinkStatus status() const noexcept { return st; }
    int group() const noexcept { return grp; }

private:
    void* mem = nullptr;
    SharedBlock* blk = nullptr;
    LinkStatus st = LinkStatus::Off;
    int grp = 0;
#if defined(_WIN32)
    HANDLE handle = nullptr;
#endif
};

} // namespace covenant
