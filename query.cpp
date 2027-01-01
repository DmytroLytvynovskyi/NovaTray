#include "battery.h"
#include <iostream>

int main() {
    auto battery = query();
    std::wcout << battery.diagnostic << battery.status() << L'\n';
    return battery.level < 0;
}
