// Host compiler only: no CUDA runtime or driver. Device calls fail loudly outside a fixture.
#pragma once
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
inline int forbiddenPearlCliSetup() {
    std::fputs("FORBIDDEN_DEVICE_SETUP (host CLI stub)\n", stderr);
    std::exit(97);
}
constexpr int cudaSuccess = 0;
struct cudaDeviceProp {
    char name[256]{};
    std::size_t totalGlobalMem = 0;
    int major = 0, minor = 0, multiProcessorCount = 0;
    int pciBusID = 0, pciDeviceID = 0, pciDomainID = 0;
    struct { unsigned char bytes[16]{}; } uuid;
};
inline bool deviceBindingFailureFixture() {
    const char *flag = std::getenv("PEARL_CLI_DEVICE_BIND_FAILURE");
    return flag && std::strcmp(flag, "1") == 0;
}
inline int cudaGetDeviceCount(int *count) {
    if (!deviceBindingFailureFixture()) return forbiddenPearlCliSetup();
    *count = 2;
    return cudaSuccess;
}
inline int cudaGetDeviceProperties(cudaDeviceProp *prop, int index) {
    if (!deviceBindingFailureFixture()) return forbiddenPearlCliSetup();
    constexpr char name[] = "NVIDIA GeForce RTX 5070";
    std::memcpy(prop->name, name, sizeof(name));
    prop->major = 12;
    prop->pciBusID = index + 1;
    prop->uuid.bytes[0] = static_cast<unsigned char>(index + 1);
    return cudaSuccess;
}
inline int cudaSetDevice(int index) {
    if (!deviceBindingFailureFixture() || index != 1) return forbiddenPearlCliSetup();
    return 46;
}
inline const char *cudaGetErrorString(int) { return "fixture device is unavailable"; }
