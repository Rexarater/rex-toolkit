// Host adapters for the settings workspace. All callbacks execute on the UI thread.
namespace
{
using namespace rex::settings;
std::wstring SettingsTime(long long stamp)
{
    std::tm local{};
    wchar_t text[64]{};
    time_t t=stamp;
    if (!stamp || localtime_s(&local,&t) || !wcsftime(text,64,L"%b %d, %Y  %H:%M",&local))
        return L"No successful check recorded";
    return text;
}

constexpr const wchar_t* noticeNames[] = {
    L"Security Center",L"Reminders",L"Media downloader",L"File Converter",L"Video Compressor",
    L"Smart File Transfer",L"Updates",L"Notifications",L"Notifications"};
constexpr const wchar_t* noticeTitles[] = {
    L"Security activity",L"Reminder due",L"Download complete",L"Conversion finished",L"Compression complete",
    L"Transfer complete",L"Update available",L"Test notification",L"Activity while you were away"};
constexpr const wchar_t* noticeStates[] = {L"Sent to Windows",L"Deferred",L"Disabled",L"Unavailable"};

void SettingsError(HWND parent,const std::wstring& message)
{
    MessageBoxW(parent,message.c_str(),L"Rex's Toolkit",MB_ICONWARNING|MB_OK);
}

bool SettingsConfirm(HWND parent,const std::wstring& message)
{
    return MessageBoxW(parent,message.c_str(),L"Rex's Toolkit",MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2)==IDYES;
}

INT_PTR CALLBACK SettingsTextProc(HWND window,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_INITDIALOG)
    {
        auto data=reinterpret_cast<const std::wstring*>(lp);
        SetWindowTextW(window,data[0].c_str());
        SetDlgItemTextW(window,101,data[1].c_str());
        SendDlgItemMessageW(window,101,EM_SETSEL,0,0);
        return TRUE;
    }
    if (msg==WM_CTLCOLORDLG || msg==WM_CTLCOLORSTATIC)
    {
        auto dc=reinterpret_cast<HDC>(wp);
        SetTextColor(dc,kTextPrimary);
        SetBkColor(dc,kPanelBackground);
        SetDCBrushColor(dc,kPanelBackground);
        return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
    }
    if (msg==WM_COMMAND)
    {
        if (LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL) { EndDialog(window,0); return TRUE; }
        if (LOWORD(wp)==102)
        {
            if (!SetClipboardUnicodeText(window,GetWindowTextString(GetDlgItem(window,101))))
                SettingsError(window,L"Could not access the clipboard.");
            else SetDlgItemTextW(window,102,L"Copied");
            return TRUE;
        }
    }
    return FALSE;
}

std::wstring SettingsNotices(const std::filesystem::path& root)
{
    std::wstring text =
        L"Media tools\r\n"
        L"yt-dlp  /  media downloads  /  https://github.com/yt-dlp/yt-dlp\r\n"
        L"FFmpeg  /  media processing  /  https://ffmpeg.org/\r\n"
        L"Essentia  /  music analysis  /  https://essentia.upf.edu/\r\n\r\n"
        L"Build dependencies\r\nlibdatachannel and OpenSSL  /  optional WebRTC transfer\r\n"
        L"https://github.com/paullouisageneau/libdatachannel  /  https://www.openssl.org/\r\n"
        L"nlohmann/json  /  JSON  /  https://github.com/nlohmann/json\r\n\r\n"
        L"Optional driver integration\r\nInterception  /  macro input  /  https://github.com/oblitum/Interception\r\n\r\n"
        L"External services and Windows components\r\nAniList  /  anime metadata  /  https://anilist.co/\r\n"
        L"Windows Imaging Component  /  built-in image codecs\r\n";
    text+=L"\r\nFiles in this installation\r\n";
    for (auto part:{L"yt-dlp.exe",L"ffmpeg.exe",L"ffprobe.exe",L"qjs.exe",
        L"essentia/essentia_streaming_extractor_music.exe",L"interception/install-interception.exe",
        L"equalizerapo/EqualizerAPO-x64-1.4.2.exe"})
    {
        std::error_code error;
        text+=std::wstring(part)+(std::filesystem::is_regular_file(root/L"tools"/part,error)?L"    Included\r\n":L"    Not found\r\n");
    }
    text+=L"Bundled setup files do not indicate that a driver is installed.\r\n";
    for (auto file:{L"THIRD_PARTY_LICENSES.md",L"tools/quickjs-ng-LICENSE.txt",L"tools/equalizerapo/licenses/GPL-2.0.txt",
        L"tools/interception/licenses/LGPL 3.0.txt"})
    {
        std::ifstream in(root/file,std::ios::binary);
        text+=L"\r\n"+std::wstring(file)+L"\r\n";
        if (!in) { text+=L"File unavailable in this installation.\r\n"; continue; }
        std::string line;
        while (std::getline(in,line) && text.size()<512000)
        {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            text+=rex::security::Wide(line)+L"\r\n";
        }
    }
    return text;
}
}

void ToolkitApp::ShowSettingsText(const std::wstring& title,const std::wstring& text)
{
    std::wstring data[]{title,text};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_SETTINGS_TEXT),hwnd_,
        SettingsTextProc,reinterpret_cast<LPARAM>(data))==-1) SettingsError(hwnd_,L"Could not open the preview.");
}

void ToolkitApp::ReadIntegrations()
{
    const auto exe=AppExecutablePath();
    wchar_t cmd[2048]{};
    DWORD bytes=sizeof(cmd);
    const auto status=RegGetValueW(HKEY_CURRENT_USER,kStartupRunKey,kStartupRunValueName,
        RRF_RT_REG_SZ,nullptr,cmd,&bytes);
    const auto expected=L"\""+exe.wstring()+L"\"";
    startupActive_=status==ERROR_SUCCESS && (!_wcsicmp(cmd,expected.c_str()) ||
        !_wcsicmp(cmd,(expected+L" --minimized-to-tray").c_str()));
    startupMismatch_=!startupActive_ && status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND;
    if (startupActive_) appSettings_.global.minimized = _wcsicmp(cmd,expected.c_str())!=0;
    explorerActive_=shellIntegrationService_.IsMediaEditorContextMenuEnabled(exe,explorerPartial_);
    if (currentPage_==Page::Settings && settingsSection_==SettingsSection::Windows)
        for (int i=0;i<2;++i) linkState_[i]=int(Shortcut(exe,i==0));
}

bool ToolkitApp::CommitSettings(const AppSettings& previous)
{
    if (!SaveAppSettings())
    {
        appSettings_=previous;
        SettingsError(hwnd_,L"Settings could not be saved. Check write access or reopen the app if another copy changed your settings.");
        return false;
    }
    auto& p=appSettings_.global;
    if (!p.automatic) { KillTimer(hwnd_,kUpdateRetryTimerId); updateRetryScheduled_=false; }
    if (!p.updates && !pendingUpdate_) updateNotificationVisible_=false;
    if (p.tray || minimizedToTray_)
    {
        AddTrayIcon();
        if (!trayIconVisible_ && p.tray) SettingsError(hwnd_,L"Windows could not show the tray icon. The window will remain available on the taskbar.");
    }
    else if (!securityBalloon_) RemoveTrayIcon();
    if (notificationHistory_.Waiting()) FlushNotices();
    return true;
}

