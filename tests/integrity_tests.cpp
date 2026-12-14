// A companion file (loader DLL, EAC stub) is used only when it is byte for byte the shipped one.
#include "check.h"

using namespace mgr;

void run_integrity_tests()
{
    const fs::path dir = fresh_dir(L"integrity");
    touch(dir / L"dinput8.dll", "abc");
    const std::string abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"; // SHA-256 of "abc"
    CHECK(fingerprint_problem(dir / L"dinput8.dll", abc).empty());

    touch(dir / L"dinput8.dll", "abd"); // one byte changed
    CHECK(!fingerprint_problem(dir / L"dinput8.dll", abc).empty());
    CHECK(!fingerprint_problem(dir / L"missing.dll", abc).empty());
    CHECK(!fingerprint_problem(dir, abc).empty()); // a folder is not a file
}
