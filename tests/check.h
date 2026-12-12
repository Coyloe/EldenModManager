#pragma once
// Shared by the manager test files: CHECK macro and temp-folder helpers. No framework.
#include "manager/core/manager_core.h"

#include <cstdio>
#include <fstream>

inline int g_failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); ++g_failed; } } while (0)

inline fs::path exe_dir()
{
    wchar_t buf[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
    return fs::path(buf).parent_path();
}

inline fs::path fresh_dir(const wchar_t* name)
{
    fs::path p = fs::temp_directory_path() / L"elden_manager_tests" / name;
    fs::remove_all(p);
    fs::create_directories(p);
    return p;
}

inline void touch(const fs::path& p, const char* content = "x")
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << content;
}
