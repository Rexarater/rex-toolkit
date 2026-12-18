#pragma once

#include "Security.h"
#include <array>

namespace rex::security
{
inline constexpr std::array<Section, 6> CardOrder {Access, Protection, Reports, Startup, Tampering, Devices};

struct OverviewLayout
{
    RECT status {}, coverage {}, review {}, refresh {}, footer {};
    std::array<RECT, CardOrder.size()> cards {};
};

OverviewLayout LayoutOverview(RECT content, RECT back, UINT dpi);

struct CardSummary
{
    std::wstring metric, description;
    Level level = Info;
};

struct OverviewSummary
{
    std::wstring headline, explanation;
    Level status = Info, attention = Info;
    int count = 0;
    std::array<CardSummary, CardOrder.size()> cards;
};

OverviewSummary Summarize(const Snapshot& snapshot);
bool AccessCoverageLimited(const Snapshot& data);
}
