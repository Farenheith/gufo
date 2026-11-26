#include "src/models/qwen38_flash_next/hc_window_ops.hpp"

#include <mutex>
#include <string_view>
#include <vector>

namespace gufo::models::qwen38_flash_next {
namespace {
std::mutex g_ops_mutex;
std::vector<const HcWindowOpsV1*> g_ops;
}  // namespace

void RegisterHcWindowOps(const HcWindowOpsV1* ops) {
  if (ops == nullptr || ops->abi_size != sizeof(HcWindowOpsV1) ||
      ops->model_id == nullptr || ops->choose_parts == nullptr) {
    return;  // Fail closed: a half-bound policy never installs.
  }
  const std::lock_guard<std::mutex> lock(g_ops_mutex);
  g_ops.push_back(ops);
}

const HcWindowOpsV1* GetHcWindowOps(const char* model_id) {
  if (model_id == nullptr)
    return nullptr;
  const std::string_view wanted = model_id;
  const std::lock_guard<std::mutex> lock(g_ops_mutex);
  for (const auto* ops : g_ops) {
    if (wanted == ops->model_id)
      return ops;
  }
  return nullptr;
}

}  // namespace gufo::models::qwen38_flash_next
