#pragma once
// UI language for the manager and the installer. Every visible text is written as tx("Turkish", "English").
// Never put a tx() call in a static or file-scope initializer: the language can change while the program runs.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace lang {
inline bool english = false; // Turkish until the program picks one (the tests rely on that)

inline bool system_is_turkish() { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH; }
}

inline const char* tx(const char* tr, const char* en) { return lang::english ? en : tr; }
// Counted words: Turkish has one form, English needs "1 mod" / "2 mods".
inline const char* tx_n(size_t n, const char* tr, const char* one, const char* many) { return lang::english ? (n == 1 ? one : many) : tr; }
inline const wchar_t* tx(const wchar_t* tr, const wchar_t* en) { return lang::english ? en : tr; }
