#pragma once

#include <string_view>

namespace om {

struct WallEnergyOptions {
    int fileArg = 0;
    int baselineArg = 0;
    bool help = false;
};

inline bool parseWallEnergyCli(int argc, const char *const *argv, int first, WallEnergyOptions &options) {
    if (argc == first + 1) {
        const std::string_view argument(argv[first]);
        options.help = argument == "--help" || argument == "-h";
        return options.help;
    }
    for (int i = first; i < argc; i += 2) {
        if (i + 1 >= argc || !argv[i + 1][0] || argv[i + 1][0] == '-') return false;
        const std::string_view flag(argv[i]);
        if (flag == "--file" && !options.fileArg) options.fileArg = i + 1;
        else if (flag == "--baseline" && !options.baselineArg) options.baselineArg = i + 1;
        else return false;
    }
    return options.fileArg != 0;
}

int commandWallEnergy(const WallEnergyOptions &options, int argc, const char *const *argv);

} // namespace om
