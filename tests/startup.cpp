#define WIN32_LEAN_AND_MEAN
#include "../native/startup.h"
#include <cassert>
#include <cstdio>

int main() {
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    startup::Shortcut shortcut;
    assert(SUCCEEDED(shortcut.locate()));
    assert(shortcut.path.ends_with(L"\\Earshift.lnk"));

    // Exercise real Shell links without registering the test program at login.
    WCHAR temp[MAX_PATH], directory[MAX_PATH];
    assert(GetTempPathW(MAX_PATH, temp));
    assert(GetTempFileNameW(temp, L"ear", 0, directory));
    assert(DeleteFileW(directory));
    assert(CreateDirectoryW(directory, nullptr));
    shortcut.path = std::wstring(directory) + L"\\Earshift.lnk";
    bool active;
    assert(SUCCEEDED(shortcut.enabled(active)) && !active);
    assert(SUCCEEDED(shortcut.set(true)));
    assert(SUCCEEDED(shortcut.set(true)));
    assert(SUCCEEDED(shortcut.enabled(active)) && active);

    auto other = shortcut;
    other.executable += L".other.exe";
    assert(FAILED(other.set(false)));
    assert(FAILED(other.set(true)));
    assert(SUCCEEDED(shortcut.enabled(active)) && active);
    assert(SUCCEEDED(shortcut.set(false)));
    assert(SUCCEEDED(shortcut.set(false)));
    assert(SUCCEEDED(shortcut.enabled(active)) && !active);
    assert(RemoveDirectoryW(directory));
    CoUninitialize();
    puts("Startup shortcut tests passed");
}
