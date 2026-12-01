#pragma once

#include <string>
#include <string_view>

namespace om::meter_bill_detail {

inline std::string_view takeMeterCsvLine(std::string_view &input) {
    const auto newline = input.find('\n');
    auto line = input.substr(0, newline);
    input = newline == input.npos ? std::string_view{} : input.substr(newline + 1);
    if (newline != input.npos && !line.empty() && line.back() == '\r') line.remove_suffix(1);
    return line;
}

inline bool takeMeterCsvField(std::string_view &line, std::string &value, size_t limit, bool last) {
    if (line.empty()) return false;
    if (line.front() != '"') {
        const auto comma = line.find(',');
        if ((comma == line.npos) != last) return false;
        const auto field = line.substr(0, comma);
        if (field.empty() || field.size() > limit || field.find('"') != field.npos) return false;
        value.assign(field);
        line = last ? std::string_view{} : line.substr(comma + 1);
        return true;
    }

    line.remove_prefix(1);
    for (;;) {
        const auto quote = line.find('"');
        if (quote == line.npos || quote > limit - value.size()) return false;
        value.append(line.substr(0, quote));
        line.remove_prefix(quote + 1);
        if (line.empty() || line.front() != '"') break;
        if (value.size() == limit) return false;
        value.push_back('"');
        line.remove_prefix(1);
    }
    if (value.empty()) return false;
    if (last) return line.empty();
    if (line.empty() || line.front() != ',') return false;
    line.remove_prefix(1);
    return true;
}

} // namespace om::meter_bill_detail
