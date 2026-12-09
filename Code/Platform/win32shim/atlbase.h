/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** The sliver of ATL the Westwood Online code uses: CComPtr/CComQIPtr and
** AtlAdvise/AtlUnadvise. Connection points never exist here (no COM servers).
*/
#pragma once
#include "rebel_com.h"

#ifndef ATLAPI
#define ATLAPI inline HRESULT
#endif
#ifndef ATLASSERT
#define ATLASSERT(x) ((void)0)
#endif

namespace ATL {

template <class T> class CComPtr {
public:
  CComPtr() : p(nullptr) {}
  CComPtr(T *lp) : p(lp) {
    if (p) p->AddRef();
  }
  CComPtr(const CComPtr &other) : p(other.p) {
    if (p) p->AddRef();
  }
  ~CComPtr() {
    if (p) p->Release();
  }
  T *operator=(T *lp) {
    if (lp) lp->AddRef();
    if (p) p->Release();
    p = lp;
    return p;
  }
  T *operator=(const CComPtr &other) { return *this = other.p; }
  operator T *() const { return p; }
  T &operator*() const { return *p; }
  T **operator&() { return &p; }
  T *operator->() const { return p; }
  bool operator!() const { return p == nullptr; }
  bool operator==(T *other) const { return p == other; }
  bool operator!=(T *other) const { return p != other; }
  void Release() {
    T *tmp = p;
    if (tmp) {
      p = nullptr;
      tmp->Release();
    }
  }
  void Attach(T *other) {
    if (p) p->Release();
    p = other;
  }
  T *Detach() {
    T *tmp = p;
    p = nullptr;
    return tmp;
  }
  HRESULT CopyTo(T **out) {
    if (!out) return E_POINTER;
    *out = p;
    if (p) p->AddRef();
    return S_OK;
  }
  HRESULT Advise(IUnknown *, const IID &, LPDWORD cookie) {
    if (cookie) *cookie = 0;
    return CONNECT_E_NOCONNECTION;
  }
  HRESULT Advise(IUnknown *sink, const IID &iid, unsigned long *cookie) {
    DWORD tmp = 0;
    HRESULT hr = Advise(sink, iid, &tmp);
    if (cookie) *cookie = tmp;
    return hr;
  }
  template <class Q> HRESULT QueryInterface(Q **out) const { return p ? p->QueryInterface(__uuidof(Q), (void **)out) : E_POINTER; }

  T *p;
};

template <class T> class CComQIPtr : public CComPtr<T> {
public:
  CComQIPtr() {}
  CComQIPtr(T *lp) : CComPtr<T>(lp) {}
};

inline HRESULT AtlAdvise(IUnknown *, IUnknown *, const IID &, LPDWORD cookie) {
  if (cookie) *cookie = 0;
  return CONNECT_E_NOCONNECTION;
}
inline HRESULT AtlAdvise(IUnknown *cp, IUnknown *sink, const IID &iid, unsigned long *cookie) {
  DWORD tmp = 0;
  HRESULT hr = AtlAdvise(cp, sink, iid, &tmp);
  if (cookie) *cookie = tmp;
  return hr;
}
inline HRESULT AtlUnadvise(IUnknown *, const IID &, DWORD) { return CONNECT_E_NOCONNECTION; }

} // namespace ATL

using namespace ATL;
