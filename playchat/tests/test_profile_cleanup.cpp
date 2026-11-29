#include "settings/input_method_install.h"
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
constexpr wchar_t own[] = L"0804:{adf79c1c-4bfb-52eb-9636-606978b96b31}{"
                          L"9856b2e5-8d1e-58b3-9c7b-2757158eb039}";
constexpr wchar_t original[] = L"0804:{E3062E9A-D834-4637-8958-ED8CFA427D01}{"
                               L"4D59B1B4-D503-44AE-9259-BAD9BB2778AB}";
constexpr wchar_t language[] =
    L"Control Panel\\International\\User Profile\\zh-Hans-CN";
void require(bool condition,
             const char *message = "registry sandbox setup failed") {
  if (!condition)
    throw std::runtime_error(message);
}
struct Sandbox {
  std::wstring path = L"Software\\PlayChat\\Test-" +
                      std::to_wstring(GetCurrentProcessId()) + L"-" +
                      std::to_wstring(GetTickCount64());
  HKEY root = nullptr;
  bool redirected = false;
  ~Sandbox() {
    if (redirected)
      RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    if (root)
      RegCloseKey(root);
    RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
  }
};
} // namespace

int main() {
  try {
    Sandbox sandbox;
    require(RegCreateKeyExW(HKEY_CURRENT_USER, sandbox.path.c_str(), 0, nullptr,
                            0, KEY_ALL_ACCESS, nullptr, &sandbox.root,
                            nullptr) == ERROR_SUCCESS);
    // Redirect only this process. The real user's input-method registry is
    // never used by this test.
    require(RegOverridePredefKey(HKEY_CURRENT_USER, sandbox.root) ==
            ERROR_SUCCESS);
    sandbox.redirected = true;
    HKEY key = nullptr;
    require(RegCreateKeyExW(HKEY_CURRENT_USER, language, 0, nullptr, 0,
                            KEY_ALL_ACCESS, nullptr, &key,
                            nullptr) == ERROR_SUCCESS);
    DWORD order = 2;
    require(RegSetValueExW(key, original, 0, REG_DWORD,
                           reinterpret_cast<BYTE *>(&order),
                           sizeof(order)) == ERROR_SUCCESS);
    order = 3;
    require(RegSetValueExW(key, own, 0, REG_DWORD,
                           reinterpret_cast<BYTE *>(&order),
                           sizeof(order)) == ERROR_SUCCESS);
    require(input_method_install::RunRegisterProfileIfRequested(
                L"--unregister-profile") == 0,
            "unregister command was not handled");
    DWORD size = sizeof(order);
    require(RegQueryValueExW(key, own, nullptr, nullptr,
                             reinterpret_cast<BYTE *>(&order),
                             &size) == ERROR_FILE_NOT_FOUND);
    size = sizeof(order);
    require(RegQueryValueExW(key, original, nullptr, nullptr,
                             reinterpret_cast<BYTE *>(&order),
                             &size) == ERROR_SUCCESS &&
            order == 2);
    require(input_method_install::RunRegisterProfileIfRequested(
                L"--unregister-profile") == 0,
            "unregister command was not handled");
    RegCloseKey(key);
    std::puts("PASS: uninstall removes only PlayChat's keyboard-list entry; "
              "original IME preserved; repeated cleanup succeeds");
    return 0;
  } catch (const std::exception &error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
  }
}
