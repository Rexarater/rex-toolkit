#pragma once
#include "Security.h"

namespace rex::security
{
inline constexpr wchar_t ServiceName[] = L"RexToolkitSecurityMonitor";
inline constexpr wchar_t ServiceAccount[] = L"NT SERVICE\\RexToolkitSecurityMonitor";
inline constexpr wchar_t ParametersKey[] = L"SYSTEM\\CurrentControlSet\\Services\\RexToolkitSecurityMonitor\\Parameters";
inline constexpr wchar_t RelayKey[] = L"SYSTEM\\CurrentControlSet\\Services\\RexToolkitSecurityMonitor\\Parameters\\Live";
inline constexpr DWORD MaxRelayBytes = 1024 * 1024;
inline constexpr size_t MaxRelayEvents = 512;
struct Relay
{
    DWORD pid = 0;
    Time updated = 0, droppedThrough = 0;
    CoverageMap coverage;
    std::vector<Observation> events;
    void Append(std::vector<Observation>& batch);
    Text Encode();
    bool DecodePacket(const Text& bytes, DWORD expectedPid, Time now);
};
struct HelperReader
{
    HANDLE signal = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HKEY key = nullptr;
    bool armed = false;
    CoverageMap sources;
    ~HelperReader();
    void Read(Snapshot& out, std::vector<Observation>& batch, Time since, Time started);
    bool Merge(const CoverageMap& direct, CoverageMap& coverage) const;
};
DWORD ConfigureHelper(bool remove);
bool HasHelperPayload();
bool SetupDecided();
void RememberDecision();
}
