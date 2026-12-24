#pragma once
// UI language of the manager and the installer. Every visible text is written as tx("Turkish", "English"); its Chinese is
// looked up by the English text in core/lang_zh.inc, and a text missing there stays English (tests/lang_tests.cpp finds
// those). Never put a tx() call in a static or file-scope initializer: the language can change while the program runs.
// The loader has its own src/lang.h, without Chinese: a change there would make every installed loader look outdated.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <string>
#include <windows.h>

namespace lang {
inline bool english = false; // not Turkish. Turkish until the program picks one (the tests rely on that)
inline bool chinese = false; // on top of english

const char* zh(const char* tr, const char* en);
const wchar_t* zh(const wchar_t* tr, const wchar_t* en);
const std::string& zh_letters(); // every Chinese text in a row: what the fonts must hold

inline const char* code() { return !english ? "tr" : chinese ? "zh" : "en"; }
inline void use(const std::string& code)
{
    english = code != "tr";
    chinese = code == "zh";
}
inline const char* system_code()
{
    const LANGID id = GetUserDefaultUILanguage();
    const WORD sub = SUBLANGID(id);
    return PRIMARYLANGID(id) == LANG_TURKISH ? "tr"
        : PRIMARYLANGID(id) == LANG_CHINESE && (sub == SUBLANG_CHINESE_SIMPLIFIED || sub == SUBLANG_CHINESE_SINGAPORE) ? "zh" : "en";
}
}

inline const char* tx(const char* tr, const char* en) { return !lang::english ? tr : lang::chinese ? lang::zh(tr, en) : en; }
// Counted words: Turkish has one form, English needs "1 mod" / "2 mods". Chinese has one, found by the last.
inline const char* tx_n(size_t n, const char* tr, const char* one, const char* many)
{
    return !lang::english ? tr : lang::chinese ? lang::zh(tr, many) : n == 1 ? one : many;
}
inline const wchar_t* tx(const wchar_t* tr, const wchar_t* en) { return !lang::english ? tr : lang::chinese ? lang::zh(tr, en) : en; }
inline const char* tx(const char* both) { return tx(both, both); } // a word Turkish and English share
// Quotation marks around a name; the ones inside a text are part of it.
inline const char* quote_open() { return lang::chinese ? "“" : "\""; }
inline const char* quote_close() { return lang::chinese ? "”" : "\""; }
