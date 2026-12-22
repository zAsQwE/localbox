#pragma once
#include <sstream>
#include <string>

namespace app {
// Change Tesla's activation chord without discarding other sections/settings.
inline std::string teslaComboConfig(const std::string& original) {
    std::istringstream input(original);
    std::string line, result;
    bool inTesla = false, foundSection = false, wroteKey = false;
    auto trim = [](const std::string& value) {
        size_t begin = value.find_first_not_of(" \t\r");
        if (begin == std::string::npos) return std::string();
        return value.substr(begin, value.find_last_not_of(" \t\r") - begin + 1);
    };
    while (std::getline(input, line)) {
        std::string clean = trim(line);
        if (!clean.empty() && clean[0] == '[') {
            if (inTesla && !wroteKey) { result += "key_combo=MINUS+PLUS\n"; wroteKey = true; }
            inTesla = clean == "[tesla]";
            foundSection = foundSection || inTesla;
        }
        size_t equals = clean.find('=');
        if (inTesla && equals != std::string::npos && trim(clean.substr(0, equals)) == "key_combo") {
            if (!wroteKey) result += "key_combo=MINUS+PLUS\n";
            wroteKey = true;
        } else result += line + '\n';
    }
    if (!foundSection) result += "\n[tesla]\n";
    if (!wroteKey) result += "key_combo=MINUS+PLUS\n";
    return result;
}
} // namespace app
