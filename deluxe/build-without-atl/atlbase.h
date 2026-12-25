// RB2Dev: ATL is not installed; a small CComPtr with ATL's semantics for the renderer library's shader tools.
#pragma once
#include <windows.h>
#include <objbase.h>
#include <unknwn.h>

template <class T>
class CComPtr {
 public:
  T* p = nullptr;
  CComPtr() = default;
  CComPtr(decltype(nullptr)) {}
  CComPtr(T* other) : p(other) { if (p) p->AddRef(); }
  CComPtr(const CComPtr& other) : CComPtr(other.p) {}
  CComPtr(CComPtr&& other) noexcept : p(other.p) { other.p = nullptr; }
  ~CComPtr() { Release(); }
  T* operator=(T* other) {
    if (p != other) { CComPtr copy(other); Swap(copy); }
    return p;
  }
  T* operator=(const CComPtr& other) { return *this = other.p; }
  T* operator=(CComPtr&& other) noexcept {
    if (this != reinterpret_cast<CComPtr*>(&reinterpret_cast<char&>(other))) { Release(); p = other.p; other.p = nullptr; }
    return p;
  }
  void Swap(CComPtr& other) { T* t = p; p = other.p; other.p = t; }
  void Release() { T* t = p; p = nullptr; if (t) t->Release(); }
  void Attach(T* other) { if (p) p->Release(); p = other; }
  T* Detach() { T* t = p; p = nullptr; return t; }
  T** operator&() { return &p; }
  T* operator->() const { return p; }
  T& operator*() const { return *p; }
  operator T*() const { return p; }
  bool operator!() const { return p == nullptr; }
  HRESULT CopyTo(T** out) const { if (!out) return E_POINTER; *out = p; if (p) p->AddRef(); return S_OK; }
  template <class Q> HRESULT QueryInterface(Q** out) const { return p->QueryInterface(__uuidof(Q), reinterpret_cast<void**>(out)); }
  HRESULT CoCreateInstance(REFCLSID c, IUnknown* o = nullptr, DWORD x = CLSCTX_ALL) {
    return ::CoCreateInstance(c, o, x, __uuidof(T), reinterpret_cast<void**>(&p));
  }
};
