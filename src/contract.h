#pragma once
// Shared by the loader (dinput8.dll), its version resource and the manager.
// The manager reads the loader's log through these tags: change them in both or neither.

#define LOADER_VERSION_NUM 1,8,0,0
#define LOADER_VERSION_STR "1.8.0"
#define LOADER_PRODUCT "Elden Mod Loader"

// Log lines are TAG<TAB>name[<TAB>detail]; names may contain spaces, tabs never.
#define LOG_SESSION "SESSION"   // SESSION<TAB>yyyy-mm-dd hh:mm:ss<TAB>loader version<TAB>game exe version ("?" when unreadable)
#define LOG_LOADED "LOADED"     // LOADED<TAB>dll mod name
#define LOG_FAILED "FAILED"     // FAILED<TAB>dll mod name<TAB>win32 error
#define LOG_FILES "FILES"       // FILES<TAB>file mod name<TAB>files indexed
#define LOG_DISABLED "DISABLED" // DISABLED<TAB>mod name
#define LOG_CRASH "CRASH"       // CRASH<TAB>dll mod name or -<TAB>module of the crash address<TAB>0xC0000005<TAB>0xaddress
#define LOG_HOOKFAIL "HOOKFAIL" // HOOKFAIL<TAB>hook name<TAB>reason (pattern not found after a game update, or a MinHook status)
#define LOG_ITEM "ITEM"       // ITEM<TAB>item id hex<TAB>quantity<TAB>ok or no character
