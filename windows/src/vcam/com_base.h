// Minimal COM helpers (no WRL/WIL/C++WinRT so it builds with MinGW and MSVC).
#pragma once
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>

extern volatile LONG g_objectCount;

template <class T>
class ComPtr
{
public:
    ComPtr() : p(nullptr) {}
    ComPtr(T* x) : p(x) { if (p) p->AddRef(); }
    ComPtr(const ComPtr& o) : p(o.p) { if (p) p->AddRef(); }
    ~ComPtr() { Reset(); }
    ComPtr& operator=(const ComPtr& o) { if (o.p) o.p->AddRef(); Reset(); p = o.p; return *this; }
    ComPtr& operator=(T* x) { if (x) x->AddRef(); Reset(); p = x; return *this; }
    void Reset() { if (p) { T* t = p; p = nullptr; t->Release(); } }
    T** operator&() { Reset(); return &p; }
    T* operator->() const { return p; }
    T* Get() const { return p; }
    explicit operator bool() const { return p != nullptr; }
    T* Detach() { T* t = p; p = nullptr; return t; }
    void Attach(T* x) { Reset(); p = x; }
private:
    T* p;
};

// Forwards every IMFAttributes method of Base to an inner MF attribute store.
// Base must derive from IMFAttributes (e.g. IMFAttributes or IMFActivate).
template <class Base>
class AttributesImpl : public Base
{
protected:
    ComPtr<IMFAttributes> m_attr;
    HRESULT InitAttributes(UINT32 n = 8) { return MFCreateAttributes(&m_attr, n); }

#define SW_FWD(expr) return m_attr ? m_attr->expr : MF_E_SHUTDOWN
public:
    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { SW_FWD(GetItem(k, v)); }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { SW_FWD(GetItemType(k, t)); }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { SW_FWD(CompareItem(k, v, r)); }
    STDMETHODIMP Compare(IMFAttributes* t, MF_ATTRIBUTES_MATCH_TYPE m, BOOL* r) override { SW_FWD(Compare(t, m, r)); }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { SW_FWD(GetUINT32(k, v)); }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { SW_FWD(GetUINT64(k, v)); }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { SW_FWD(GetDouble(k, v)); }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { SW_FWD(GetGUID(k, v)); }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* v) override { SW_FWD(GetStringLength(k, v)); }
    STDMETHODIMP GetString(REFGUID k, LPWSTR v, UINT32 c, UINT32* l) override { SW_FWD(GetString(k, v, c, l)); }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* v, UINT32* l) override { SW_FWD(GetAllocatedString(k, v, l)); }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* s) override { SW_FWD(GetBlobSize(k, s)); }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* b, UINT32 c, UINT32* s) override { SW_FWD(GetBlob(k, b, c, s)); }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** b, UINT32* s) override { SW_FWD(GetAllocatedBlob(k, b, s)); }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID r, LPVOID* p) override { SW_FWD(GetUnknown(k, r, p)); }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { SW_FWD(SetItem(k, v)); }
    STDMETHODIMP DeleteItem(REFGUID k) override { SW_FWD(DeleteItem(k)); }
    STDMETHODIMP DeleteAllItems() override { SW_FWD(DeleteAllItems()); }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { SW_FWD(SetUINT32(k, v)); }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { SW_FWD(SetUINT64(k, v)); }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { SW_FWD(SetDouble(k, v)); }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { SW_FWD(SetGUID(k, v)); }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { SW_FWD(SetString(k, v)); }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* b, UINT32 s) override { SW_FWD(SetBlob(k, b, s)); }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* u) override { SW_FWD(SetUnknown(k, u)); }
    STDMETHODIMP LockStore() override { SW_FWD(LockStore()); }
    STDMETHODIMP UnlockStore() override { SW_FWD(UnlockStore()); }
    STDMETHODIMP GetCount(UINT32* c) override { SW_FWD(GetCount(c)); }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { SW_FWD(GetItemByIndex(i, k, v)); }
    STDMETHODIMP CopyAllItems(IMFAttributes* d) override { SW_FWD(CopyAllItems(d)); }
#undef SW_FWD
};

// Reference counting shared by our objects.
#define SW_IMPLEMENT_REFCOUNT()                                                     \
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); } \
    STDMETHODIMP_(ULONG) Release() override                                         \
    {                                                                               \
        LONG r = InterlockedDecrement(&m_ref);                                      \
        if (r == 0) delete this;                                                    \
        return (ULONG)r;                                                            \
    }

class SrwGuard
{
public:
    explicit SrwGuard(SRWLOCK* l) : m(l) { AcquireSRWLockExclusive(m); }
    ~SrwGuard() { ReleaseSRWLockExclusive(m); }
private:
    SRWLOCK* m;
};
