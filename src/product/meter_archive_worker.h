#pragma once

#include "local_task_process.h"
#include "meter_archive_protocol.h"

namespace om {

bool readSelectedMeterArchive(const std::filesystem::path &path, const std::filesystem::path &previous,
                              std::string &report);

inline int commandMeterArchiveWorker(int argc, char **argv) {
    try {
        std::string request, report;
        uint64_t parent = 0;
        std::filesystem::path path, previous;
        if (readLocalTaskInput(argc, argv, &request, meter_archive::frameProfile) &&
            meter_archive::decodeRequest(request, parent, path, previous) && bindLocalTaskParent(parent) &&
            readSelectedMeterArchive(path, previous, report) && meter_archive::validReport(report))
            return writeLocalTaskOutput(meter_archive::reportPrefix + report, meter_archive::frameProfile) ? 0 : 1;
    } catch (...) {
        // All refusals have the same private response, including file or conversion errors.
    }
    return writeLocalTaskOutput(meter_archive::unavailable) ? 0 : 1;
}

}  // namespace om