bool ToolkitApp::ConfirmExit()
{
    if (!appSettings_.global.confirm) return true;
    auto blocker=UpdateRestartBlocker();
    if (!blocker && !pendingUpdate_ && !measuringStorage_) return true;
    return SettingsConfirm(hwnd_,std::wstring(blocker ? blocker : L"An update or storage operation is active.")+
        L"\n\nExiting now may interrupt work or discard unsaved changes. Exit anyway?");
}

std::wstring ToolkitApp::Diagnostics() const
{
    OSVERSIONINFOW info{sizeof(info)};
    using VersionFn=LONG(WINAPI*)(OSVERSIONINFOW*);
    auto version=reinterpret_cast<VersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    SYSTEM_INFO sys{};
    GetNativeSystemInfo(&sys);
    std::wostringstream out;
    out<<L"Rex's Toolkit "<<APP_VERSION<<L"  /  "<<APP_BUILD_DATE<<L"\r\n";
    if (version && version(&info)==0)
        out<<L"Windows NT "<<info.dwMajorVersion<<L"."<<info.dwMinorVersion<<L" build "<<info.dwBuildNumber<<L"\r\n";
    out<<L"System "<<(sys.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64 ? L"x64" :
        sys.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_ARM64 ? L"ARM64" : L"other")
        <<L"  /  "<<sizeof(void*)*8<<L"-bit application\r\n"
        <<L"Startup registration "<<(startupActive_?L"present":L"unconfirmed")
        <<L"\r\nExplorer registration "<<(explorerActive_?L"present":L"unconfirmed")
        <<L"\r\nGlobal shortcut "<<(shortcutActive_?L"registered":L"inactive")
        <<L"\r\nAutomatic update checks "<<(appSettings_.global.automatic?L"on":L"off")
        <<L"\r\nBeta tools "<<(appSettings_.betaFeaturesEnabled?L"on":L"off")
        <<L"\r\nJSON "<<NLOHMANN_JSON_VERSION_MAJOR<<L"."<<NLOHMANN_JSON_VERSION_MINOR<<L"."<<NLOHMANN_JSON_VERSION_PATCH;
    return out.str();
}

