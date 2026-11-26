// Optional layout policy a loadable module can install for the Hyper-Connection
// inject rows. The host keeps its current behavior unless a module exports
// `gufo_qwen38fn_window_ops_v1`; every producer of `inject_parts_` then asks
// the policy which row layout to use, so capture and verify passes — and every
// window between them — agree on one layout by construction. The contract
// mirrors the Loom reference for this model (gdn_window.loom): the private
// writer, the immutable anchor, and the small recurrence share one layout so
// spans and speculative replay can switch bodies freely.
#ifndef GUFO_MODELS_QWEN38_FLASH_NEXT_HC_WINDOW_OPS_HPP_
#define GUFO_MODELS_QWEN38_FLASH_NEXT_HC_WINDOW_OPS_HPP_

#include <cstdint>

namespace gufo::models::qwen38_flash_next {

inline constexpr const char kHcWindowOpsSymbol[] =
    "gufo_qwen38fn_window_ops_v1";

struct HcWindowOpsV1 {
  // Set to sizeof(HcWindowOpsV1); the host ignores a module whose size
  // disagrees (fail-closed) so an old or future struct never half-binds.
  std::uint32_t abi_size;
  // The model id this policy claims, e.g. "qwen38_flash_next". The host binds
  // it only to a matching executor.
  const char* model_id;
  // Returns the number of inject partial rows per (token, hc lane) for a pass.
  //   n_tokens       rows this pass runs.
  //   hidden_size    model hidden size.
  //   fused_inject   whether the pass fuses the inject partials at all.
  //   default_parts  what the host would have chosen (already pass-aware).
  // Return 0 to fall back to default_parts for that pass.
  std::uint32_t (*choose_parts)(std::uint32_t n_tokens,
                                std::uint32_t hidden_size, int fused_inject,
                                std::uint32_t default_parts);
};

// Process-wide installation. The C++ entry is the seam for loadable modules:
// global-namespace `gufo::` symbols are exactly what the host exports for
// modules, and a module's registrations run after the executable's dynamic
// symbols are resolvable.
void RegisterHcWindowOps(const HcWindowOpsV1* ops);
// The installed policy for `model_id`, or nullptr (host default behavior).
const HcWindowOpsV1* GetHcWindowOps(const char* model_id);

}  // namespace gufo::models::qwen38_flash_next

#endif  // GUFO_MODELS_QWEN38_FLASH_NEXT_HC_WINDOW_OPS_HPP_
