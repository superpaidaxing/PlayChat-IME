#include "input_method_install.h"

#include <string>

namespace input_method_install
{
namespace
{

// Same CLSID and profile GUID as windows/src/Global/Globals.cpp and default_input_method.cpp.
constexpr wchar_t kProfileId[] = L"0804:{adf79c1c-4bfb-52eb-9636-606978b96b31}{9856b2e5-8d1e-58b3-9c7b-2757158eb039}";
constexpr wchar_t kUserProfileKey[] = L"Control Panel\\International\\User Profile";
constexpr wchar_t kLanguage[] = L"zh-Hans-CN";
// Used by the installer, which starts the settings program as the original user with this switch.
constexpr wchar_t kRegisterProfileSwitch[] = L"--register-profile";
constexpr wchar_t kUnregisterProfileSwitch[] = L"--unregister-profile";

// The keyboard list keeps one value per input method under the language key, named after the profile and holding the
// position. Reading the value back also proves the entry is the one Windows settings wrote: a stray string under the
// same name would not be an installed keyboard.
bool AlreadyListed()
{
    const std::wstring subkey = std::wstring(kUserProfileKey) + L"\\" + kLanguage;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD order = 0;
    DWORD bytes = sizeof(order);
    const LSTATUS status = RegQueryValueExW(key, kProfileId, nullptr, &type, reinterpret_cast<BYTE *>(&order), &bytes);
    RegCloseKey(key);
    return status == ERROR_SUCCESS && type == REG_DWORD;
}

} // namespace

bool EnsureInKeyboardList()
{
    if (AlreadyListed())
        return true;
    // input.dll is not linked directly: the exports are documented for LoadLibrary and GetProcAddress only.
    HMODULE input = LoadLibraryExW(L"input.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (input == nullptr)
        return false;
    typedef BOOL(WINAPI * InstallLayoutOrTipFn)(LPCWSTR, DWORD);
    const auto install = reinterpret_cast<InstallLayoutOrTipFn>(GetProcAddress(input, "InstallLayoutOrTip"));
    const bool installed = install != nullptr && install(kProfileId, 0) != FALSE;
    FreeLibrary(input);
    // Trust the keyboard list, not the return value: InstallLayoutOrTip reports success for profiles it then ignores.
    return installed && AlreadyListed();
}

int RunRegisterProfileIfRequested(const wchar_t *commandLine)
{
    // Parsed, not compared with wcscmp: the caller passes a bare parameter today, and anything that adds quotes or
    // spaces would otherwise silently open the settings window instead, which the installer waits on forever.
    if (commandLine == nullptr || *commandLine == L'\0')
        return -1;
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(commandLine, &argc);
    if (argv == nullptr)
        return -1;
    const bool requested = argc == 1 && wcscmp(argv[0], kRegisterProfileSwitch) == 0;
    const bool unregister_requested = argc == 1 && wcscmp(argv[0], kUnregisterProfileSwitch) == 0;
    LocalFree(argv);
    if (unregister_requested)
    {
        const auto path = std::wstring(kUserProfileKey) + L"\\" + kLanguage;
        HKEY key = nullptr;
        const auto opened = RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key);
        if (opened == ERROR_FILE_NOT_FOUND)
            return 0;
        if (opened != ERROR_SUCCESS)
            return 1;
        const auto removed = RegDeleteValueW(key, kProfileId);
        RegCloseKey(key);
        return removed == ERROR_SUCCESS || removed == ERROR_FILE_NOT_FOUND ? 0 : 1;
    }
    if (!requested)
        return -1;
    return EnsureInKeyboardList() ? 0 : 1;
}

} // namespace input_method_install
