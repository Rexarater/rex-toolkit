// Exercise the real modal window before it becomes visible, without touching app settings.
#include "../src/WhatsNew.cpp"
#include "AppConstants.h"
#include <gdiplus.h>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace
{
using namespace rex::updates;
bool passed = true;
int scenario = 0;
bool preview = false;
std::wstring copiedText;

void Check(bool ok, const char* message)
{
    if (!ok) { std::cerr << message << '\n'; passed = false; }
}

void DrawPreview(HWND dialog, State& s)
{
    HDC screen = GetDC(dialog);
    HDC dc = CreateCompatibleDC(screen);
    auto bitmap = CreateCompatibleBitmap(screen, s.width, s.height);
    const auto old = SelectObject(dc, bitmap);
    // Mirror the clipping Windows applies to the real popup, including its outer corners.
    RECT canvas{0, 0, s.width, s.height};
    FillRect(dc, &canvas, GetSysColorBrush(s.palette.light ? COLOR_WINDOWTEXT : COLOR_WINDOW));
    HRGN shape = CreateRectRgn(0, 0, 0, 0);
    if (GetWindowRgn(dialog, shape) != ERROR) SelectClipRgn(dc, shape);
    DeleteObject(shape);
    Paint(dc, s);
    if (s.reader)
    {
        RECT bounds {};
        GetWindowRect(s.reader, &bounds);
        MapWindowPoints(HWND_DESKTOP, dialog, reinterpret_cast<POINT*>(&bounds), 2);
        SaveDC(dc);
        SetViewportOrgEx(dc, bounds.left, bounds.top, nullptr);
        IntersectClipRect(dc, 0, 0, bounds.right-bounds.left, bounds.bottom-bounds.top);
        SendMessageW(s.reader, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
        RestoreDC(dc, -1);
    }
    for (int id : { IDOK, IDCANCEL, IDC_RELEASE_COPY })
    {
        HWND button = GetDlgItem(dialog, id);
        if (!button || !(GetWindowLongW(button,GWL_STYLE) & WS_VISIBLE)) continue;
        RECT bounds {};
        GetWindowRect(button, &bounds);
        MapWindowPoints(HWND_DESKTOP, dialog, reinterpret_cast<POINT*>(&bounds), 2);
        SetViewportOrgEx(dc, bounds.left, bounds.top, nullptr);
        DRAWITEMSTRUCT item {};
        item.CtlType = ODT_BUTTON;
        item.CtlID = id;
        item.hwndItem = button;
        item.hDC = dc;
        GetClientRect(button, &item.rcItem);
        DialogProc(dialog, WM_DRAWITEM, id, reinterpret_cast<LPARAM>(&item));
    }
    SelectObject(dc, old);
    const CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    {
        Gdiplus::Bitmap image(bitmap, nullptr);
        const auto path = s.reader && s.welcome ? (s.palette.light ? L"holiday-light.png" : L"holiday.png")
                          : s.reader ? (s.palette.light ? L"release-light.png" : L"release.png")
                                   : (s.palette.light ? L"whats-new-light.png" : L"whats-new.png");
        Check(image.Save(path, &png, nullptr)==Gdiplus::Ok, "Save preview");
    }
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(dialog, screen);
}

INT_PTR CALLBACK TestDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto result = DialogProc(dialog, message, wParam, lParam);
    if (message != WM_INITDIALOG) return result;
    auto& s = *reinterpret_cast<State*>(lParam);
    for (UINT dpi : {96u, 144u, 192u})
    {
        s.dpi = dpi;
        Layout(dialog, s, {0,0,1000,800});
        RECT client {};
        GetClientRect(dialog, &client);
        Check(client.right == s.width && client.bottom == s.height, "Popup must have no native title bar");
        HRGN shape = CreateRectRgn(0, 0, 0, 0);
        Check(GetWindowRgn(dialog, shape) == COMPLEXREGION, "Popup must clip its actual window");
        for (int x : {0, s.width-1})
            for (int y : {0, s.height-1})
                Check(!PtInRegion(shape, x, y), "No background outside the rounded corners");
        Check(PtInRegion(shape, s.width/2, 0) && PtInRegion(shape, s.width/2, s.height-1) &&
              PtInRegion(shape, 0, s.height/2) && PtInRegion(shape, s.width-1, s.height/2),
              "Resizing must preserve the full straight edges");
        DeleteObject(shape);
        if (s.reader)
        {
            RECT body {}, footer {};
            GetWindowRect(s.reader, &body);
            GetWindowRect(GetDlgItem(dialog, IDC_RELEASE_COPY), &footer);
            Check(body.bottom < footer.top && body.top < body.bottom, "Notes leave room for copy button");
            Check(GetWindowLongW(s.reader, GWL_STYLE) & ES_READONLY, "Selectable read-only text");
            Check(s.requestedHeight > 0, "Measure wrapped release notes");
            if (s.welcome)
            {
                Check(!(GetWindowLongW(GetDlgItem(dialog, IDC_RELEASE_COPY), GWL_STYLE) & WS_VISIBLE),
                    "Welcome dialog has only one footer action");
                std::vector<Span> spans;
                ReleaseText(s.release, &spans, true);
                for (const auto& span : spans)
                {
                    SendMessageW(s.reader, EM_SETSEL, span.start, span.end);
                    CHARFORMAT2W style{sizeof(style)};
                    SendMessageW(s.reader, EM_GETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&style));
                    if (span.style == Style::Greeting || span.style == Style::Signature)
                    {
                        PARAFORMAT2 line{sizeof(line)};
                        SendMessageW(s.reader, EM_GETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&line));
                        Check(line.wAlignment == PFA_RIGHT && (style.dwEffects & CFE_ITALIC) &&
                            style.crTextColor == s.palette.textSecondary && style.yHeight < 225,
                            "Small, muted, italic sign-off aligned at the right");
                    }
                    else Check(style.dwEffects & CFE_BOLD, "Emphasize section and feature names");
                }
                SendMessageW(s.reader, EM_SETSEL, 0, 0);
                SendMessageW(s.reader, WM_VSCROLL, SB_TOP, 0);
            }
            if (scenario == 2)
            {
                Check(s.requestedHeight > body.bottom-body.top, "Long notes can scroll");
                UINT lines = 3;
                SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
                SendMessageW(dialog, WM_MOUSEWHEEL, MAKEWPARAM(0,-WHEEL_DELTA), 0);
                Check(!lines || SendMessageW(s.reader, EM_GETFIRSTVISIBLELINE, 0, 0) > 0, "Wheel scrolls long notes");
            }
            if (preview && dpi == 96 && scenario < 2) DrawPreview(dialog, s);
            continue;
        }
        Check(!s.rows.empty() && s.rows.size() <= MaxNotes, "Visible, bounded notes");
        int bottom = 0;
        for (auto row : s.rows)
        {
            Check(row.top > bottom && row.right < client.right && row.bottom > row.top, "Separate note rows");
            bottom = row.bottom;
        }
        for (const int id : {IDOK, IDCANCEL})
        {
            HWND button = GetDlgItem(dialog, id);
            RECT r {};
            GetWindowRect(button, &r);
            MapWindowPoints(HWND_DESKTOP, dialog, reinterpret_cast<POINT*>(&r), 2);
            Check((GetWindowLongW(button,GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW, "Themed button");
            Check(r.left >= 0 && r.top >= 0 && r.right <= client.right && r.bottom <= client.bottom, "Button bounds");
            Check(id == IDOK ? r.top > bottom : r.bottom < s.rows.front().top, "Button clear of notes");
        }
        if (preview && dpi == 96 && scenario < 2) DrawPreview(dialog, s);
    }
    if (s.reader && s.copy)
    {
        copiedText.clear();
        SendMessageW(GetDlgItem(dialog, IDC_RELEASE_COPY), BM_CLICK, 0, 0);
        Check(s.copied && copiedText.find(s.release.entries.back()) != std::wstring::npos &&
            copiedText == PlainReleaseNotes(s.release), "Copy includes all notes");
    }
    if (scenario == 2) SendMessageW(dialog, WM_CLOSE, 0, 0);
    else SendMessageW(GetDlgItem(dialog, scenario == 0 ? IDOK : IDCANCEL), BM_CLICK, 0, 0);
    return result;
}
}

