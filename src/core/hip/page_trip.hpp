// Diagnostic ledger: every mapping in the state-memory stack is recorded as
// a VA interval with its owning handle and site, and registered weight
// ranges (Protect) are watched from both sides: a map touching a weight VA,
// or the weight's own handle appearing at another address, are the hard
// violations — that is how a page ends up serving two owners (weights
// reading another buffer's contents). Handle sharing across VAs is by
// design (SharedPage), so sharing alone is never reported. Inert without
// GUFO_PAGE_TRIP.
#ifndef GUFO_CORE_HIP_PAGE_TRIP_HPP
#define GUFO_CORE_HIP_PAGE_TRIP_HPP

#include <hip/hip_runtime.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <vector>

namespace gufo::mem::trip {

inline bool On() {
  static const bool on = std::getenv("GUFO_PAGE_TRIP") != nullptr;
  return on;
}

// The reviewed drain policy is separate from the ledger: witness runs must
// be bookkeeping-only (device syncs elsewhere changed the failure).
inline bool DrainPolicy() {
  return On() && std::getenv("GUFO_PAGE_DRAIN") != nullptr;
}

inline std::mutex& Mutex() {
  static std::mutex m;
  return m;
}

struct Interval {
  std::uintptr_t end;
  std::uintptr_t handle;
  const char* site;
};

inline std::map<std::uintptr_t, Interval>& Vas() {
  static std::map<std::uintptr_t, Interval> vas;
  return vas;
}

inline constexpr std::uintptr_t kSentinel =
    static_cast<std::uintptr_t>(-1);

struct Guard {
  std::uintptr_t begin;
  std::uintptr_t end;
  std::uintptr_t handle;
  const char* name;
};

inline std::vector<Guard>& Guards() {
  static std::vector<Guard> guards;
  return guards;
}

// Registers a range the model reads forever (a weight tensor). Bookkeeping
// only — never a HIP call: hipMemRetainAllocationHandle on a non-VMM
// allocation faults (it cost one segfaulted backend), so the owner is a
// sentinel and ANY map into the range is reported for interpretation.
inline void Protect(void* address, std::size_t bytes, const char* name) {
  if (!On() || address == nullptr || bytes == 0)
    return;
  const std::lock_guard lock(Mutex());
  const auto begin = reinterpret_cast<std::uintptr_t>(address);
  Guards().push_back({begin, begin + bytes, kSentinel, name});
  Vas()[begin] = {begin + bytes, kSentinel, name};
  std::fprintf(stderr,
               "[gufo-page] PROTECT name=%s addr=%p bytes=%zu\n", name,
               address, bytes);
  std::fflush(stderr);
}

inline void CheckLocked(std::uintptr_t begin, std::uintptr_t end,
                        std::uintptr_t handle, const char* site) {
  for (const auto& g : Guards()) {
    const bool overlaps = begin < g.end && end > g.begin;
    if (overlaps) {
      std::fprintf(stderr,
                   "[gufo-page] TRIP HOME name=%s range=%llx..%llx touched by "
                   "site=%s handle=%llx addr=%llx\n",
                   g.name, static_cast<unsigned long long>(g.begin),
                   static_cast<unsigned long long>(g.end), site,
                   static_cast<unsigned long long>(handle),
                   static_cast<unsigned long long>(begin));
    }
    if (!overlaps && g.handle != kSentinel && g.handle == handle) {
      std::fprintf(stderr,
                   "[gufo-page] TRIP BORROW name=%s handle=%llx mapped at "
                   "site=%s addr=%llx while the weight home is live\n",
                   g.name, static_cast<unsigned long long>(handle), site,
                   static_cast<unsigned long long>(begin));
    }
  }
  // The guard's own handle is a sentinel (bookkeeping-only Protect), so
  // borrow cannot match on g.handle. The ledger itself knows the weight's
  // handle from its mapping: if THIS handle already sits under a guarded
  // VA, one physical page now serves a weight and a new owner.
  for (const auto& [vb, iv] : Vas()) {
    if (iv.handle == kSentinel || iv.handle != handle)
      continue;
    if (vb == begin)
      continue;
    for (const auto& g : Guards()) {
      if (vb < g.end && iv.end > g.begin) {
        std::fprintf(stderr,
                     "[gufo-page] TRIP SHARED-HANDLE name=%s handle=%llx "
                     "weight-home=%llx..%llx now also mapped by site=%s at "
                     "%llx..%llx\n",
                     g.name, static_cast<unsigned long long>(handle),
                     static_cast<unsigned long long>(vb),
                     static_cast<unsigned long long>(iv.end), site,
                     static_cast<unsigned long long>(begin),
                     static_cast<unsigned long long>(end));
      }
    }
  }
  std::fflush(stderr);
}

// A host-issued store (memcpy/memset) whose destination crosses a guarded
// weight range is the writer named red-handed: no mapping change, just a
// base that points at the wrong home. Pure bookkeeping.
inline void Store(const void* address, std::size_t bytes, const char* site) {
  if (!On() || address == nullptr || bytes == 0)
    return;
  const std::lock_guard lock(Mutex());
  const auto begin = reinterpret_cast<std::uintptr_t>(address);
  for (const auto& g : Guards()) {
    if (begin < g.end && begin + bytes > g.begin) {
      std::fprintf(stderr,
                   "[gufo-page] TRIP HOME-STORE name=%s range=%llx..%llx "
                   "site=%s dest=%llx+%zu\n",
                   g.name, static_cast<unsigned long long>(g.begin),
                   static_cast<unsigned long long>(g.end), site,
                   static_cast<unsigned long long>(begin), bytes);
      std::fflush(stderr);
    }
  }
}

inline void Map(hipMemGenericAllocationHandle_t handle, void* address,
                std::size_t bytes, const char* site) {
  if (!On())
    return;
  const std::lock_guard lock(Mutex());
  const auto begin = reinterpret_cast<std::uintptr_t>(address);
  // Overwrite witness: a new mapping that swallows a still-recorded VA
  // interval overlapping a guarded weight range remapped pages under the
  // weights without the ledger ever seeing an unmap (CheckLocked's handle
  // scan cannot see it: the swallowed record is being erased right now,
  // and gamma's own map predates the ledger or shares no handle).
  for (const auto& [vb, iv] : Vas()) {
    if (iv.handle == kSentinel || vb >= begin + bytes || iv.end <= begin)
      continue;
    for (const auto& g : Guards()) {
      if (vb < g.end && iv.end > g.begin) {
        std::fprintf(stderr,
                     "[gufo-page] TRIP MAP-OVERWRITE name=%s swallowed "
                     "record=%llx..%llx(handle=%llx,site=%s) by new site=%s "
                     "map=%llx..%llx(handle=%llx)\n",
                     g.name, static_cast<unsigned long long>(vb),
                     static_cast<unsigned long long>(iv.end),
                     static_cast<unsigned long long>(iv.handle), iv.site, site,
                     static_cast<unsigned long long>(begin),
                     static_cast<unsigned long long>(begin + bytes),
                     static_cast<unsigned long long>(
                         reinterpret_cast<std::uintptr_t>(handle)));
      }
    }
  }
  CheckLocked(begin, begin + bytes,
              reinterpret_cast<std::uintptr_t>(handle), site);
  // A mapping replaces whatever interval covered this VA before: an overlap
  // that outlives the unmap would be driver-level, reported elsewhere.
  for (auto it = Vas().lower_bound(begin);
       it != Vas().end() && it->first < begin + bytes;) {
    if (it->second.end <= begin + bytes)
      it = Vas().erase(it);
    else
      ++it;
  }
  Vas()[begin] = {
      begin + bytes, reinterpret_cast<std::uintptr_t>(handle), site};
}

inline void Unmap(void* address, std::size_t bytes, const char* site) {
  if (!On())
    return;
  const std::lock_guard lock(Mutex());
  const auto begin = reinterpret_cast<std::uintptr_t>(address);
  const auto end = begin + bytes;
  for (const auto& g : Guards()) {
    if (begin < g.end && end > g.begin && g.handle != 0) {
      std::fprintf(stderr,
                   "[gufo-page] EVENT unmap site=%s addr=%llx..%llx touches "
                   "live name=%s\n",
                   site, static_cast<unsigned long long>(begin),
                   static_cast<unsigned long long>(end), g.name);
      std::fflush(stderr);
    }
  }
  for (auto it = Vas().lower_bound(begin);
       it != Vas().end() && it->first < end;) {
    if (it->second.end <= end)
      it = Vas().erase(it);
    else
      ++it;
  }
}

// A guard's handle being released while the weight home is live means the
// physical page was handed to the pool's lifecycle: the slow fuse for the
// same corruption the map-time checks catch at re-mapping.
inline void Release(hipMemGenericAllocationHandle_t handle) {
  if (!On())
    return;
  const std::lock_guard lock(Mutex());
  for (auto& g : Guards()) {
    if (g.handle == reinterpret_cast<std::uintptr_t>(handle)) {
      std::fprintf(stderr,
                   "[gufo-page] TRIP GUARD-HANDLE-RELEASED name=%s handle="
                   "%llx\n",
                   g.name, reinterpret_cast<unsigned long long>(handle));
      std::fflush(stderr);
    }
  }
}

}  // namespace gufo::mem::trip

#endif  // GUFO_CORE_HIP_PAGE_TRIP_HPP
