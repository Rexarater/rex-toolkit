#pragma once

#include "UiComponents.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace rex::ui
{
// Preview and commit use the same insertion rule, including across row breaks.
inline size_t FavoriteSlot(size_t index, size_t from, size_t to)
{
    if (index == from) return to;
    if (from < index && index <= to) return index - 1;
    if (to <= index && index < from) return index + 1;
    return index;
}

// Change only visible positions. An unavailable beta tool keeps its saved slot.
inline void MoveFavorite(std::vector<std::wstring>& order, const std::vector<std::wstring>& visible,
    size_t from, size_t to)
{
    if (from == to || from >= visible.size() || to >= visible.size()) return;
    for (auto& id : order)
    {
        auto found = std::find(visible.begin(), visible.end(), id);
        if (found != visible.end())
            id = visible[FavoriteSlot(static_cast<size_t>(found - visible.begin()), to, from)];
    }
}

struct FavoriteDrag
{
    enum class Phase { Idle, Pressed, Dragging, Landing };
    static constexpr UINT holdMs = 330;
    static constexpr UINT slideMs = 175;
    Phase phase = Phase::Idle;
    size_t source = 0, target = 0;
    POINT press{}, cursor{}, grab{};
    ULONGLONG pressedAt = 0, liftedAt = 0, shiftedAt = 0, lastFrame = 0;
    bool animate = true, moved = false;
    // Relative to grid origin so scrolling does not break a running transition.
    std::vector<POINT> origins;

    bool Captured() const { return phase == Phase::Pressed || phase == Phase::Dragging; }
    bool Drawing() const { return phase == Phase::Dragging || phase == Phase::Landing; }

    void Press(size_t index, size_t count, POINT point, RECT card, ULONGLONG now)
    {
        phase = Phase::Pressed;
        source = target = index;
        cursor = press = point;
        grab = {point.x - card.left, point.y - card.top};
        pressedAt = now;
        origins.resize(count);
    }

    bool Ready(POINT point, ULONGLONG now, int threshold) const
    {
        return now - pressedAt >= holdMs || std::abs(point.x - press.x) >= threshold ||
            std::abs(point.y - press.y) >= threshold;
    }

    static double Ease(ULONGLONG elapsed, UINT duration)
    {
        const double left = 1.0 - std::min(1.0, static_cast<double>(elapsed) / duration);
        return 1.0 - left * left * left;
    }

    POINT Position(size_t index, const ToolGridLayout& grid, ULONGLONG now) const
    {
        if (phase == Phase::Dragging && index == source)
            return {cursor.x - grab.x, cursor.y - grab.y};
        const RECT end = grid.CardRect(FavoriteSlot(index, source, target));
        if (!animate || !shiftedAt || now - shiftedAt >= slideMs) return {end.left, end.top};
        const auto p = origins[index];
        const double t = Ease(now - shiftedAt, slideMs);
        return {std::lround(end.left + (grid.left + p.x - end.left) * (1 - t)),
                std::lround(end.top + (grid.top + p.y - end.top) * (1 - t))};
    }

    void Remember(const ToolGridLayout& grid, ULONGLONG now)
    {
        for (size_t i = 0; i < origins.size(); ++i)
        {
            const auto pos = Position(i, grid, now);
            origins[i] = {pos.x - grid.left, pos.y - grid.top};
        }
        shiftedAt = now;
    }

    void Move(POINT point, const ToolGridLayout& grid, ULONGLONG now)
    {
        cursor = point;
        const int stride = grid.cardSize + grid.gap;
        if (origins.empty() || stride <= 0) return;
        // Keep the current slot in the gutter to prevent boundary chatter.
        RECT stable = grid.CardRect(target);
        InflateRect(&stable, grid.gap * 2 / 3, grid.gap * 2 / 3);
        if (PtInRect(&stable, point)) return;
        const int col = std::clamp<int>((point.x - grid.left + grid.gap / 2) / stride, 0, grid.columns - 1);
        const int row = std::max<int>(0, (point.y - grid.top + grid.gap / 2) / stride);
        const size_t next = std::min(origins.size() - 1, static_cast<size_t>(row * grid.columns + col));
        if (next != target)
        {
            Remember(grid, now);
            target = next;
        }
    }

    void Land(const ToolGridLayout& grid, ULONGLONG now, size_t destination)
    {
        Remember(grid, now);
        // The app now paints in the committed order. Keep each tool's current
        // position as its starting point, even halfway through a previous move.
        const auto previous = origins;
        for (size_t i = 0; i < previous.size(); ++i)
            origins[FavoriteSlot(i, source, destination)] = previous[i];
        source = target = destination;
        phase = Phase::Landing;
    }
};
}