int main(int argc, char** argv)
{
    preview = argc == 2 && std::string(argv[1]) == "--preview";
    Check(!IsUpgrade(L"", L"1.0.0") && !IsUpgrade(L"invalid", L"1.0.0"), "No fresh or invalid profile prompt");
    Check(!IsUpgrade(L"1.0.0", L"1.0.0") && !IsUpgrade(L"1.1.0", L"1.0.0"), "No repeated prompt or rollback prompt");
    Check(IsUpgrade(L"0.9.0", L"0.10.0") && IsUpgrade(L"0.9.0", L"0.9.1"), "Compare versions numerically");
    const std::string data = R"({
        "latestVersion":"1.0.0", "releaseNotes":["normal notes"],
        "highlights.1.1.0":["future"], "highlights.0.7.0":["old"],
        "highlights.0.9.0":["earlier","same"], "highlights.1.0.0":["new","same","  ","last","extra"]
    })";
    Check(Highlights(data, L"0.7.0", L"1.0.0") == Notes{L"new", L"earlier", L"same", L"last"},
        "Include skipped releases once, newest first");
    Check(Highlights(data,L"0.9.0",L"1.0.0") == Notes{L"new",L"same",L"last",L"extra"}, "Exclude seen notes");
    Check(Highlights(data,L"0.9.0",L"0.9.1").empty() && Highlights("bad",L"1.0.0",L"2.0.0").empty(), "No unrelated notes");
    Check(Highlights(R"({"latestVersion":"1.0.0","releaseNotes":[" Hello\u0021 ",35,"Hello!"]})",L"0.9.0",L"1.0.0")
        == Notes{L"Hello!"}, "Fall back to matching release notes and normalize whitespace");
    auto instance = GetModuleHandleW(nullptr);
    const auto bundled = BundledManifest(instance);
    const auto manifest = nlohmann::json::parse(bundled, nullptr, false);
    Check(manifest.is_object() && manifest.contains("latestVersion") && manifest["latestVersion"].is_string() &&
        Wide(manifest["latestVersion"].get<std::string>()) == APP_VERSION, "Release manifest and executable versions must agree");
    auto notes = Highlights(bundled, L"0.0.0", APP_VERSION);
    Check(!notes.empty(), "Bundle notes for the installed version");
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "docs/holiday-release-2026.json");
    auto draft = nlohmann::json::parse(file, nullptr, false);
    if (!draft.is_object()) return 1;
    draft["latestVersion"] = "0.10.0";
    draft["sha256"] = std::string(64, 'a');
    draft["downloadUrl"] = "https://github.com/Rexarater/rex-toolkit/releases/download/v0.10.0/RexsToolkit_v0.10.0.zip";
    const auto upcoming = draft.dump();
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
    auto library = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Check(library != nullptr, "Load Windows RichEdit");
    for (scenario = 0; scenario < 3; ++scenario)
    {
        State s;
        s.version = APP_VERSION;
        s.notes = notes;
        s.palette.pageBackground = RGB(12,12,13);
        s.palette.accent = RGB(255,12,12);
        s.palette.accentSoft = RGB(143,11,11);
        s.palette.border = RGB(64,64,64);
        s.palette.textSecondary = RGB(188,188,188);
        if (scenario == 1)
        {
            s.palette.light = true;
            s.palette.pageBackground = RGB(245,247,251);
            s.palette.buttonBackground = RGB(255,255,255);
            s.palette.accent = RGB(47,111,214);
            s.palette.accentSoft = RGB(215,229,252);
            s.palette.textPrimary = RGB(31,41,55);
            s.palette.textSecondary = RGB(92,105,124);
            s.palette.border = RGB(211,219,232);
        }
        if (scenario == 2) s.notes.assign(4, std::wstring(150,L'W'));
        Check(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_WHATS_NEW),nullptr,TestDialog,
            reinterpret_cast<LPARAM>(&s)) == IDOK, "Got it, Close and window dismissal all acknowledge the release");
        State details;
        details.version = APP_VERSION;
        details.palette = s.palette;
        details.installed = scenario != 1;
        details.release = UpdateChecker::EvaluateManifest(APP_VERSION, bundled).releaseNotes;
        if (scenario == 1)
        {
            details.version = L"0.10.0";
            auto available = UpdateChecker::EvaluateManifest(L"0.9.0", upcoming);
            Check(available.status == UpdateCheckStatus::UpdateAvailable, "Formatted notes preserve update detection");
            details.release = std::move(available.releaseNotes);
        }
        if (scenario == 2)
        {
            details.release.entries.assign(60, L"Another improvement");
            details.release.entries.push_back(L"Last entry");
        }
        details.copy = [](HWND, const std::wstring& text) { copiedText = text; return true; };
        Check(!details.release.entries.empty() && DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_RELEASE_NOTES),
            nullptr,TestDialog,reinterpret_cast<LPARAM>(&details)) == IDOK, "Full release notes dialog");
        if (scenario < 2)
        {
            State holiday;
            holiday.version = L"0.10.0";
            holiday.palette = s.palette;
            Check(!PrepareWelcome(holiday, upcoming, holiday.version), "No repeat greeting");
            Check(PrepareWelcome(holiday, upcoming, L"0.9.0"), "Welcome reads the matching release");
            const auto plain = PlainReleaseNotes(holiday.release);
            Check(holiday.release.entries.size() == 7 && holiday.release.features.size() == 2 &&
                plain.find(L"Improvements") != std::wstring::npos &&
                plain.find(L"Happy Holidays\r\n- Rex") != std::wstring::npos, "Full holiday changelog");
            Check(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_RELEASE_NOTES),nullptr,TestDialog,
                reinterpret_cast<LPARAM>(&holiday)) == IDOK, "Scrollable welcome dialog");
        }
    }
    if (library) FreeLibrary(library);
    Gdiplus::GdiplusShutdown(token);
    return passed ? 0 : 1;
}
