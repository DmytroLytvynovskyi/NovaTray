#pragma once
#include <string>

enum class State { Missing, Offline, Error, Connected, Charging };
struct Battery {
    State state = State::Missing;
    int level = -1;
    std::wstring diagnostic;
    std::wstring status() const;
};
Battery query();
