/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** A few scripts pass a pointer through the int "param" of a custom event, which only works
** when pointers are 32 bits. These helpers turn the pointer into a small integer handle and
** back. On 32-bit targets they are the plain casts the original code used.
*/
#pragma once

#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

#if UINTPTR_MAX == 0xFFFFFFFFu

inline int Script_Pointer_To_Param(const void *ptr) { return (int)(uintptr_t)ptr; }
template <class T> inline T *Script_Param_To_Pointer(int param) { return (T *)(uintptr_t)param; }

#else

namespace ScriptParamDetail {
struct Table {
  std::mutex lock;
  std::vector<const void *> by_handle{nullptr}; // handle 0 is NULL
  std::unordered_map<const void *, int> by_pointer;
};
inline Table &Get() {
  static Table table;
  return table;
}
} // namespace ScriptParamDetail

inline int Script_Pointer_To_Param(const void *ptr) {
  if (ptr == nullptr) return 0;
  ScriptParamDetail::Table &t = ScriptParamDetail::Get();
  std::lock_guard<std::mutex> guard(t.lock);
  auto it = t.by_pointer.find(ptr);
  if (it != t.by_pointer.end()) return it->second;
  int handle = (int)t.by_handle.size();
  t.by_handle.push_back(ptr);
  t.by_pointer.emplace(ptr, handle);
  return handle;
}

template <class T> inline T *Script_Param_To_Pointer(int param) {
  ScriptParamDetail::Table &t = ScriptParamDetail::Get();
  std::lock_guard<std::mutex> guard(t.lock);
  if (param <= 0 || param >= (int)t.by_handle.size()) return nullptr;
  return (T *)t.by_handle[param];
}

#endif
