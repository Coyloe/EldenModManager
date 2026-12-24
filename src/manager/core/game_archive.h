#pragma once
// Reads single files out of the game's own packed data (DataN.bhd / DataN.bdt), never writing to them. The public keys
// that open the indexes come from the user's own eldenring.exe.
#include "manager/core/model_core.h"

#include <memory>

class GameArchive {
public:
    explicit GameArchive(fs::path game_dir);
    ~GameArchive();
    // path as the game asks for it: "/msg/engus/item.msgbnd.dcx". nullopt with the reason in error.
    std::optional<mdl::Bytes> read(const std::string& path, std::string& error);

private:
    struct State;
    std::unique_ptr<State> state_;
};
