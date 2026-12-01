#pragma once
#include <cstddef>
#include <string_view>

namespace om {
inline bool validUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i++]);
        if (b < 0x80) continue;
        unsigned count = b >= 0xc2 && b <= 0xdf ? 1 : b >= 0xe0 && b <= 0xef ? 2 : b >= 0xf0 && b <= 0xf4 ? 3 : 0;
        if (!count || s.size() - i < count) return false;
        const auto second = static_cast<unsigned char>(s[i]);
        if ((b == 0xe0 && second < 0xa0) || (b == 0xed && second >= 0xa0) ||
            (b == 0xf0 && second < 0x90) || (b == 0xf4 && second >= 0x90)) return false;
        while (count--) if ((static_cast<unsigned char>(s[i++]) & 0xc0) != 0x80) return false;
    }
    return true;
}
}  // namespace om
