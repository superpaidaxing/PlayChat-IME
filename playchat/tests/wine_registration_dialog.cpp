// Test harness only: acknowledge exactly two known Wine RegisterProfile
// failures.
#include <cstdio>
#include <set>
#include <string>
#include <windows.h>

int main() {
  if (!GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))
    return 2;
  std::set<HWND> seen;
  const auto deadline = GetTickCount64() + 90000;
  while (GetTickCount64() < deadline && seen.size() < 2) {
    HWND dialog = FindWindowW(L"#32770", L"Setup");
    if (dialog && !seen.count(dialog)) {
      std::wstring content;
      EnumChildWindows(
          dialog,
          [](HWND child, LPARAM data) -> BOOL {
            wchar_t text[2048]{};
            GetWindowTextW(child, text, 2048);
            *reinterpret_cast<std::wstring *>(data) += text;
            return TRUE;
          },
          reinterpret_cast<LPARAM>(&content));
      const HWND ignore = GetDlgItem(dialog, IDIGNORE);
      if (ignore && content.find(L"PlayChatImeTsf.dll") != std::wstring::npos &&
          content.find(L"Unable to register") != std::wstring::npos) {
        seen.insert(dialog);
        std::printf(
            "PAYLOAD TEST ONLY: acknowledge Wine TSF registration dialog %zu\n",
            seen.size());
        std::fflush(stdout);
        SendMessageW(ignore, BM_CLICK, 0, 0);
      }
    }
    Sleep(100);
  }
  return seen.size() == 2 ? 0 : 1;
}
