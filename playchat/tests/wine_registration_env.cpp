#include <cstdio>
#include <msctf.h>
#include <windows.h>

int main() {
  // This diagnostic must never register a profile on a real Windows desktop.
  if (!GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))
    return 2;
  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(initialized))
    return 3;
  ITfInputProcessorProfileMgr *manager = nullptr;
  HRESULT hr = CoCreateInstance(
      CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
      IID_ITfInputProcessorProfileMgr, reinterpret_cast<void **>(&manager));
  std::printf("Wine CoCreateInstance(profile manager): 0x%08lx\n", hr);
  if (SUCCEEDED(hr)) {
    GUID clsid{}, profile{};
    CLSIDFromString(L"{adf79c1c-4bfb-52eb-9636-606978b96b31}", &clsid);
    CLSIDFromString(L"{9856b2e5-8d1e-58b3-9c7b-2757158eb039}", &profile);
    hr = manager->RegisterProfile(clsid, 0x0804, profile, L"PlayChat probe", 14,
                                  L"C:\\PlayChat-probe.dll", 21, 0, nullptr, 0,
                                  TRUE, 0);
    std::printf("Wine RegisterProfile: 0x%08lx (E_NOTIMPL=0x80004001)\n", hr);
    manager->UnregisterProfile(clsid, 0x0804, profile, 0);
    manager->Release();
  }
  CoUninitialize();
  return hr == E_NOTIMPL ? 0 : 1;
}
