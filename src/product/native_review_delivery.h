#pragma once

#include <cstdint>
#include <utility>

namespace om {

enum class NativeReviewDomain : uint8_t { Pool, Runtime, Manual, Electricity, EnergyAuthorization, Tariff };

// Renderer-local identity for a review viewport. The terminal owner reports the
// marker only after writing it, and different editors cannot share markers.
class NativeReviewDelivery {
    struct Frame {
        uint64_t marker = 0;
        int columns = 0, rows = 0;
        unsigned first = 0, through = 0;
        bool atEnd = false;
    };

  public:
    explicit NativeReviewDelivery(NativeReviewDomain domain) : nextMarker_(static_cast<uint64_t>(domain) << 56) {}

    Frame beginFrame() const { return std::exchange(frame_, Frame{}); }
    void clear() const { frame_ = {}; }
    uint64_t marker() const { return frame_.marker; }

    bool publish(const Frame &previous, int columns, int rows, unsigned first, unsigned through, bool atEnd) const {
        const bool same = previous.marker && previous.columns == columns && previous.rows == rows &&
            previous.first == first && previous.through == through && previous.atEnd == atEnd;
        constexpr uint64_t indexMask = (uint64_t{1} << 56) - 1;
        if (!same && (nextMarker_ & indexMask) == indexMask) return false;
        frame_ = {same ? previous.marker : ++nextMarker_, columns, rows, first, through, atEnd};
        return true;
    }

    void observe(uint64_t marker, int columns, int rows) {
        acceptedMarker_ = marker == frame_.marker && columns == frame_.columns && rows == frame_.rows ? marker : 0;
    }

    bool delivered() const { return frame_.marker && acceptedMarker_ == frame_.marker; }
    bool canSave(unsigned first) const { return delivered() && frame_.atEnd && first == frame_.first; }

  private:
    mutable uint64_t nextMarker_;
    mutable Frame frame_;
    uint64_t acceptedMarker_ = 0;
};

} // namespace om
