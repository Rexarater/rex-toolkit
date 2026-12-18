#include "WhatsNew.h"
#include "DialogButton.h"
#include "UpdateChecker.h"
#include "resource.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <richedit.h>
#include <uxtheme.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <vector>

namespace rex::updates
{
bool IsUpgrade(const std::wstring& previous, const std::wstring& installed)
{
    SemanticVersion from, to;
    return SemanticVersion::TryParse(previous, from) && SemanticVersion::TryParse(installed, to) &&
        from.CompareTo(to) < 0;
}

namespace
{
using Notes = std::vector<std::wstring>;
constexpr size_t MaxNotes = 4;

std::wstring Wide(const std::string& text)
{
    if (text.empty()) return {};
    std::wstring result(text.size(), L'\0');
    const int copied = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), result.data(), static_cast<int>(result.size()));
    result.resize(copied);
    return result;
}

Notes Highlights(const std::string& manifest, const std::wstring& previous, const std::wstring& installed)
{
    // The installed binary owns its notes, even offline or after a newer release is published.
    const auto json = nlohmann::json::parse(manifest, nullptr, false);
    if (!json.is_object() || !IsUpgrade(previous, installed)) return {};
    struct Release { SemanticVersion version; Notes notes; };
    std::vector<Release> releases;
    auto read = [](const nlohmann::json& values) {
        Notes notes;
        if (!values.is_array()) return notes;
        for (const auto& value : values)
        {
            if (!value.is_string()) continue;
            auto text = Wide(value.get_ref<const std::string&>());
            std::replace_if(text.begin(), text.end(), [](wchar_t c){ return c < L' '; }, L' ');
            const auto start = text.find_first_not_of(L" ");
            if (start == std::wstring::npos) continue;
            text = text.substr(start, text.find_last_not_of(L" ") - start + 1);
            if (text.size() > 150)
            {
                auto end = text.rfind(L' ', 148);
                if (end == std::wstring::npos || end < 90) end = 148;
                if (IS_HIGH_SURROGATE(text[end-1])) --end;
                text.resize(end);
                text += L"\u2026";
            }
            if (std::find(notes.begin(), notes.end(), text) == notes.end()) notes.push_back(std::move(text));
            if (notes.size() == MaxNotes) break;
        }
        return notes;
    };
    SemanticVersion current;
    SemanticVersion::TryParse(installed, current);
    for (auto it = json.begin(); it != json.end(); ++it)
    {
        constexpr char prefix[] = "highlights.";
        if (it.key().compare(0, sizeof(prefix)-1, prefix) != 0) continue;
        const auto label = Wide(it.key().substr(sizeof(prefix)-1));
        SemanticVersion version;
        if (!IsUpgrade(previous, label) || !SemanticVersion::TryParse(label, version) || version.CompareTo(current) > 0)
            continue;
        auto notes = read(it.value());
        if (!notes.empty()) releases.push_back({version, std::move(notes)});
    }
    std::sort(releases.begin(), releases.end(), [](const Release& a, const Release& b){
        return a.version.CompareTo(b.version) > 0;
    });
    if (releases.empty() || releases.front().version.CompareTo(current) != 0)
    {
        const auto version = json.find("latestVersion"), notes = json.find("releaseNotes");
        if (version != json.end() && version->is_string() && Wide(version->get<std::string>()) == installed &&
            notes != json.end())
            releases.insert(releases.begin(), {current, read(*notes)});
    }
    // Include a highlight from each skipped release before filling the remaining space.
    Notes summary;
    for (size_t i = 0; i < MaxNotes; ++i)
    {
        for (const auto& release : releases)
        {
            if (i >= release.notes.size()) continue;
            const auto& note = release.notes[i];
            if (std::find(summary.begin(), summary.end(), note) == summary.end()) summary.push_back(note);
            if (summary.size() == MaxNotes) return summary;
        }
    }
    return summary;
}

std::string BundledManifest(HINSTANCE instance)
{
    const auto resource = FindResourceW(instance, MAKEINTRESOURCEW(IDR_RELEASE_NOTES), RT_RCDATA);
    if (!resource) return {};
    const auto bytes = static_cast<const char*>(LockResource(LoadResource(instance, resource)));
    return bytes ? std::string(bytes, SizeofResource(instance, resource)) : std::string{};
}

