#include "UiComponents.h"
#include "FavoriteGrid.h"
#include "AutomationInputs.h"

#include <cmath>
#include <iostream>

namespace
{
bool Require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
    }
    return condition;
}
}

int main()
{
    bool ok = true;

    using rex::ui::FavoriteDrag;
    using rex::ui::FavoriteSlot;
    const std::vector<std::wstring> ids{L"a",L"b",L"c",L"d",L"e",L"f",L"g"};
    for (size_t source=0; source<ids.size(); ++source)
    {
        for (size_t target=0; target<ids.size(); ++target)
        {
            auto order=ids;
            order.insert(order.begin()+2,L"hidden");
            rex::ui::MoveFavorite(order,ids,source,target);
            ok &= Require(order[2]==L"hidden","Hidden tools must keep their saved positions.");
            order.erase(order.begin()+2);
            auto expected=ids;
            expected.erase(expected.begin()+source);
            expected.insert(expected.begin()+target,ids[source]);
            ok &= Require(order==expected,"Dropping inserts the selected tool without swapping its neighbors.");
            for (size_t i=0;i<ids.size();++i)
                ok &= Require(order[FavoriteSlot(i,source,target)]==ids[i],"The order after release must match the preview.");
        }
    }

    for (UINT dpi : {96u, 144u, 192u})
    {
        const auto scale = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const RECT wide {scale(42), scale(198), scale(2458), scale(1320)};
        for (int columns = 1; columns <= rex::ui::kMaxToolGridColumns; ++columns)
        {
            const auto grid = rex::ui::CalculateToolGridLayout(wide, columns, dpi);
            const RECT first = grid.CardRect(0);
            const RECT last = grid.CardRect(columns - 1);
            const RECT next = grid.CardRect(columns);
            ok &= Require(grid.columns == columns && last.top == first.top && last.right == grid.left + grid.Width(),
                "A wide menu must use the requested column count and align with its heading.");
            ok &= Require(first.top == wide.top && next.left == first.left && next.top == first.bottom + grid.gap,
                "The next card must wrap directly below the first card.");
            ok &= Require(std::abs((first.left - wide.left) - (wide.right - last.right)) <= 1,
                "The tool grid must stay centered at each display scale.");

            FavoriteDrag drag;
            const POINT press{first.left+scale(64),first.top+scale(86)};
            drag.Press(0,ids.size(),press,first,100);
            const int threshold=scale(8);
            ok &= Require(!drag.Ready({press.x+threshold-1,press.y},200,threshold) &&
                drag.Ready(press,100+FavoriteDrag::holdMs,threshold) &&
                drag.Ready({press.x+threshold,press.y},110,threshold),"Only a hold or deliberate drag should lift a card.");
            drag.phase=FavoriteDrag::Phase::Dragging;
            const POINT cursor{next.left+scale(84),next.top+scale(130)};
            drag.Move(cursor,grid,500);
            const auto held=drag.Position(0,grid,500);
            ok &= Require(drag.target==static_cast<size_t>(columns) && held.x==cursor.x-scale(64) &&
                held.y==cursor.y-scale(86),"The pointer must retain the grab offset across rows.");
            const auto before=drag.Position(1,grid,550);
            drag.Move(press,grid,550);
            const auto after=drag.Position(1,grid,550);
            ok &= Require(drag.target==0 && before.x==after.x && before.y==after.y,
                "Reversing direction must start at the current animated position.");
            const auto end=grid.CardRect(ids.size()-1);
            drag.Move({last.right-1,end.bottom-1},grid,585);
            const auto raised=drag.Position(0,grid,600);
            ok &= Require(drag.target==ids.size()-1,"Empty slots in a short final row must select the end.");
            drag.Land(grid,600,drag.target);
            const auto start=drag.Position(ids.size()-1,grid,600);
            const auto placed=drag.Position(ids.size()-1,grid,600+FavoriteDrag::slideMs);
            ok &= Require(start.x==raised.x && start.y==raised.y && placed.x==end.left && placed.y==end.top &&
                !drag.Captured(),"Landing starts at release and ends on the correct slot without capture.");
        }

        const RECT narrow {scale(42), scale(124), scale(862), scale(700)};
        const auto grid = rex::ui::CalculateToolGridLayout(narrow, rex::ui::kMaxToolGridColumns, dpi);
        const RECT last = grid.CardRect(9);
        ok &= Require(grid.columns == 3 && grid.cardSize >= scale(256) &&
            last.left == grid.left && last.bottom == grid.top + 4 * grid.cardSize + 3 * grid.gap,
            "Ten tools must occupy four reachable rows when a six-column preference fits only three.");
    }

    for (bool tray : {false, true})
    {
        const auto idle = rex::ActiveMacroShortcuts(false, tray, false, false, false);
        ok &= Require(!idle.record && !idle.play && !idle.stop, "Idle toolkit must release every macro shortcut.");
        const auto page = rex::ActiveMacroShortcuts(true, tray, false, false, false);
        ok &= Require(page.record == !tray && page.play == !tray && !page.stop, "Only an open recorder owns idle shortcuts.");
        const auto strip = rex::ActiveMacroShortcuts(false, tray, true, false, false);
        ok &= Require(strip.record && strip.play && !strip.stop, "The open control strip must remain usable.");
        const auto recording = rex::ActiveMacroShortcuts(false, tray, false, true, false);
        ok &= Require(recording.record && !recording.play && recording.stop, "Recording must still be stoppable away from the page.");
        const auto playing = rex::ActiveMacroShortcuts(false, tray, false, false, true);
        ok &= Require(!playing.record && !playing.play && playing.stop, "Keep only Stop during background playback.");
    }

    rex::ui::SwitchAnimationState animation =
        rex::ui::MakeSwitchAnimationState(false);
    const RECT switchBounds { 10, 20, 70, 52 };
    ok &= Require(
        rex::ui::SetSwitchTarget(animation, true, switchBounds),
        "Enabling a switch should start an animation.");
    ok &= Require(animation.animating, "Switch should report an active animation.");

    float previous = animation.position;
    int frames = 0;
    while (rex::ui::StepSwitchAnimation(animation) && frames < 100)
    {
        ok &= Require(
            animation.position >= previous,
            "Switch position should move monotonically toward on.");
        previous = animation.position;
        ++frames;
    }
    ok &= Require(frames < 100, "Switch animation should settle promptly.");
    ok &= Require(
        std::fabs(animation.position - 1.0f) < 0.0001f,
        "Switch animation should finish exactly at its target.");
    ok &= Require(!animation.animating, "Settled switch should stop animating.");
    ok &= Require(
        !rex::ui::SetSwitchTarget(animation, true, switchBounds),
        "Setting the current switch value should not restart animation.");

    ok &= Require(
        rex::ui::SetSwitchTarget(animation, false, switchBounds),
        "Disabling a switch should start the reverse animation.");
    while (rex::ui::StepSwitchAnimation(animation))
    {
    }
    ok &= Require(
        std::fabs(animation.position) < 0.0001f,
        "Reverse animation should finish exactly at zero.");

    const RECT track { 10, 20, 110, 30 };
    const RECT thumb = rex::ui::SliderThumbRectForValue(track, 0.25, 96);
    ok &= Require(
        (thumb.left + thumb.right) / 2 == 35,
        "Slider thumb should be placed from the normalized value.");
    ok &= Require(
        (thumb.top + thumb.bottom) / 2 == 25,
        "Slider thumb should be vertically centered on its track.");

    const rex::ui::SliderGeometry geometry =
        rex::ui::CalculateSliderGeometry(track, thumb, 96);
    ok &= Require(
        geometry.activeTrack.right == 35,
        "Slider active track should end at the thumb center.");
    ok &= Require(
        std::fabs(rex::ui::SliderValueFromPoint(track, 60, 0.0, 100.0) - 50.0) < 0.001,
        "Slider point conversion should preserve the requested range.");
    ok &= Require(
        rex::ui::SliderValueFromPoint(track, -50, 10.0, 20.0) == 10.0,
        "Slider values should clamp below the track.");
    ok &= Require(
        rex::ui::SliderValueFromPoint(track, 500, 10.0, 20.0) == 20.0,
        "Slider values should clamp above the track.");

    const COLORREF midpoint = rex::ui::BlendColor(
        RGB(0, 0, 0),
        RGB(255, 255, 255),
        50);
    ok &= Require(
        GetRValue(midpoint) == 128 &&
        GetGValue(midpoint) == 128 &&
        GetBValue(midpoint) == 128,
        "Color blending should round channel midpoints consistently.");

    return ok ? 0 : 1;
}
