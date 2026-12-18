#pragma once
#include "SecurityOverview.h"
#include "UiComponents.h"
#include <functional>
#include <optional>

namespace rex::security
{
struct SettingsLayout
{
    RECT monitoring{},authentication{},notifications{},network{},history{},footer{};
    int maximum=0;
    bool stacked=false;
};
SettingsLayout LayoutSettings(RECT viewport,UINT dpi,int scroll);
struct CheckGroup
{
    Text key;
    std::wstring title,note,icon,status;
    Level level=Normal;
    std::vector<const Row*> rows;
};
struct CheckSummary
{
    std::wstring title,note;
    Level level=Info;
    std::vector<CheckGroup> groups;
};
// Rows belong to the snapshot and are used only during this paint pass.
CheckSummary SummarizeChecks(const Snapshot& data,Section section);
enum class ActivityFilter { All, Failures, Sessions, Remote, System };
struct ActivityGroup
{
    std::vector<size_t> records;
    std::wstring title, description, icon, clock, date;
    Level tone = Info;
    bool pending = false;
};
struct AccessTimeline
{
    std::vector<ActivityGroup> groups;
    int failures = 0, signIns = 0;
    Time lastSignIn = 0, midnight = 0, tomorrow = 0;
};
AccessTimeline BuildAccessTimeline(const std::vector<Row>& rows, Time now, int days,
    ActivityFilter filter, bool pendingOnly, const std::wstring& search);
class PageView
{
public:
    ~PageView();
    Monitor monitor;
    std::function<bool()> testNotification;
    const Policy& PreferencesValue() const { return policy_; }
    void CreateControls(HWND window);
    void Create(HWND window);
    void HideInput();
    bool InputChanged(HWND input);
    bool Key(HWND target, WPARAM code, bool smooth = true);
    void Update(std::shared_ptr<const Snapshot> next);
    void Open(Section section = Overview);
    bool Back();
    bool AtOverview() const { return section_ == Overview; }
    bool SetupInProgress() const { return setup_ != nullptr; }
    Section CurrentSection() const { return section_; }
    bool IsCollection() const { return section_==Reports || section_==Startup || section_==Tampering ||
        section_==Devices || section_==Connections; }
    static constexpr UINT_PTR HoverTimer = 1014;
    static constexpr UINT_PTR SetupTimer = 1015;
    static constexpr UINT_PTR TimelineScrollTimer = 1017;
    void PollSetup();
    void AnimateHover();
    bool Interactive(POINT point) const;
    void Click(POINT point);
    void Hover(POINT point);
    void EndDrag();
    void Scroll(int delta, bool smooth = true);
    void AnimateTimelineScroll(ULONGLONG now);
    void Paint(HDC dc, RECT content, RECT back, UINT dpi, const ui::Palette& colors,
        HFONT heading, HFONT label, HFONT body);
private:
    enum class Prompt { None, Enable, Repair, Remove, Progress, Result, Clear, Export, ReviewAccess };
    void PaintTimeline(HDC dc, RECT area, UINT dpi, const ui::Palette& palette, HFONT body);
    void PaintCollection(HDC dc,RECT area,UINT dpi,const ui::Palette& palette,HFONT body);
    void ResetCollection();
    void CloseEntry();
    struct ListEntry
    {
        Section source;
        std::vector<const Row*> records;
        Text day,clock;
    };
    void BuildCollection();
    std::vector<ListEntry> entries_;
    std::shared_ptr<const Snapshot> listData_;
    int tab_=0,facet_=0,returnOffset_=0,returnFacet_=0,entryOffset_=0;
    Text reportKey_;
    std::wstring returnQuery_;
    bool discoveryPrompt_=false,reviewPrompt_=false;
    void PaintDetailText(HDC dc, RECT inner, HFONT body, const ui::Palette& palette, const Text& contents);
    void PaintInput(HDC dc, RECT border, HFONT body, UINT dpi, const ui::Palette& palette);
    void CloseActivity();
    void ResetActivityList();
    void ScrollTimelineBy(int pixels, bool smooth);
    void StopTimelineScroll();
    RECT timelineRepaint_ {};
    int timelineTarget_ = 0, wheelRemainder_ = 0;
    ULONGLONG timelineTick_ = 0;
    std::optional<AccessTimeline> timeline_;
    ActivityFilter activityFilter_ = ActivityFilter::All;
    int activityDays_ = 7;
    Text activityKey_;
    void PaintSettings(HDC dc,RECT area,UINT dpi,const ui::Palette& palette);
    bool IsCheckPage() const { return section_==Coverage || section_==Protection; }
    void PaintChecks(HDC dc,RECT area,UINT dpi,const ui::Palette& palette);
    void PaintScrollBar(HDC dc,RECT area,UINT dpi,COLORREF muted);
    std::set<Text> openChecks_;
    void SavePolicy(Policy next);
    void ExportHistory();
    Policy policy_;
    std::uint64_t policyRevision_=0,exportRevision_=0;
    std::wstring testResult_, exportResult_;
    std::array<ui::SwitchAnimationState,NoticeCount+1> switches_{};
    int settingsPage_=0;
    int dragOffset_=-1,thumbHeight_=0;
    RECT scrollTrack_{};
    void BeginSetup();
    void FinishSetup(DWORD result);
    void DismissPrompt();
    Prompt prompt_ = Prompt::None;
    bool offered_ = false, removing_ = false, setupFailed_ = false;
    HANDLE setup_ = nullptr;
    std::wstring setupMessage_;
    void Redraw();
    void Edit(bool rename);
    void CommitName();
    void RefreshTooltip(RECT rect);
    void PaintOverview(HDC dc, RECT content, RECT back, UINT dpi, const ui::Palette& colors,
        HFONT label, HFONT body);
    struct Hit { RECT rect; std::function<void()> invoke; };
    HWND window_ = nullptr, input_ = nullptr, detail_ = nullptr;
    Text detailText_;
    std::shared_ptr<const Snapshot> data_ = std::make_shared<Snapshot>();
    OverviewSummary summary_ = Summarize(*data_);
    OverviewLayout layout_;
    HWND tooltip_ = nullptr;
    RECT tooltipRect_ {};
    std::array<float, CardOrder.size()> hoverAmount_ {};
    ULONGLONG lastFrame_ = 0;
    std::vector<Hit> hits_;
    Section section_ = Overview;
    std::optional<Row> selected_;
    Section reviewSource_ = Overview;
    int inboxFilter_=0;
    bool inboxActivity_=false;
    std::vector<Row> inboxGroup_,confirmReview_;
    size_t member_=0;
    bool filter_ = false, searching_ = false, renaming_ = false;
    int offset_ = 0, maximum_ = 0, step_ = 1;
    POINT hover_ {-1,-1};
    std::wstring search_;
};
}