struct State
{
    ui::Palette palette;
    std::wstring version;
    Notes notes;
    ReleaseNotes release;
    bool welcome = false;
    HWND hovered = nullptr;
    HWND reader = nullptr;
    bool installed = true;
    bool copied = false;
    int requestedHeight = 0;
    int wheelDelta = 0;
    bool (*copy)(HWND, const std::wstring&) = nullptr;
    UINT dpi = 96;
    HFONT title = nullptr, body = nullptr, label = nullptr;
    int width = 0, height = 0;
    std::vector<RECT> rows;
    int Dip(int n) const { return MulDiv(n, static_cast<int>(dpi), 96); }
    ~State() { DeleteObject(title); DeleteObject(body); DeleteObject(label); }
};

// Keep the manifest readable by older versions. Only the local reader supplies
// styling, never RTF or markup from a downloaded manifest.
enum class Style { Heading, Feature, Greeting, Signature };
struct Span { LONG start, end; Style style; };

std::wstring ReleaseText(const ReleaseNotes& notes, std::vector<Span>* spans = nullptr, bool welcome = false)
{
    std::wstring result;
    const auto section = [&](const std::wstring& text, Style style) {
        if (!result.empty()) result += spans ? L"\r" : style == Style::Signature ? L"\r\n" : L"\r\n\r\n";
        const auto start = static_cast<LONG>(result.size());
        result += text;
        if (spans) spans->push_back({start, static_cast<LONG>(result.size()), style});
    };
    const auto count = std::min(notes.features.size(), notes.entries.size());
    if (count && !welcome) section(L"What\u2019s new", Style::Heading);
    for (size_t i = 0; i < notes.entries.size(); ++i)
    {
        if (count && i == count) section(L"Improvements", Style::Heading);
        if (!result.empty()) result += spans ? L"\r" : L"\r\n\r\n";
        result += spans ? L"\u2022\t" : L"\u2022  ";
        const auto& note = notes.entries[i];
        if (spans && i < count && !notes.features[i].empty())
        {
            const auto pos = note.find(notes.features[i]);
            if (pos != std::wstring::npos)
            {
                const auto start = static_cast<LONG>(result.size() + pos);
                spans->push_back({start, start + static_cast<LONG>(notes.features[i].size()), Style::Feature});
            }
        }
        result += note;
    }
    if (!notes.greeting.empty()) section(notes.greeting, Style::Greeting);
    if (!notes.signature.empty()) section(notes.signature, Style::Signature);
    return result;
}

void SetupReader(State& s)
{
    auto reader = s.reader;
    SetWindowTheme(reader, s.palette.light ? L"Explorer" : L"DarkMode_Explorer", nullptr);
    SendMessageW(reader, EM_SETBKGNDCOLOR, 0, s.palette.pageBackground);
    SendMessageW(reader, EM_SETEVENTMASK, 0, ENM_REQUESTRESIZE);
    std::vector<Span> spans;
    const auto text = ReleaseText(s.release, &spans, s.welcome);
    SendMessageW(reader, EM_EXLIMITTEXT, 0, static_cast<LPARAM>(text.size()+1));
    SetWindowTextW(reader, text.c_str());
    CHARFORMAT2W font{sizeof(font)};
    font.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR;
    wcscpy_s(font.szFaceName, L"Segoe UI");
    font.yHeight = 225;
    font.crTextColor = s.palette.textPrimary;
    SendMessageW(reader, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&font));
    SendMessageW(reader, EM_SETSEL, 0, -1);
    PARAFORMAT2 paragraph{sizeof(paragraph)};
    paragraph.dwMask = PFM_OFFSET | PFM_TABSTOPS | PFM_SPACEAFTER;
    paragraph.dxOffset = paragraph.rgxTabs[0] = 330;
    paragraph.cTabCount = 1;
    paragraph.dySpaceAfter = 195;
    SendMessageW(reader, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&paragraph));
    for (const auto& span : spans)
    {
        SendMessageW(reader, EM_SETSEL, span.start, span.end);
        const bool signedLine = span.style == Style::Greeting || span.style == Style::Signature;
        CHARFORMAT2W style{sizeof(style)};
        style.dwMask = CFM_BOLD | CFM_ITALIC | CFM_SIZE | CFM_COLOR;
        style.dwEffects = signedLine ? CFE_ITALIC : CFE_BOLD;
        style.crTextColor = signedLine ? s.palette.textSecondary : s.palette.textPrimary;
        style.yHeight = signedLine ? 210 : span.style == Style::Heading ? 255 : 225;
        SendMessageW(reader, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&style));
        if (span.style == Style::Feature) continue;
        PARAFORMAT2 line{sizeof(line)};
        line.dwMask = PFM_OFFSET | PFM_ALIGNMENT | PFM_RIGHTINDENT | PFM_SPACEAFTER | PFM_SPACEBEFORE;
        line.wAlignment = signedLine ? PFA_RIGHT : PFA_LEFT;
        line.dxRightIndent = signedLine ? 75 : 0;
        line.dySpaceBefore = span.start && span.style != Style::Signature ? 65 : 0;
        line.dySpaceAfter = signedLine ? 0 : 130;
        SendMessageW(reader, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&line));
    }
    SendMessageW(reader, EM_SETSEL, 0, 0);
    SendMessageW(reader, WM_VSCROLL, SB_TOP, 0);
}

