#pragma once

#include "public_https.h"

#include <string>
#include <string_view>

namespace om::market_detail {

enum class MarketDnsSelection : unsigned { Unrecorded = 0, System = 1, CloudflareDoh = 2, Custom = 3 };
inline constexpr size_t marketDnsSelectionCount = static_cast<size_t>(MarketDnsSelection::Custom) + 1;

inline MarketDnsSelection selectedMarketDns(std::string_view resolver) {
    if (resolver.empty()) return MarketDnsSelection::System;
    return resolver == publicCloudflareDoh ? MarketDnsSelection::CloudflareDoh : MarketDnsSelection::Custom;
}

inline const char *marketDnsSelectionLabel(MarketDnsSelection selection) {
    switch (selection) {
    case MarketDnsSelection::Unrecorded: return "unrecorded";
    case MarketDnsSelection::System: return "system resolver";
    case MarketDnsSelection::CloudflareDoh: return "Cloudflare DoH";
    case MarketDnsSelection::Custom: return "custom DNS";
    }
    return "unrecorded";
}

inline void appendMarketDnsEvidence(std::string &report, MarketDnsSelection selection) {
    if (selection == MarketDnsSelection::Unrecorded) return;
    report += "DNS selection at capture was ";
    report += marketDnsSelectionLabel(selection);
    report += '\n';
}

inline bool readMarketDnsEvidence(const std::string &bytes, size_t &offset, MarketDnsSelection &selection) {
    if (offset > bytes.size() || bytes.size() - offset < 2 || bytes[offset + 1] != '\n') return false;
    const auto code = bytes[offset] - '0';
    if (code < 1 || code > static_cast<int>(MarketDnsSelection::Custom)) return false;
    selection = static_cast<MarketDnsSelection>(code);
    offset += 2;
    return true;
}

}  // namespace om::market_detail