void ToolkitApp::OpenPreferences(SettingsSection section)
{
    FinishStudioHex(false);
    CloseDropdown();
    StopSmoothScroll();
    scrollOffsetY_=smoothScrollTargetOffsetY_=0;
    studioExpanded_=false;
    studioHotSample_=-1;
    settingsSection_=section;
    settingsFocus_=-1;
    if (currentPage_!=Page::Settings) SelectPage(Page::Settings);
    else ReadIntegrations();
    RecalculateLayout();
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::ToggleToolPreferences()
{
    StopSmoothScroll();
    scrollOffsetY_=smoothScrollTargetOffsetY_=0;
    equalizerSettingsOpen_=!equalizerSettingsOpen_;
    if (equalizerSettingsOpen_)
    {
        audioEngineState_=equalizerPage_.BackendState();
        databaseVersion_=equalizerPage_.HeadphoneDatabaseVersion();
    }
    settingsFocus_=-1;
    SetFocus(hwnd_);
    RecalculateLayout();
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::SyncSettingsButtons()
{
    while (settingsButtons_.size()>settingsItems_.size())
    {
        if (GetFocus()==settingsButtons_.back()) SetFocus(hwnd_);
        DestroyWindow(settingsButtons_.back());
        settingsButtons_.pop_back();
    }
    for (size_t i=0;i<settingsItems_.size();++i)
    {
        const auto& item=settingsItems_[i];
        if (i==settingsButtons_.size())
        {
            auto b=rex::settings::CreateSettingsButton(hwnd_,instance_,12000+i);
            if (!b) return;
            settingsButtons_.push_back(b);
        }
        HWND b=settingsButtons_[i];
        const auto& r=item.bounds;
        // The host paints and handles input. Expose the toggle state to Windows.
        const LONG_PTR style=GetWindowLongPtrW(b,GWL_STYLE);
        const auto type=item.checked.has_value()?BS_CHECKBOX:BS_OWNERDRAW;
        if((style&BS_TYPEMASK)!=type) SetWindowLongPtrW(b,GWL_STYLE,(style&~BS_TYPEMASK)|type);
        if(item.checked && (SendMessageW(b,BM_GETCHECK,0,0)==BST_CHECKED)!=*item.checked)
            SendMessageW(b,BM_SETCHECK,*item.checked?BST_CHECKED:BST_UNCHECKED,0);
        SetWindowTextIfChanged(b,item.name);
        EnableWindowIfChanged(b,item.enabled);
        RECT previous{};
        if (!ChildWindowRectInParent(b,previous) || !EqualRect(&previous,&r))
            SetWindowPos(b,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
                SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOREDRAW|SWP_NOCOPYBITS|SWP_SHOWWINDOW);
    }
}

void ToolkitApp::ChooseSetting(int index)
{
    auto change=std::move(settingsChoice_);
    CloseDropdown();
    if (change) change(index);
    RecalculateLayout();
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::ScrollSettingChoices(int first)
{
    dropdownFirst_=std::clamp(first,0,int(dropdownLabels_.size())-dropdownRows_);
    hoverDropdownIndex_=-1;
    InvalidateRect(hwnd_,&dropdownRect_,FALSE);
}

bool ToolkitApp::SettingsKey(WPARAM key)
{
    if (activeDropdown_==DropdownKind::SettingsChoice)
    {
        int index=hoverDropdownIndex_>=0 ? hoverDropdownIndex_ : dropdownSelectedValue_;
        const int last=int(dropdownLabels_.size())-1;
        switch (key)
        {
        case VK_ESCAPE: CloseDropdown(); return true;
        case VK_TAB: CloseDropdown(); return SettingsKey(key);
        case VK_RETURN: case VK_SPACE: ChooseSetting(index); return true;
        case VK_UP: --index; break;
        case VK_DOWN: ++index; break;
        case VK_HOME: index=0; break;
        case VK_END: index=last; break;
        case VK_PRIOR: index-=dropdownRows_; break;
        case VK_NEXT: index+=dropdownRows_; break;
        default: return false;
        }
        index=std::clamp(index,0,last);
        ScrollSettingChoices(std::clamp(dropdownFirst_,index-dropdownRows_+1,index));
        hoverDropdownIndex_=index;
        return true;
    }
    if((key==VK_LEFT || key==VK_RIGHT) && settingsFocus_>=0 && settingsFocus_<int(settingsItems_.size()))
    {
        auto adjust=settingsItems_[settingsFocus_].adjust;
        if(adjust) {adjust(key==VK_LEFT?-1:1);return true;}
    }
    if (settingsItems_.empty() || activeDropdown_!=DropdownKind::None) return false;
    if(key==VK_ESCAPE && studioExpanded_) { ExpandStudio(false); return true; }
    if (key==VK_ESCAPE && equalizerSettingsOpen_) { ToggleToolPreferences(); return true; }
    if (key==VK_TAB || key==VK_DOWN || key==VK_UP)
    {
        const int n=int(settingsItems_.size());
        const int delta=key==VK_UP || (key==VK_TAB && GetKeyState(VK_SHIFT)<0) ? -1 : 1;
        if (settingsFocus_<0 && delta<0) settingsFocus_=0;
        for (int i=0;i<n;++i)
        {
            settingsFocus_=(settingsFocus_+n+delta)%n;
            if (settingsItems_[settingsFocus_].enabled) break;
        }
        auto rect=settingsItems_[settingsFocus_].bounds;
        const int low=contentRect_.bottom-Dips(6);
        const int high=(settingsItems_[settingsFocus_].scrolls?studioBodyTop_:contentRect_.top)+Dips(4);
        if (rect.bottom>low || rect.top<high)
            ScrollToOffset(scrollOffsetY_+(rect.bottom>low ? rect.bottom-low : rect.top-high),false);
        if (settingsFocus_>=0 && settingsFocus_<int(settingsButtons_.size())) SetFocus(settingsButtons_[settingsFocus_]);
        InvalidateRect(hwnd_,nullptr,FALSE);
        return true;
    }
    if ((key==VK_RETURN || key==VK_SPACE) && settingsFocus_>=0 && settingsFocus_<int(settingsItems_.size()))
    {
        auto item=settingsItems_[settingsFocus_];
        if (item.enabled) item.activate();
        return true;
    }
    return false;
}

bool ToolkitApp::Notify(Source source,const std::wstring& title,const std::wstring& body,bool urgent)
{
    const auto& p=appSettings_.global;
    const auto index=size_t(source);
    auto record=[&](Delivery state)
    {
        notificationHistory_.Add(source,CurrentEpochSeconds(),state);
        if (currentPage_==Page::Settings && settingsSection_==SettingsSection::Notifications)
            InvalidateRect(hwnd_,nullptr,FALSE);
        return state==Delivery::Queued;
    };
    if (!p.Enabled(source)) return record(Delivery::Disabled);
    QUERY_USER_NOTIFICATION_STATE state{};
    bool suppressed=SUCCEEDED(SHQueryUserNotificationState(&state)) && state!=QUNS_ACCEPTS_NOTIFICATIONS &&
        state!=QUNS_RUNNING_D3D_FULL_SCREEN;
    const bool quiet=p.quiet || (source==Source::Security && securityPage_.PreferencesValue().gaming);
    if (suppressed || (quiet && !(urgent && p.urgent) && rex::security::FullscreenActive()))
    {
        if (!SetTimer(hwnd_,kSecurityDeferredTimer,5000,nullptr)) return record(Delivery::Failed);
        return record(Delivery::Deferred);
    }
    AddTrayIcon();
    NOTIFYICONDATAW icon{};
    icon.cbSize=sizeof(icon);
    icon.hWnd=hwnd_;
    icon.uID=kTrayIconId;
    icon.uFlags=NIF_INFO;
    icon.dwInfoFlags=(urgent ? NIIF_WARNING : NIIF_INFO) | NIIF_RESPECT_QUIET_TIME;
    if (!p.sounds || source==Source::Reminders) icon.dwInfoFlags|=NIIF_NOSOUND;
    const auto caption=title.empty() ? noticeTitles[index] : title.c_str();
    auto text=body.empty() ? std::wstring(L"Rex's Toolkit  /  ")+noticeNames[index] : body;
    wcsncpy_s(icon.szInfoTitle,caption,_TRUNCATE);
    wcsncpy_s(icon.szInfo,text.c_str(),_TRUNCATE);
    const bool submitted=trayIconVisible_ && Shell_NotifyIconW(NIM_MODIFY,&icon);
    if (submitted)
    {
        if (source==Source::Reminders && p.sounds && state==QUNS_ACCEPTS_NOTIFICATIONS)
            PlayReminderNotificationSound();
        balloonSource_=source;
        securityBalloon_=true;
        if (source==Source::Reminders && p.foreground && state==QUNS_ACCEPTS_NOTIFICATIONS &&
            !rex::security::FullscreenActive()) BringReminderWindowToFront();
    }
    else if (!minimizedToTray_ && !p.tray && !securityBalloon_) RemoveTrayIcon();
    return record(submitted ? Delivery::Queued : Delivery::Failed);
}

void ToolkitApp::FlushNotices()
{
    auto& history=notificationHistory_;
    if (!history.Waiting()) { KillTimer(hwnd_,kSecurityDeferredTimer); return; }
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state!=QUNS_ACCEPTS_NOTIFICATIONS) return;
    auto& p=appSettings_.global;
    if ((p.quiet || (history.pending[0] && securityPage_.PreferencesValue().gaming)) &&
        rex::security::FullscreenActive()) return;
    unsigned count=0;
    for (size_t i=0;i<history.pending.size();++i)
    {
        if (p.Enabled(Source(i))) count+=history.pending[i];
        else for (auto& n:history.recent)
            if (size_t(n.source)==i && n.status==Delivery::Deferred) n.status=Delivery::Disabled;
        history.pending[i]=0;
    }
    KillTimer(hwnd_,kSecurityDeferredTimer);
    if (!count) return;
    const bool sent=Notify(Source::Summary,L"Activity while you were away",
        std::to_wstring(count)+L" pending. Open notification history for details.");
    auto result=sent ? Delivery::Queued : history.recent.front().status;
    for (auto& n:history.recent) if (n.status==Delivery::Deferred) n.status=result;
}

void ToolkitApp::OpenNotice(Source source)
{
    constexpr ToolKind tools[]={ToolKind::Security,ToolKind::Reminders,ToolKind::MediaDownloader,
        ToolKind::FileConverter,ToolKind::VideoCompressor,ToolKind::SmartFileTransfer};
    if (size_t(source)<std::size(tools)) OpenTool(tools[size_t(source)]);
    else
    {
        notificationHistoryOpen_=true;
        OpenPreferences(source==Source::Updates ? SettingsSection::Updates : SettingsSection::Notifications);
    }
}

void ToolkitApp::ChangeOutputFolder(const std::filesystem::path& folder)
{
    const auto target=folder.empty() ? ExternalToolService::DefaultDownloadsFolder() : folder;
    if (!Writable(target))
    {
        SettingsError(hwnd_,L"Choose an available folder with write access. Your previous destination is unchanged.");
        return;
    }
    auto previous=appSettings_;
    appSettings_.defaultOutputFolder=folder;
    if (!CommitSettings(previous)) return;
    if (!videoCompressorCompressing_ && (videoCompressionOptions_.outputFolder.empty() ||
        videoCompressionOptions_.outputFolder==previous.defaultOutputFolder))
        videoCompressionOptions_.outputFolder=target;
    mediaDownloadOptions_.outputFolder=mediaDownloadJob_.outputFolder=target;
    SaveMediaDownloadSettings();
    UpdateMediaEditorPage();
}

void ToolkitApp::MeasureStorage(bool clean)
{
    if (measuringStorage_) return;
    const auto amount=clean ? removableSize_ : 0;
    if (clean && (!amount || UpdateRestartBlocker() || pendingUpdate_ ||
        !SettingsConfirm(hwnd_,L"Remove up to "+VideoCompressionService::FormatBytes(amount)+
        L" of cached Anime Tracker artwork? Images can be fetched again. Outputs, history, profiles and dependencies are kept."))) return;
    const std::filesystem::path data=SettingsDirectory();
    const auto tools=AppExecutablePath().parent_path()/L"tools";
    measuringStorage_=true;
    try
    {
        storageWorker_=std::thread([this,data,tools,amount]{
            try
            {
                auto format=[](auto value){return VideoCompressionService::FormatBytes(value);};
                auto cache=Measure(CacheManager::PersistentRoot(),CacheManager::AnimeArtworkDirectory(),amount);
                auto files=Measure(data);
                auto bundled=Measure(tools);
                measuredSummary_=L"App data  "+format(files.bytes)+L"     Cache  "+format(cache.bytes)+
                    L"     Installed tools  "+format(bundled.bytes);
                if (amount) measuredSummary_+=L"     Removed  "+format(cache.removed);
                if (cache.partial || files.partial || bundled.partial) measuredSummary_+=L"  (partial)";
                measuredSize_=cache.removable;
            }
            catch (...) { measuredSummary_=L"Measurement unavailable."; measuredSize_=0; }
            PostMessageW(hwnd_,settingsStorageDone,0,0);
        });
    }
    catch (...) { measuringStorage_=false; SettingsError(hwnd_,L"Could not start measurement."); }
}

void ToolkitApp::ManagePortable(int operation)
{
    Portable backup{appSettings_.global,appSettings_.startPage==DefaultStartPage::AllTools,
        appSettings_.minimizeToTrayOnClose,appSettings_.toolGridColumns};
    if (operation!=2)
    {
        wchar_t path[MAX_PATH]=L"Toolkit preferences.json";
        OPENFILENAMEW file{sizeof(file)};
        file.hwndOwner=hwnd_;
        file.lpstrFilter=L"Toolkit preferences (*.json)\0*.json\0";
        file.lpstrFile=path;
        file.nMaxFile=MAX_PATH;
        file.lpstrDefExt=L"json";
        file.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_EXPLORER;
        if (!operation)
        {
            file.Flags|=OFN_OVERWRITEPROMPT;
            if (!GetSaveFileNameW(&file)) return;
            const std::filesystem::path target=path;
            std::string previous;
            if (_wcsicmp(target.extension().c_str(),L".json") || !ReadPreferences(target,previous) ||
                !WritePreferences(target,backup.Encode(),previous)) SettingsError(hwnd_,L"Could not save the JSON backup.");
            return;
        }
        file.Flags|=OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameW(&file)) return;
        std::string data;
        if (!ReadPreferences(path,data) || !backup.Decode(data,rex::ui::kMaxToolGridColumns))
        {
            SettingsError(hwnd_,L"Invalid or incompatible backup. No settings were changed.");
            return;
        }
    }
    else
    {
        backup={};
        backup.prefs.minimized=appSettings_.global.minimized;
        backup.prefs.shortcut=appSettings_.global.shortcut;
        backup.prefs.checked=appSettings_.global.checked;
        backup.columns=rex::ui::kDefaultToolGridColumns;
    }
    std::wstring preview=operation==2 ? L"Reset application preferences?" : L"Import these preferences?";
    preview+=L"\n\nStart page  "+std::wstring(backup.allTools?L"All Tools":L"Favorites")+
        L"\nCards per row  "+std::to_wstring(backup.columns)+L"\nClose  "+
        (backup.prefs.ask?L"Ask":backup.closeToTray?L"Tray":L"Exit")+
        L"\nDesktop notifications  "+(backup.prefs.desktop?L"On":L"Off")+
        L"\nAutomatic checks  "+(backup.prefs.automatic?L"On":L"Off")+
        L"\n\nReplaces navigation, exit confirmation, tray visibility and menu, all global notification preferences and automatic checks."
        L"\n\nKeeps Windows registrations, beta tools, Appearance, output paths, favorites, tool profiles and all history.";
    if (!SettingsConfirm(hwnd_,preview)) return;
    auto previous=appSettings_;
    appSettings_.global=backup.prefs;
    appSettings_.startPage=backup.allTools?DefaultStartPage::AllTools:DefaultStartPage::Favorites;
    appSettings_.minimizeToTrayOnClose=backup.closeToTray;
    appSettings_.toolGridColumns=backup.columns;
    CommitSettings(previous);
}

// Rows describe both the drawing and the action. Layout and hit testing use the same bounds.
int ToolkitApp::LayoutPreferences(HDC dc)
{
    using Text=std::wstring;
    using Action=std::function<void()>;
    using Choice=std::function<void(int)>;
    const bool eq=currentPage_==Page::Tool && currentTool_==ToolKind::Equalizer;
    const bool appearance=!eq && settingsSection_==SettingsSection::Appearance;
    const int top=contentRect_.top-scrollOffsetY_;
    const int width=contentRect_.right-contentRect_.left;
    const int inset=appearance ? (width-rex::studio::WorkspaceWidth(width,dpi_))/2 :
        std::max(Dips(24),(width-Dips(eq ? 990 : 1280))/2);
    int x=contentRect_.left+inset, right=contentRect_.right-inset;
    int y=top+Dips(22);
    auto& p=appSettings_.global;
    const UINT line=DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS;
    settingsItems_.clear();
    auto item=[&](RECT rect,Text name,bool enabled,Action action)
    {
        const int index=int(settingsItems_.size());
        settingsItems_.push_back({rect,std::move(name),enabled,[this,action]{
            action();
            if (!IsWindow(hwnd_)) return;
            RecalculateLayout();
            InvalidateRect(hwnd_,nullptr,FALSE);
        }});
        if (dc && settingsFocus_==index && enabled)
        {
            InflateRect(&rect,Dips(3),Dips(3));
            StrokeRoundRect(dc,rect,Dips(9),kTextPrimary);
        }
    };
    auto hot=[&](const RECT& r){return hasHoveredButton_ && EqualRect(&r,&hoveredButtonRect_);};
    auto pressed=[&](const RECT& r){return hasPressedButton_ && EqualRect(&r,&pressedButtonRect_);};
    auto panel=[&](RECT r)
    {
        if (!dc) return;
        FillRoundRect(dc,r,Dips(11),kPanelBackground);
        StrokeRoundRect(dc,r,Dips(11),BlendColor(kPanelBackground,kBorder,175));
    };
    constexpr const wchar_t* names[]={L"General",L"Appearance",L"Notifications",L"Windows Integration",
        L"Data & Storage",L"Updates",L"About"};
    HFONT detailFont=dc ? CreateUiFont(dpi_,10,FW_NORMAL) : nullptr;
    HFONT medium=dc ? CreateUiFont(dpi_,11,FW_SEMIBOLD) : nullptr;
    HFONT icons=dc ? CreateUiFont(dpi_,13,FW_NORMAL,L"Segoe MDL2 Assets") : nullptr;
    auto finish=[&](int height){
        if (dc) { DeleteObject(icons); DeleteObject(medium); DeleteObject(detailFont); }
        return height;
    };
    if (eq)
    {
        if (!equalizerSettingsOpen_)
        {
            RECT gear{contentRect_.right-Dips(186),backButtonRect_.top,contentRect_.right-Dips(42),backButtonRect_.bottom};
            if (dc)
            {
                PaintButton(dc,gear,L"",false);
                DrawTextLine(dc,L"\uE713",{gear.left+Dips(17),gear.top,gear.left+Dips(43),gear.bottom},icons,kTextPrimary,line);
                DrawTextLine(dc,L"Settings",{gear.left+Dips(47),gear.top,gear.right,gear.bottom},medium,kTextPrimary,line);
            }
            item(gear,L"Equalizer settings",true,[this]{ ToggleToolPreferences(); });
            return finish(contentRect_.bottom-contentRect_.top);
        }
        RECT back{x,y,x+Dips(116),y+Dips(42)};
        if (dc)
        {
            PaintBackButton(dc,back);
            DrawTextLine(dc,L"Equalizer settings",{back.right+Dips(16),y,right,back.bottom},headingFont_,kTextPrimary,line);
        }
        item(back,L"Back to Equalizer",true,[this]{ToggleToolPreferences();});
        y+=Dips(60);
    }
    else
    {
        constexpr const wchar_t* symbols[]={L"\uE713",L"\uE790",L"\uEA8F",L"\uE7F4",L"\uEDA2",L"\uE895",L"\uE946"};
        int railY=contentRect_.top+Dips(22);
        if (contentRect_.bottom-contentRect_.top<Dips(420)) railY=y;
        if (appearance) y=contentRect_.top+Dips(16);
        panel({x,railY,x+Dips(220),railY+Dips(378)});
        int ty=railY+Dips(10);
        for (int i=0;i<7;i++)
        {
            if (i==0 || i==5)
            {
                if (i==5) ty+=Dips(10);
                if (dc) DrawTextLine(dc,i ? L"APPLICATION" : L"PREFERENCES",{x+Dips(18),ty,x+Dips(211),ty+Dips(30)},detailFont,kTextSecondary,line);
                ty+=Dips(32);
            }
            RECT bounds{x+Dips(8),ty,x+Dips(212),ty+Dips(38)};
            auto section=SettingsSection(i);
            const bool selected=section==settingsSection_;
            if (dc)
            {
                if (selected || hot(bounds) || pressed(bounds))
                    FillRoundRect(dc,bounds,Dips(8),pressed(bounds)?kButtonPressed:selected?kDropdownSelected:kPanelHover);
                if (selected) FillRoundRect(dc,{bounds.left,ty+Dips(8),bounds.left+Dips(3),ty+Dips(30)},Dips(2),kAccent);
                DrawTextLine(dc,symbols[i],{x+Dips(19),ty,x+Dips(43),bounds.bottom},icons,selected?kTextPrimary:kTextSecondary,line);
                DrawTextLine(dc,names[i],{x+Dips(48),ty,bounds.right-Dips(4),bounds.bottom},selected?medium:bodyFont_,kTextPrimary,line);
            }
            item(bounds,Text(names[i])+(selected?L", selected":L""),true,[this,section]{OpenPreferences(section);});
            ty+=Dips(41);
        }
        x+=Dips(240);
        if (dc)
        {
            if(appearance && appSettings_.appearance.protectReadability &&
                appSettings_.appearance.backgroundEnabled && appSettings_.appearance.backgroundType!=BackgroundType::Default)
                FillRoundRect(dc,{x-Dips(8),y-Dips(2),right+Dips(8),y+Dips(42)},Dips(9),kInputBackground);
            DrawTextLine(dc,names[int(settingsSection_)],{x,y,right,y+Dips(40)},headingFont_,kTextPrimary,line);
            if(!appearance) DrawTextLine(dc,L"Settings",{x,y,right,y+Dips(40)},detailFont,kTextSecondary,line|DT_RIGHT);
        }
        if(appearance) return finish(LayoutStudio(dc,x,right,y,detailFont,medium));
        y+=Dips(56);
    }

    struct Row
    {
        Text title,detail,label;
        Action action;
        bool enabled=true;
        int toggle=-1;
        std::vector<Text> choices;
        int selected=0;
        Choice change;
        bool primary=false;
        int height=68;
    };
    struct Group { Text title; std::vector<Row> rows; };
    std::vector<Group> groups;
    auto group=[&](Text name){groups.push_back({std::move(name),{}});};
    auto row=[&](Text title,Text detail,Text label,Action action,bool enabled=true,bool primary=false)
    {
        Row r{std::move(title),std::move(detail),std::move(label),std::move(action),enabled};
        r.primary=primary;
        groups.back().rows.push_back(std::move(r));
    };
    auto toggle=[&](Text title,Text detail,bool value,Action action,bool enabled=true)
    {
        row(title,detail,value?L"On":L"Off",action,enabled);
        groups.back().rows.back().toggle=value;
    };
    auto pref=[&](Text title,Text detail,bool& value,bool enabled=true)
    {
        toggle(title,detail,value,[this,field=&value]{
            const auto previous=appSettings_;
            *field=!*field;
            CommitSettings(previous);
        },enabled);
    };
    auto choice=[&](Text title,Text detail,std::vector<Text> options,int selected,Choice action)
    {
        row(title,detail,options[selected],{});
        Row& r=groups.back().rows.back();
        r.choices=std::move(options);
        r.selected=selected;
        r.change=action;
    };
    auto url=[this](const wchar_t* path){
        auto link=std::wstring(L"https://github.com/Rexarater/rex-toolkit")+path;
        if (INT_PTR(ShellExecuteW(hwnd_,L"open",link.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            SettingsError(hwnd_,L"Could not open the project page.");
    };
    auto folder=[this](const std::filesystem::path& path){
        std::error_code error;
        if (!std::filesystem::is_directory(path,error) ||
            INT_PTR(ShellExecuteW(hwnd_,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            SettingsError(hwnd_,L"Folder unavailable. Check the drive or choose another location.");
    };
    if (eq)
    {
        auto& e=equalizerPage_;
        const bool ready=e.IsInitialized() && !e.IsBusy();
        group(L"Behavior");
        toggle(L"Turn EQ on at startup",L"Enable audio processing when Rex's Toolkit starts.",e.EnableOnStartup(),
            [this]{equalizerPage_.SetEnableOnStartup(!equalizerPage_.EnableOnStartup());},ready);
        toggle(L"Apply when output changes",L"Apply the profile for the newly selected audio output.",e.AutomaticallyApplyDeviceProfile(),
            [this]{equalizerPage_.SetAutomaticallyApplyDeviceProfile(!equalizerPage_.AutomaticallyApplyDeviceProfile());},ready);
        group(L"Profiles");
        toggle(L"Remember each output",L"Keep separate EQ settings for each playback device.",e.RememberPerDevice(),
            [this]{equalizerPage_.SetRememberPerDevice(!equalizerPage_.RememberPerDevice());},ready);
        row(L"Headphone database",databaseVersion_,L"Update profiles",[this]{
            ToggleToolPreferences(); equalizerPage_.BeginProfileUpdate();},ready);
        group(L"Audio processing & integration");
        toggle(L"Prevent clipping",L"Reserve headroom automatically when EQ boosts raise the signal.",e.PreventClipping(),
            [this]{equalizerPage_.SetPreventClipping(!equalizerPage_.PreventClipping());},ready);
        toggle(L"Show tray controls",L"Include output and preset controls in the tray menu.",e.TrayControlsEnabled(),
            [this]{equalizerPage_.SetTrayControlsEnabled(!equalizerPage_.TrayControlsEnabled());},ready);
        group(L"Audio engine");
        row(L"Equalizer APO",audioEngineState_,L"Set up audio",[this]{
            ToggleToolPreferences(); equalizerPage_.BeginBackendSetup();},ready);
        toggle(L"Show technical controls",L"Display detailed audio options in Equalizer.",e.ShowTechnicalControls(),
            [this]{equalizerPage_.SetShowTechnicalControls(!equalizerPage_.ShowTechnicalControls());},ready);
        if (appSettings_.betaFeaturesEnabled)
            row(L"Advanced maintenance",L"Inspect the audio engine and troubleshoot setup.",L"Diagnostics",
                [this]{ToggleToolPreferences(); equalizerPage_.OpenAdvanced(true);},ready);
    }
    else if (settingsSection_==SettingsSection::General)
    {
        auto startup=[this](bool mode){
            if (!SettingsConfirm(hwnd_,mode?L"Change how Rex's Toolkit starts at sign-in?":
                startupActive_?L"Remove the Windows startup entry?":L"Start Rex's Toolkit automatically after sign-in?")) return;
            ReadIntegrations();
            if (startupMismatch_ || (mode && !startupActive_)) return;
            auto previous=appSettings_;
            const bool active=startupActive_;
            if (mode) appSettings_.global.minimized=!appSettings_.global.minimized;
            appSettings_.startWithWindowsToTray=mode || !active;
            Text error;
            if (!SetStartWithWindowsRegistration(appSettings_.startWithWindowsToTray,error))
            {
                appSettings_=previous;
                SettingsError(hwnd_,error);
            }
            else if (!CommitSettings(previous) && !SetStartWithWindowsRegistration(active,error))
                SettingsError(hwnd_,error);
            ReadIntegrations();
        };
        group(L"Application behavior");
        toggle(L"Start with Windows",startupMismatch_ ? L"Startup entry unavailable or owned by another installation.":
            startupActive_ ? L"Registered for your Windows account. Windows can still block startup.":
            L"Launch automatically after you sign in to Windows.",startupActive_,[startup]{startup(false);},!startupMismatch_);
        toggle(L"Launch minimized",L"Start in the system tray on automatic sign-in launches.",p.minimized,[startup]{startup(true);},startupActive_);
        choice(L"Close button",L"Exiting stops reminders and monitoring in this app.",
            {L"Exit application",L"Minimize to tray",L"Ask every time"},p.ask?2:appSettings_.minimizeToTrayOnClose?1:0,
            [this](int option){
                auto previous=appSettings_;
                appSettings_.global.ask=option==2;
                appSettings_.minimizeToTrayOnClose=option==1;
                CommitSettings(previous);
            });
        pref(L"Show system tray icon",p.tray && !trayIconVisible_?L"Tray unavailable. Windows will minimize to the taskbar.":
            L"The icon always appears while hidden or sending a notification.",p.tray);
        pref(L"Confirm exit during active tasks",L"Warn before closing with unfinished work.",p.confirm);
        group(L"Navigation");
        choice(L"Default start page",L"Choose which tools you see when you open the app.",
            {L"Favorites",L"All Tools"},appSettings_.startPage==DefaultStartPage::AllTools,
            [this](int option){auto old=appSettings_; appSettings_.startPage=option?DefaultStartPage::AllTools:DefaultStartPage::Favorites; CommitSettings(old);});
        group(L"Experimental");
        pref(L"Enable beta features",L"Try unfinished tools. This does not change your update channel.",appSettings_.betaFeaturesEnabled);
    }
    else if (settingsSection_==SettingsSection::Notifications)
    {
        group(L"Delivery");
        pref(L"Windows desktop notifications",L"Windows controls final delivery. In-app activity and banners remain available.",p.desktop);
        pref(L"Notification sounds",L"Use Windows sounds when allowed by the system.",p.sounds,p.desktop);
        pref(L"Quiet mode",L"Hold notifications during fullscreen activity, then send one summary.",p.quiet,p.desktop);
        const bool gaming=securityPage_.PreferencesValue().gaming;
        pref(L"Allow urgent security alerts",L"Skip fullscreen deferral for urgent alerts. Windows limits still apply.",p.urgent,
            p.desktop && p.security && (p.quiet || gaming));
        row(L"Test delivery",L"Check whether Windows accepts a test notification.",L"Send test",[this]{
            Notify(Source::Test,L"Test notification",L"Windows notifications are working for Rex's Toolkit.");
            MessageBoxW(hwnd_,noticeStates[int(notificationHistory_.recent.front().status)],L"Test notification",MB_OK);
        },p.desktop);
        group(L"Sources");
        pref(L"Security Center",!securityPage_.PreferencesValue().enabled?L"All detailed alerts are off in Security Center.":
            gaming?L"Security Center filters and fullscreen suppression also apply.":L"Uses the detailed alert rules in Security Center.",p.security,p.desktop);
        pref(L"Reminders",L"Send due reminders to Windows.",p.reminders,p.desktop);
        pref(L"Bring reminders to the front",L"Show the app when a reminder is due, except during fullscreen activity.",
            p.foreground,p.desktop && p.reminders);
        pref(L"Downloads",L"Completed media downloads and file transfers.",p.downloads,p.desktop);
        pref(L"Media processing",L"Completed file conversions and video compression.",p.tasks,p.desktop);
        pref(L"Application updates",L"New versions found by automatic checks.",p.updates,p.desktop);
        group(L"Recent activity");
        row(L"Notification history",L"Up to 32 entries from this session. Message contents stay private.",
            notificationHistoryOpen_?L"Collapse":L"Show history",[this]{notificationHistoryOpen_=!notificationHistoryOpen_;});
        if (notificationHistoryOpen_)
        {
            if (notificationHistory_.recent.empty()) row(L"No notifications yet",L"Send a test notification to check delivery.",L"",{},false);
            for (auto notice:notificationHistory_.recent)
            {
                const auto i=size_t(notice.source);
                row(noticeTitles[i],SettingsTime(notice.when)+L"    "+noticeNames[i]+L"    "+noticeStates[int(notice.status)],
                    i<7?L"Open":L"",[this,notice]{OpenNotice(notice.source);},i<7);
            }
        }
    }
    else if (settingsSection_==SettingsSection::Windows)
    {
        group(L"File Explorer");
        toggle(L"Edit in Rex's Toolkit",explorerPartial_?L"Incomplete registration. Enable to repair supported formats.":
            L"Right-click supported media. On Windows 11, check Show more options.",explorerActive_,[this]{
                bool enabled=!explorerActive_;
                if (!SettingsConfirm(hwnd_,enabled ? L"Register the editor for supported media in your Explorer menu?" :
                    L"Remove the editor from your Explorer menu?")) return;
                Text error;
                auto old=appSettings_;
                if (shellIntegrationService_.SetMediaEditorContextMenuEnabled(enabled,AppExecutablePath(),error))
                {
                    appSettings_.mediaEditorExplorerIntegration=enabled;
                    if (!CommitSettings(old)) shellIntegrationService_.SetMediaEditorContextMenuEnabled(!enabled,AppExecutablePath(),error);
                }
                else SettingsError(hwnd_,error);
                ReadIntegrations();
            });
        group(L"Quick access");
        pref(L"Favorites in tray menu",L"Use your current Favorites order when the tray icon is visible.",p.favorites);
        std::vector<Text> keys{L"None"};
        for (wchar_t c=L'A';c<=L'Z';++c) keys.push_back(Text(L"Ctrl + Alt + ")+c);
        choice(L"Show Rex's Toolkit",shortcutActive_?L"Registered with Windows while the app is running.":
            p.shortcut?L"Registration failed. Choose another key or remove the shortcut.":L"Optional global keyboard shortcut.",
            keys,p.shortcut ? p.shortcut-'A'+1 : 0,[this](int index){
                int key=index?index-1+'A':0;
                if (key==appSettings_.global.shortcut && shortcutActive_) return;
                auto previous=appSettings_;
                auto bind=[this](int value){
                    return value && RegisterHotKey(hwnd_,settingsHotkey,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,value)!=FALSE;
                };
                if (shortcutActive_) UnregisterHotKey(hwnd_,settingsHotkey);
                shortcutActive_=bind(key);
                if (key && !shortcutActive_)
                {
                    shortcutActive_=bind(previous.global.shortcut);
                    SettingsError(hwnd_,L"Windows could not register that shortcut. It may already be in use.");
                    return;
                }
                appSettings_.global.shortcut=key;
                if (!CommitSettings(previous))
                {
                    if (shortcutActive_) UnregisterHotKey(hwnd_,settingsHotkey);
                    shortcutActive_=bind(previous.global.shortcut);
                }
            });
        group(L"Application shortcuts");
        for (int i=0;i<2;++i)
        {
            const bool present=linkState_[i]==int(LinkState::Owned);
            const bool blocked=linkState_[i]==int(LinkState::Unavailable);
            row(i?L"Start menu":L"Desktop",blocked?L"Unavailable or another shortcut uses this name.":
                present?L"Shortcut points to this installation.":L"No launcher for this account.",
                present?L"Remove":L"Create",[this,i,present]{
                    if (!SettingsConfirm(hwnd_,present?L"Remove this Rex's Toolkit shortcut?":L"Create a shortcut for this account?")) return;
                    auto exe=AppExecutablePath();
                    if (int(Shortcut(exe,i==0))!=linkState_[i] ||
                        Shortcut(exe,i==0,true)!=(present?LinkState::Missing:LinkState::Owned))
                        SettingsError(hwnd_,L"Shortcut unavailable or changed. Check folder permissions.");
                    ReadIntegrations();
                },!blocked);
        }
        row(L"Integration status",L"Check startup, Explorer and shortcut registrations again.",L"Refresh",[this]{ReadIntegrations();});
    }
    else if (settingsSection_==SettingsSection::Data)
    {
        const auto target=appSettings_.defaultOutputFolder.empty()?ExternalToolService::DefaultDownloadsFolder():appSettings_.defaultOutputFolder;
        group(L"Output");
        row(L"Default output folder",target.wstring(),L"Browse",[this]{BrowseDefaultOutputFolder();},!UpdateRestartBlocker());
        row(L"Current destination",L"Individual tools may use their own destination.",L"Open folder",[folder,target]{folder(target);});
        if (!appSettings_.defaultOutputFolder.empty() && appSettings_.defaultOutputFolder!=ExternalToolService::DefaultDownloadsFolder())
            row(L"Restore default folder",L"Use Downloads for future files. Existing files stay in place.",L"Restore",[this]{ChangeOutputFolder({});},!UpdateRestartBlocker());
        group(L"Storage");
        row(L"Local usage",measuringStorage_?L"Measuring toolkit files…":storageSummary_.empty()?
            L"Measure local data, caches and installed dependencies on demand.":storageSummary_,
            L"Measure",[this]{MeasureStorage(false);},!measuringStorage_);
        row(L"Application data",L"Local settings, profiles and history.",L"Open data",[this,folder]{folder(SettingsDirectory());});
        row(L"Cache",L"Files that support faster loading.",L"Open cache",[folder]{folder(CacheManager::PersistentRoot());});
        if (!storageSummary_.empty())
            row(L"Cached artwork",VideoCompressionService::FormatBytes(removableSize_)+
                (UpdateRestartBlocker()?L" available after tasks finish.":L" removable. Keeps personal files and history."),
                L"Clear cache…",[this]{MeasureStorage(true);},removableSize_ && !measuringStorage_ && !UpdateRestartBlocker() && !pendingUpdate_);
        group(L"Portable preferences");
        row(L"Export preferences",L"Navigation, exit behavior, tray, notifications and update checks only.",L"Export…",[this]{ManagePortable(0);});
        row(L"Import preferences",L"Validate and preview a backup before applying it.",L"Import…",[this]{ManagePortable(1);});
        group(L"Reset");
        row(L"Reset application settings",L"Reset the portable preferences only. All profiles, files and history stay intact.",L"Reset…",[this]{ManagePortable(2);});
    }
    else if (settingsSection_==SettingsSection::Updates)
    {
        const bool available=hasUpdateResult_ && updateResult_.status==UpdateCheckStatus::UpdateAvailable;
        const bool current=hasUpdateResult_ && updateResult_.status==UpdateCheckStatus::UpToDate;
        const bool stale=CurrentEpochSeconds()-p.checked>=86400 || p.checked>CurrentEpochSeconds();
        const bool failed=hasUpdateResult_ && !available && !current;
        const bool busy=pendingUpdate_!=nullptr;
        Text status=updateChecking_?L"Checking for updates…":updateReady_?
            (UpdateRestartBlocker()?L"Waiting for active tasks":L"Ready to install"):
            busy?(pendingUpdate_->progress.verifying?L"Verifying update":L"Downloading update"):
            failed?L"Update service unavailable":!hasUpdateResult_?L"Not checked this session":
            stale?L"Check again for current information":available?L"Update available":L"You're up to date";
        group(L"Software update");
        Text info=Text(L"Installed  ")+APP_VERSION+L"     Built  "+APP_BUILD_DATE;
        if (!failed && !updateChecking_ && !updateResult_.latestVersion.empty()) info+=L"     Latest known  "+updateResult_.latestVersion;
        row(status,info,failed?L"Retry":L"Check for updates",[this]{StartUpdateCheck();},!busy && !updateChecking_,!busy && !available);
        row(L"Last successful check",SettingsTime(p.checked),L"",{},false);
        if (failed) row(L"Check failed",updateResult_.errorMessage,L"Details",
            [this]{ShowSettingsText(L"Update check",updateResult_.errorMessage);});
        if (busy || (available && !stale))
        {
            row(busy?L"Installation":L"Version "+updateResult_.latestVersion+L"    /    "+VideoCompressionService::FormatBytes(updateResult_.publishedBytes),
                updateInstallStatus_.empty()?L"Download first. Restart when you are ready.":updateInstallStatus_,
                updateReady_?L"Install & restart":busy?L"Cancel":L"Download update",
                [this]{HandleUpdateAction();},!updateReady_ || !UpdateRestartBlocker(),!busy || updateReady_);
            if (updateReady_)
                row(L"Discard prepared update",L"Keep using this version. You can download the release again.",
                    L"Cancel update",[this]{CancelUpdate();});
        }
        group(L"Release notes");
        if (installedNotes_.entries.empty())
        {
            auto module=GetModuleHandleW(nullptr);
            auto resource=FindResourceW(module,MAKEINTRESOURCEW(IDR_RELEASE_NOTES),RT_RCDATA);
            auto bytes=resource?static_cast<const char*>(LockResource(LoadResource(module,resource))):nullptr;
            installedNotes_.entries={L"No matching notes in this build."};
            if (bytes)
            {
                auto result=UpdateChecker::EvaluateManifest(APP_VERSION,std::string(bytes,SizeofResource(module,resource)));
                if (result.latestVersion==APP_VERSION && !result.releaseNotes.entries.empty())
                    installedNotes_=std::move(result.releaseNotes);
            }
        }
        const bool newer=available && !updateResult_.releaseNotes.entries.empty();
        const auto& notes=newer?updateResult_.releaseNotes:installedNotes_;
        const Text version=newer?updateResult_.latestVersion:APP_VERSION;
        row(L"What's new in "+version,notes.entries.front(),L"Read notes",[this,newer,version]{
            const auto& entries=newer?updateResult_.releaseNotes:installedNotes_;
            if (!rex::updates::ShowReleaseNotes(hwnd_,instance_,ComponentPalette(),version,!newer,entries,SetClipboardUnicodeText))
            {
                ShowSettingsText(L"Release notes",rex::updates::PlainReleaseNotes(entries));
            }
        });
        row(L"Previous releases",L"Browse published versions on GitHub.",L"Release history",[url]{url(L"/releases");});
        group(L"Preferences");
        pref(L"Check automatically",L"Check at startup and retry temporary connection failures.",p.automatic);
        pref(L"Notify about updates",L"Uses the same delivery preference as Notifications.",p.updates,p.desktop);
    }
    else
    {
        if (dc)
        {
            panel({x,y,right,y+Dips(114)});
            const int side=Dips(80);
            if (logo_ && (!settingsLogo_ || int(settingsLogo_->GetWidth())!=side))
            {
                settingsLogo_=std::make_unique<Gdiplus::Bitmap>(side,side,PixelFormat32bppPARGB);
                Gdiplus::Graphics image(settingsLogo_.get());
                image.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                image.DrawImage(logo_.get(),0,0,side,side);
            }
            PaintBitmap(dc,settingsLogo_.get(),{x+Dips(20),y+Dips(17),x+Dips(100),y+Dips(97)});
            DrawTextLine(dc,L"Rex's Toolkit",{x+Dips(120),y+Dips(13),right,y+Dips(47)},titleFont_,kTextPrimary,line);
            DrawTextLine(dc,(Text(L"Version ")+APP_VERSION+L"    /    "+APP_BUILD_DATE+L"    /    "+
                std::to_wstring(sizeof(void*)*8)+L"-bit").c_str(),{x+Dips(120),y+Dips(47),right,y+Dips(71)},bodyFont_,kTextSecondary,line);
            DrawTextLine(dc,L"Everyday Windows utilities by Rexarater. Special thanks to Addion.",
                {x+Dips(120),y+Dips(71),right-Dips(8),y+Dips(99)},detailFont,kTextSecondary,line);
        }
        y+=Dips(132);
        group(L"Project");
        row(L"GitHub",L"Browse the source code and documentation.",L"Open GitHub",[url]{url(L"");});
        row(L"Report an issue",L"Describe a problem in the project tracker.",L"Report issue",[url]{url(L"/issues");});
        row(L"Request a feature",L"Suggest an improvement on GitHub.",L"Request feature",[url]{url(L"/issues/new?title=Feature%20request%20");});
        group(L"Information");
        row(L"Licenses & dependencies",L"Components, services, project links and bundled notices.",L"View notices",
            [this]{ShowSettingsText(L"Licenses & dependencies",SettingsNotices(AppExecutablePath().parent_path()));});
        row(L"Diagnostic information",L"Preview Windows, application and integration details. Nothing is uploaded.",L"Preview & copy",
            [this]{ReadIntegrations(); ShowSettingsText(L"Diagnostic information",Diagnostics());});
    }

    for (auto& section:groups)
    {
        int height=Dips(50);
        for (auto& r:section.rows)
        {
            if (right-x<Dips(760) && r.detail.size()>52) r.height=82;
            else r.height+=6*(appSettings_.appearance.density-1);
            height+=Dips(r.height);
        }
        panel({x,y,right,y+height});
        if (dc) DrawTextLine(dc,section.title.c_str(),{x+Dips(20),y+Dips(8),right,y+Dips(44)},navFont_,kTextPrimary,line);
        y+=Dips(44);
        for (auto& r:section.rows)
        {
            int h=Dips(r.height),mid=y+h/2;
            const int edge=right-Dips(20);
            // Leave room for the label, the arrow, and the menu's checkmark column.
            const int size=r.toggle>=0?Dips(90):Dips(r.choices.empty()?184:216);
            RECT control{edge-size,mid-Dips(18),edge,mid+Dips(18)};
            const int textRight=r.label.empty()?edge:control.left-Dips(12);
            if (dc)
            {
                FillSolidRect(dc,{x+Dips(20),y,edge,y+1},BlendColor(kPanelBackground,kBorder,110));
                DrawTextLine(dc,r.title.c_str(),{x+Dips(20),y+Dips(9),textRight,y+Dips(32)},
                    medium,r.enabled || r.label.empty()?kTextPrimary:kTextSecondary,line);
                DrawTextLine(dc,r.detail.c_str(),{x+Dips(20),y+Dips(34),textRight,y+h-Dips(4)},detailFont,kTextSecondary,
                    DT_WORDBREAK|DT_END_ELLIPSIS|DT_EDITCONTROL);
                if (r.toggle>=0)
                {
                    DrawTextLine(dc,r.label.c_str(),{control.left,control.top,edge-Dips(50),control.bottom},
                        detailFont,r.enabled?kTextPrimary:kTextSecondary,line|DT_RIGHT);
                    RECT track{edge-Dips(38),mid-Dips(10),edge,mid+Dips(10)};
                    auto colors=ComponentPalette();
                    if (!r.enabled) colors.accent=colors.accentSoft=kBorder;
                    rex::ui::PaintSwitch(dc,track,float(r.toggle),dpi_,colors,
                        r.enabled && hot(control),r.enabled && pressed(control));
                }
                else if (!r.choices.empty()) PaintDropdownButton(dc,control,r.label.c_str(),r.enabled);
                else if (!r.label.empty()) PaintButton(dc,control,r.label.c_str(),r.primary,false,r.enabled);
                if (!eq && settingsSection_==SettingsSection::Updates && pendingUpdate_ && r.title==L"Installation")
                    PaintProgressBar(dc,{x+Dips(20),y+h-Dips(8),textRight,y+h-Dips(3)},updateProgress_);
            }
            if (r.change)
                r.action=[this,control,options=r.choices,index=r.selected,change=r.change]{
                    std::vector<int> values(options.size());
                    std::iota(values.begin(),values.end(),0);
                    OpenDropdown(DropdownKind::SettingsChoice,control,options,values,{},index);
                    settingsChoice_=change;
                };
            if (!r.label.empty()) item(control,r.title+L", "+r.label,r.enabled,r.action);
            y+=h;
        }
        y+=Dips(24);
    }
    return finish(std::max(y-top+Dips(12),Dips(426)));
}
