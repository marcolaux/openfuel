// Where the retail install lies, for the tests that read it (they skip what is not there): $FUEL_GAME_DIR, else
// $HOME/Projects/fuel-game.
#pragma once

#include <cstdlib>
#include <string>

inline std::string RetailRoot()
{
    if (const char* env = std::getenv("FUEL_GAME_DIR"))
        if (*env)
            return env;
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/Projects/fuel-game";
}

inline std::string RetailPath(const char* relative) { return RetailRoot() + "/" + relative; }