constexpr int CornerDiameterDip = 22;

void Layout(HWND dialog, State& s, RECT anchor)
{
    const auto dp = [&](int n){ return s.Dip(n); };
    const auto font = [&](HFONT& handle, int size, int weight) {
        if (handle) DeleteObject(handle);
        handle = CreateFontW(-dp(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    };
    font(s.title, 25, FW_SEMIBOLD);
    font(s.body, 15, FW_NORMAL);
    font(s.label, 15, FW_SEMIBOLD);
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT work = monitor.rcWork;
    s.width = std::min(dp(s.reader ? 696 : 548), static_cast<int>(work.right-work.left)-dp(16));
    const int available = work.bottom-work.top-dp(16);
    s.rows.clear();
    if (s.reader)
    {
        const int width = s.width-dp(56);
        const int limit = std::max(dp(40), std::min(dp(520), available-dp(204)));
        SetWindowPos(s.reader,nullptr,dp(28),dp(108),width,limit,SWP_NOZORDER|SWP_NOACTIVATE);
        SendMessageW(s.reader, EM_REQUESTRESIZE, 0, 0);
        const int bodyHeight = s.requestedHeight > 0
            ? std::min(limit, std::max(dp(48), s.requestedHeight+dp(4))) : limit;
        SetWindowPos(s.reader,nullptr,dp(28),dp(108),width,bodyHeight,SWP_NOZORDER|SWP_NOACTIVATE);
        s.height = dp(204)+bodyHeight;
        SetWindowPos(GetDlgItem(dialog,IDC_RELEASE_COPY),nullptr,dp(28),s.height-dp(62),dp(116),dp(40),SWP_NOZORDER);
    }
    else
    {
        HDC dc = GetDC(dialog);
        const auto old = SelectObject(dc, s.body);
        int y = dp(110);
        for (const auto& note : s.notes)
        {
            RECT row { dp(52), y, s.width-dp(30), y };
            const int lines = DrawTextW(dc, note.c_str(), -1, &row, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
            const int bottom = y + std::min(lines, dp(68));
            if (!s.rows.empty() && bottom+dp(94) > available) break;
            s.rows.push_back({dp(52), y, s.width-dp(30), bottom});
            y = bottom+dp(18);
        }
        SelectObject(dc, old);
        ReleaseDC(dialog, dc);
        s.height = y+dp(76);
    }
    const int x = std::clamp(static_cast<int>((anchor.left+anchor.right-s.width)/2),
        static_cast<int>(work.left), std::max<int>(work.left, work.right-s.width));
    const int top = std::clamp(static_cast<int>((anchor.top+anchor.bottom-s.height)/2),
        static_cast<int>(work.top), std::max<int>(work.top, work.bottom-s.height));
    SetWindowPos(dialog, nullptr, x, top, s.width, s.height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // Clip the borderless window itself, including the background outside
    // the painted outline. Windows takes ownership only on success.
    const int diameter = dp(CornerDiameterDip);
    HRGN shape = CreateRoundRectRgn(0, 0, s.width + 1, s.height + 1, diameter, diameter);
    if (shape && !SetWindowRgn(dialog, shape, FALSE)) DeleteObject(shape);
    SetWindowPos(GetDlgItem(dialog, IDCANCEL), nullptr, s.width-dp(58), dp(13), dp(44), dp(44), SWP_NOZORDER);
    SetWindowPos(GetDlgItem(dialog, IDOK), nullptr, s.width-dp(152), s.height-dp(62), dp(124), dp(40), SWP_NOZORDER);
    InvalidateRect(dialog, nullptr, TRUE);
}

void Text(HDC dc, RECT r, HFONT font, COLORREF color, const std::wstring& text, UINT flags)
{
    const auto old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void Paint(HDC dc, const State& s)
{
    const auto dp = [&](int n){ return s.Dip(n); };
    const auto& p = s.palette;
    const auto fill = [&](RECT r, COLORREF color){
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    };
    fill({0,0,s.width,s.height}, p.pageBackground);
    const auto pen = CreatePen(PS_SOLID, 1, p.border);
    const auto oldPen = SelectObject(dc, pen);
    const auto oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, 0, 0, s.width, s.height, dp(CornerDiameterDip), dp(CornerDiameterDip));
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    Text(dc, {dp(28),dp(16),s.width-dp(62),dp(54)}, s.title, p.textPrimary,
        s.welcome ? L"What\u2019s new" : L"Release notes", DT_SINGLELINE | DT_VCENTER);
    Text(dc, {dp(28),dp(53),s.width-dp(26),dp(78)}, s.body, p.textSecondary,
        !s.welcome ? L"Version " + s.version + (s.installed ? L"   \u00b7   Installed" : L"   \u00b7   Update available")
                 : L"Rex's Toolkit was updated to version " + s.version + L".",
        DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    fill({dp(28), dp(91), s.width-dp(28), dp(91)+1}, p.border);
    for (size_t i = 0; i < s.rows.size(); ++i)
    {
        const auto& r = s.rows[i];
        const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
        const auto stroke = SelectObject(dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(dc, ui::BlendColor(p.accent, p.textPrimary, p.light ? 12 : 36));
        Ellipse(dc, dp(30), r.top+dp(7), dp(37), r.top+dp(14));
        SelectObject(dc, stroke);
        SelectObject(dc, brush);
        Text(dc, r, s.body, p.textPrimary, s.notes[i], DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
    }
    fill({dp(28),s.height-dp(81),s.width-dp(28),s.height-dp(81)+1}, p.border);
}

INT_PTR CALLBACK DialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<State*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG)
    {
        state = reinterpret_cast<State*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->reader = GetDlgItem(dialog, IDC_RELEASE_BODY);
        if (!state->reader) state->welcome = true;
        if (state->reader)
        {
            SetupReader(*state);
            HWND copy = GetDlgItem(dialog, IDC_RELEASE_COPY);
            if (state->copy) ui::TrackDialogButton(copy, state->hovered);
            else ShowWindow(copy, SW_HIDE);
        }
        SetWindowTextW(dialog, ((state->welcome ? L"What\u2019s new in Rex's Toolkit " : L"Release notes for Rex's Toolkit ") + state->version).c_str());
        state->dpi = GetDpiForWindow(GetParent(dialog));
        if (!state->dpi) state->dpi = 96;
        for (const int id : { IDOK, IDCANCEL })
            ui::TrackDialogButton(GetDlgItem(dialog, id), state->hovered);
        SendMessageW(dialog, DM_SETDEFID, IDOK, 0);
        RECT anchor {};
        GetWindowRect(GetParent(dialog), &anchor);
        Layout(dialog, *state, anchor);
        const BOOL dark = !state->palette.light;
        DwmSetWindowAttribute(dialog, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        SetFocus(GetDlgItem(dialog, IDOK));
        return FALSE;
    }
    if (!state) return FALSE;
    auto& s = *state;
    switch (message)
    {
    case WM_ERASEBKGND: return TRUE;
    case WM_NOTIFY:
        if (s.reader && reinterpret_cast<NMHDR*>(lParam)->idFrom == IDC_RELEASE_BODY &&
            reinterpret_cast<NMHDR*>(lParam)->code == EN_REQUESTRESIZE)
        {
            const RECT& r = reinterpret_cast<REQRESIZE*>(lParam)->rc;
            s.requestedHeight = r.bottom-r.top;
            return TRUE;
        }
        return FALSE;
    case WM_MOUSEWHEEL:
    {
        if (!s.reader) return FALSE;
        // The Close button initially has focus. Scroll the notes without
        // forwarding WM_MOUSEWHEEL back down the parent chain.
        s.wheelDelta += GET_WHEEL_DELTA_WPARAM(wParam);
        const int steps = s.wheelDelta / WHEEL_DELTA;
        s.wheelDelta %= WHEEL_DELTA;
        if (!steps) return TRUE;
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (lines == WHEEL_PAGESCROLL)
            SendMessageW(s.reader, WM_VSCROLL, steps > 0 ? SB_PAGEUP : SB_PAGEDOWN, 0);
        else
            SendMessageW(s.reader, EM_LINESCROLL, 0, -steps * static_cast<int>(lines));
        return TRUE;
    }
    case WM_PAINT:
    {
        PAINTSTRUCT ps {};
        const auto dc = BeginPaint(dialog, &ps);
        Paint(dc, s);
        EndPaint(dialog, &ps);
        return TRUE;
    }
    case WM_PRINTCLIENT:
        Paint(reinterpret_cast<HDC>(wParam), s);
        return TRUE;
    case WM_DRAWITEM:
    {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (!item || item->CtlType != ODT_BUTTON) return FALSE;
        SetDCBrushColor(item->hDC, s.palette.pageBackground);
        FillRect(item->hDC, &item->rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        const bool hot = item->hwndItem == s.hovered;
        if (item->CtlID == IDCANCEL)
            Text(item->hDC, item->rcItem, s.title, hot ? s.palette.textPrimary : s.palette.textSecondary,
                L"\u00D7", DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        else
            ui::PaintButton(item->hDC, item->rcItem,
                item->CtlID==IDC_RELEASE_COPY ? (s.copied ? L"Copied" : L"Copy all") : s.welcome ? L"Got it" : L"Close",
                s.label, s.dpi, s.palette,
                { hot, (item->itemState & ODS_SELECTED) != 0 },
                { item->CtlID==IDC_RELEASE_COPY ? ui::ButtonRole::Neutral : ui::ButtonRole::Primary });
        if ((item->itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS)
        {
            auto r = item->rcItem;
            InflateRect(&r, -s.Dip(4), -s.Dip(4));
            DrawFocusRect(item->hDC, &r);
        }
        return TRUE;
    }
    case WM_DPICHANGED:
        s.dpi = HIWORD(wParam);
        Layout(dialog, s, *reinterpret_cast<RECT*>(lParam));
        return TRUE;
    case WM_LBUTTONDOWN:
        if (GET_Y_LPARAM(lParam) < s.Dip(90))
            SendMessageW(dialog, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam)==IDC_RELEASE_COPY && s.copy)
        {
            s.copied = s.copy(dialog,ReleaseText(s.release));
            if (!s.copied) MessageBoxW(dialog,L"Could not access the clipboard.",L"Release notes",MB_ICONWARNING);
            InvalidateRect(GetDlgItem(dialog,IDC_RELEASE_COPY),nullptr,FALSE);
            return TRUE;
        }
        if (LOWORD(wParam) != IDOK && LOWORD(wParam) != IDCANCEL) return FALSE;
        [[fallthrough]];
    case WM_CLOSE:
        EndDialog(dialog, IDOK);
        return TRUE;
    }
    return FALSE;
}
}

std::wstring PlainReleaseNotes(const ReleaseNotes& notes)
{
    return ReleaseText(notes);
}

static bool ShowReader(HWND owner, HINSTANCE instance, State& state)
{
    const auto library = LoadLibraryExW(L"Msftedit.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) return false;
    const auto result = DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_RELEASE_NOTES),owner,DialogProc,
        reinterpret_cast<LPARAM>(&state));
    FreeLibrary(library);
    return result == IDOK;
}

bool ShowReleaseNotes(HWND owner, HINSTANCE instance, const ui::Palette& palette,
    const std::wstring& version, bool installed, const ReleaseNotes& notes,
    bool (*copy)(HWND, const std::wstring&))
{
    State state;
    state.palette=palette;
    state.version=version;
    state.installed=installed;
    state.release=notes;
    state.copy=copy;
    return ShowReader(owner,instance,state);
}

static bool PrepareWelcome(State& state, const std::string& manifest, const std::wstring& previous)
{
    const auto& installed = state.version;
    if (!IsUpgrade(previous, installed)) return false;
    auto result = UpdateChecker::EvaluateManifest(installed, manifest);
    if (result.latestVersion != installed || result.releaseNotes.entries.empty()) return false;
    const auto& notes = result.releaseNotes;
    if (notes.features.empty() && notes.greeting.empty() && notes.signature.empty()) return false;
    state.release = std::move(result.releaseNotes);
    state.welcome = true;
    return true;
}

bool ShowWhatsNew(HWND owner, HINSTANCE instance, const ui::Palette& palette,
    const std::wstring& previous, const std::wstring& installed)
{
    State state;
    state.palette = palette;
    state.version = installed;
    const auto manifest = BundledManifest(instance);
    if (PrepareWelcome(state, manifest, previous) && ShowReader(owner, instance, state)) return true;
    state.notes = Highlights(manifest, previous, installed);
    if (state.notes.empty())
        state.notes.push_back(L"The update is complete. Your settings and saved work are ready to use.");
    return DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_WHATS_NEW), owner, DialogProc,
        reinterpret_cast<LPARAM>(&state)) == IDOK;
}
}
