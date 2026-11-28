// Diagnostic ledger: tracks which VA each allocation handle is mapped at,
// across every mapping site in the state-memory stack. A handle re-appearing
// under a second VA is a page with two homes — the corruption signature
// (weights reading another buffer's contents). Inert without GUFO_PAGE_TRIP.
#ifndef GUFO_CORE_HIP_PAGE_TRIP_HPP
#define GUFO_CORE_HIP_PAGE_TRIP_HPP

#include <hip/hip_runtime.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

namespace gufo::mem::trip {

inline bool On() {
  static const bool on = std::getenv("GUFO_PAGE_TRIP") != nullptr;
  return on;
}

inline std::mutex& Mutex() {
  static std::mutex m;
  return m;
}

inline std::map<std::uintptr_t, void*>& Homes() {
  static std::map<std::uintptr_t, void*> homes;
  return homes;
}

inline void Track(hipMemGenericAllocationHandle_t handle, void* address,
                  const char* site) {
  if (!On())
    return;
  const std::lock_guard lock(Mutex());
  auto*& home = Homes()[reinterpret_cast<std::uintptr_t>(handle)];
  if (home == nullptr) {
    home = address;
    return;
  }
  if (home != address) {
    std::fprintf(stderr,
                 "[gufo-page] TRIP handle=%p re-mapped site=%s old=%p "
                 "new=%p\n",
                 (void*)handle, site, home, address);
    std::fflush(stderr);
    home = address;
  }
}

inline void Release(hipMemGenericAllocationHandle_t handle) {
  if (!On())
    return;
  const std::lock_guard lock(Mutex());
  Homes().erase(reinterpret_cast<std::uintptr_t>(handle));
}

}  // namespace gufo::mem::trip

#endif  // GUFO_CORE_HIP_PAGE_TRIP_HPP
