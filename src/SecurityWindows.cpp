#include "Security.h"
#include <wbemidl.h>
#include <winevt.h>
#include <taskschd.h>
#include <sddl.h>
#include <wrl/client.h>
#include <wscapi.h>
#include <wintrust.h>
#include <softpub.h>
#include <shlobj.h>
#include <wuapi.h>
#include <algorithm>
#include <functional>
#include <sstream>

namespace rex::security
{
namespace
{
using Microsoft::WRL::ComPtr;
using Object = IWbemClassObject*;
using Entries = std::map<Text, Entry>;
struct Bstr
{
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(value); }
    operator BSTR() const { return value; }
};
struct Value : VARIANT
{
    Value() { VariantInit(this); }
    ~Value() { VariantClear(this); }
};
Text Get(Object obj, const wchar_t* field)
{
    Value input, result;
    if (!obj || FAILED(obj->Get(field, 0, &input, nullptr, nullptr)) ||
        input.vt == VT_NULL || input.vt == VT_EMPTY ||
        FAILED(VariantChangeType(&result, &input, 0, VT_BSTR)) || !result.bstrVal) return {};
    return Utf8(result.bstrVal);
}
Text ArrayContains(Object obj, const wchar_t* field, LONG expected)
{
    Value v;
    if (FAILED(obj->Get(field, 0, &v, nullptr, nullptr)) || !(v.vt & VT_ARRAY) || !v.parray) return {};
    LONG first = 0, last = 0;
    if (FAILED(SafeArrayGetLBound(v.parray, 1, &first)) || FAILED(SafeArrayGetUBound(v.parray, 1, &last))) return {};
    for (auto i = first; i <= last; ++i)
    {
        LONG n = 0;
        if (FAILED(SafeArrayGetElement(v.parray, &i, &n))) return {};
        if (n == expected) return "1";
    }
    return "0";
}
Text ReadDword(HKEY hive, const wchar_t* path, const wchar_t* name)
{
    DWORD result = 0, size = sizeof(result);
    return RegGetValueW(hive, path, name, RRF_RT_REG_DWORD, nullptr, &result, &size) == ERROR_SUCCESS ?
        std::to_string(result) : Text{};
}
struct Wmi
{
    const std::atomic_bool& stop;
    ComPtr<IWbemLocator> locator;
    std::map<std::wstring, ComPtr<IWbemServices>> connections;
    explicit Wmi(const std::atomic_bool& token) : stop(token)
    {
        CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator));
    }
    HRESULT Query(const wchar_t* ns, const wchar_t* query, const std::function<void(Object)>& consume)
    {
        if (!locator || stop) return E_FAIL;
        auto& svc = connections[ns];
        HRESULT hr = S_OK;
        if (!svc)
        {
            hr = locator->ConnectServer(Bstr(ns), nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                nullptr, nullptr, &svc);
            if (FAILED(hr)) return hr;
            hr = CoSetProxyBlanket(svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
            if (FAILED(hr)) { svc.Reset(); return hr; }
        }
        ComPtr<IEnumWbemClassObject> iter;
        hr = svc->ExecQuery(Bstr(L"WQL"), Bstr(query), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &iter);
        if (FAILED(hr)) return hr;
        const auto end = GetTickCount64() + 8000;
        while (!stop && GetTickCount64() < end)
        {
            ComPtr<IWbemClassObject> item;
            ULONG count = 0;
            hr = iter->Next(250, 1, &item, &count);
            if (FAILED(hr)) return hr;
            if (count) consume(item.Get());
            else if (hr != WBEM_S_TIMEDOUT) return S_OK;
        }
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }
};
Text Health(DWORD category)
{
    WSC_SECURITY_PROVIDER_HEALTH h {};
    if (WscGetSecurityProviderHealth(category, &h) != S_OK) return "Unavailable";
    if (h == WSC_SECURITY_PROVIDER_HEALTH_GOOD) return "Protected";
    if (h == WSC_SECURITY_PROVIDER_HEALTH_POOR) return "Needs attention";
    if (h == WSC_SECURITY_PROVIDER_HEALTH_SNOOZE) return "Paused";
    return "Unknown";
}
Text Enabled(const Text& raw, HRESULT hr = S_OK)
{
    if (FAILED(hr)) return ErrorText(hr);
    if (raw == "0" || raw == "False") return "Disabled";
    if (raw == "1" || raw == "-1" || raw == "True") return "Enabled";
    return "Unknown";
}
Text UpdateStatus()
{
    // Only consult local Automatic Updates results. Do not initiate a search.
    ComPtr<IAutomaticUpdates2> updates;
    ComPtr<IAutomaticUpdatesResults> results;
    Value v;
    if (FAILED(CoCreateInstance(__uuidof(AutomaticUpdates), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&updates))) ||
        FAILED(updates->get_Results(&results)) || !results || FAILED(results->get_LastSearchSuccessDate(&v)) ||
        v.vt != VT_DATE) return "Unavailable";
    auto elapsed = Now() - static_cast<Time>((v.date - 25569) * 86400);
    if (elapsed < 0) return "Unknown";
    return "Last search " + std::to_string(elapsed / 86400) + " days ago";
}
std::vector<Row> ProtectionRows(Wmi& wmi)
{
    std::vector<Row> rows;
    auto add = [&](Text id, Text label, Text status, bool essential, Text explanation, bool stale = false) {
        bool issue = status == "Disabled" || status == "Needs attention" || status == "Paused" || stale;
        bool good = status == "Enabled" || status == "Protected";
        if (id == "rdp") { issue = status == "Enabled"; good = status == "Disabled"; }
        rows.push_back({id, label, status + (issue ? essential ? "   /   Essential" : "   /   Optional" : ""),
            status + "\n\n" + explanation, issue ? Review : good ? Normal : Info});
    };
    const auto antivirus = Health(WSC_SECURITY_PROVIDER_ANTIVIRUS);
    Text active, realtime, tamper, age;
    auto defender = wmi.Query(L"ROOT\\Microsoft\\Windows\\Defender", L"SELECT * FROM MSFT_MpComputerStatus", [&](Object o){
        active = Get(o,L"AntivirusEnabled"); realtime = Get(o,L"RealTimeProtectionEnabled");
        tamper = Get(o,L"IsTamperProtected"); age = Get(o,L"AntivirusSignatureAge");
    });
    const bool thirdParty = antivirus == "Protected" && Enabled(active) == "Disabled";
    add("av","Antivirus", antivirus, true,
        "Windows Security Center reports aggregate antivirus health. Open Windows Security > Virus & threat protection to review providers and update definitions. Schedule full scans outside games. Avoid running two real-time scanners.");
    add("real","Defender real-time protection", thirdParty ? "Other provider active" : Enabled(realtime,defender), true,
        "Checks files as you open them. Enable real-time protection under Virus & threat protection > Manage settings when Defender is primary. Scanning can add disk latency. Check another provider in its own app.");
    if (Enabled(active) == "Enabled" && !age.empty())
        add("definitions","Defender intelligence",age + " days old",true,
            "Recent definitions help recognize new threats. Use Virus & threat protection > Protection updates. Updates use some bandwidth and CPU.",std::atoi(age.c_str()) > 7);
    add("firewall","Firewall",Health(WSC_SECURITY_PROVIDER_FIREWALL),true,
        "Filters unwanted connections. Check every active profile in Windows Security > Firewall & network protection. Allow individual games when needed. Restrictive rules can affect hosting and LAN play.");
    FIRMWARE_TYPE firmware {};
    add("boot","Secure Boot",GetFirmwareType(&firmware) && firmware == FirmwareTypeBios ? "Unsupported" :
        Enabled(ReadDword(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",L"UEFISecureBootEnabled")),false,
        "Verifies trusted startup software. Check UEFI Secure Boot under firmware settings. Save recovery keys first. Legacy boot media or unsigned drivers may stop working.");
    Text tpm;
    auto hr = wmi.Query(L"ROOT\\CIMV2\\Security\\MicrosoftTpm",L"SELECT IsEnabled_InitialValue FROM Win32_Tpm",
        [&](Object o){ tpm = Get(o,L"IsEnabled_InitialValue"); });
    add("tpm","Trusted Platform Module",Enabled(tpm,hr),false,
        "Protects sign-in and encryption keys in hardware. Check Device security > Security processor and your firmware's TPM setting. Back up recovery keys before firmware changes. Do not clear the TPM.");
    wchar_t system[MAX_PATH] {};
    GetWindowsDirectoryW(system,MAX_PATH);
    Text encrypted;
    hr = wmi.Query(L"ROOT\\CIMV2\\Security\\MicrosoftVolumeEncryption",L"SELECT DriveLetter,ProtectionStatus FROM Win32_EncryptableVolume",
        [&](Object o){ if (Get(o,L"DriveLetter") == Utf8(std::wstring(system,2))) encrypted = Get(o,L"ProtectionStatus"); });
    add("disk","System drive encryption",Enabled(encrypted,hr),true,
        "BitLocker or device encryption protects data on a lost PC. Check Settings > Privacy & security > Device encryption or Manage BitLocker. Back up the recovery key. Initial encryption can slow disk-heavy games.");
    Text integrity;
    hr = wmi.Query(L"ROOT\\Microsoft\\Windows\\DeviceGuard",L"SELECT SecurityServicesRunning FROM Win32_DeviceGuard",
        [&](Object o){ integrity = ArrayContains(o,L"SecurityServicesRunning",2); });
    add("hvci","Memory integrity",Enabled(integrity,hr),false,
        "Uses virtualization to isolate kernel code checks. Review Device security > Core isolation. Update incompatible drivers first and compare frame times. Some hardware and anti-cheat tools may be affected.");
    add("uac","User Account Control",Enabled(ReadDword(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",L"EnableLUA")),true,
        "Separates administrator operations from normal apps. Open Change User Account Control settings and use the default notification level. Legacy tools may require prompts or a restart.");
    add("tamper","Defender tamper protection",thirdParty ? "Other provider active" : Enabled(tamper,defender),true,
        "Helps block unauthorized Defender changes. Check Virus & threat protection > Manage settings. Managed policies may control this switch. Some tuning utilities can be blocked.");
    auto update = UpdateStatus();
    add("updates","Windows security updates",update,true,
        "The last successful Windows Update search does not verify patch compliance. Check Settings > Windows Update for missing patches. Schedule downloads and restarts outside gaming hours.",
        update.find("Last search ") == 0 && std::atoi(update.c_str()+12) > 14);
    const auto deny = ReadDword(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Terminal Server",L"fDenyTSConnections");
    add("rdp","Remote Desktop",deny == "1" ? "Disabled" : deny == "0" ? "Enabled" : "Unknown",false,
        "Allows remote interactive sessions when network rules permit. Disable unused access in Settings > System > Remote Desktop. If needed, keep Network Level Authentication on. Turning it off can disconnect remote workflows.");
    return rows;
}

Text Fingerprint(const std::wstring& value)
{
    BYTE hash[32] {};
    DWORD size = sizeof(hash);
    if (!CryptHashCertificate2(L"SHA256",0,nullptr,reinterpret_cast<const BYTE*>(value.data()),
        static_cast<DWORD>(value.size()*sizeof(wchar_t)),hash,&size)) return {};
    Text result;
    for (auto b : hash) { result += "0123456789abcdef"[b >> 4]; result += "0123456789abcdef"[b & 15]; }
    return result;
}
std::wstring Executable(std::wstring command)
{
    wchar_t expanded[32768] {};
    auto length = ExpandEnvironmentStringsW(command.c_str(),expanded,32768);
    if (length && length <= 32768) command = expanded;
    if (command.empty()) return {};
    if (command[0] == L'"') return command.substr(1,command.find(L'"',1)-1);
    std::wstring lower = command;
    CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));
    for (auto ext : {L".exe",L".sys",L".com",L".bat",L".cmd"})
    {
        auto pos = lower.find(ext);
        if (pos != std::wstring::npos) return command.substr(0,pos+4);
    }
    return command.substr(0,command.find_first_of(L" \t"));
}
Text Signature(const Text& raw)
{
    auto file = Wide(raw);
    // Do not contact network paths or certificate servers while inspecting a change.
    if (file.size() < 3 || file[1] != L':' || file[2] != L'\\' ||
        GetDriveTypeW(file.substr(0,3).c_str()) != DRIVE_FIXED) return "Signature unavailable";
    WINTRUST_FILE_INFO info {};
    info.cbStruct = sizeof(info);
    info.pcwszFilePath = file.c_str();
    WINTRUST_DATA data {};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &info;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG result = WinVerifyTrust(nullptr,&policy,&data);
    Text label = result == ERROR_SUCCESS ? "Signature verified offline" :
        result == TRUST_E_NOSIGNATURE ? "No embedded signature found" : "Signature unverified";
    auto provider = WTHelperProvDataFromStateData(data.hWVTStateData);
    auto signer = provider ? WTHelperGetProvSignerFromChain(provider,0,FALSE,0) : nullptr;
    if (signer && signer->csCertChain && signer->pasCertChain[0].pCert)
    {
        wchar_t display[256] {};
        if (CertGetNameStringW(signer->pasCertChain[0].pCert,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,nullptr,display,256)>1)
            label += "   /   " + Utf8(display);
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr,&policy,&data);
    return label;
}
HRESULT RunKey(HKEY hive, const std::wstring& path, Entries& entries)
{
    HKEY handle = nullptr;
    auto status = RegOpenKeyExW(hive,path.c_str(),0,KEY_QUERY_VALUE,&handle);
    if (status == ERROR_FILE_NOT_FOUND) return S_OK;
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> guard(handle, RegCloseKey);
    for (DWORD i=0; i<4096; ++i)
    {
        wchar_t name[16384] {}, data[32768] {};
        DWORD len = 16384, size = sizeof(data)-sizeof(wchar_t), type = 0;
        status = RegEnumValueW(handle,i,name,&len,nullptr,&type,reinterpret_cast<BYTE*>(data),&size);
        if (status == ERROR_NO_MORE_ITEMS) return S_OK;
        if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
        if (type != REG_SZ && type != REG_EXPAND_SZ) continue;
        const auto key = Utf8(name);
        entries[key] = {key,Utf8(Executable(data)),Utf8(path),Fingerprint(data),{}};
    }
    return E_FAIL;
}
HRESULT StartupFolder(REFKNOWNFOLDERID folder, Entries& entries)
{
    PWSTR raw = nullptr;
    auto hr = SHGetKnownFolderPath(folder,KF_FLAG_DONT_VERIFY,nullptr,&raw);
    if (FAILED(hr)) return hr;
    std::filesystem::path path(raw);
    CoTaskMemFree(raw);
    if (path.wstring().rfind(L"\\\\",0)==0 || GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED) return E_ACCESSDENIED;
    std::error_code ec;
    std::filesystem::directory_iterator it(path,ec), end;
    if (ec == std::errc::no_such_file_or_directory) return S_OK;
    for (; !ec && it!=end; it.increment(ec))
    {
        if (!it->is_regular_file(ec)) { if (ec) break; continue; }
        const auto name = Utf8(it->path().filename().wstring());
        if (name == "desktop.ini") continue;
        auto command = it->path().wstring();
        if (!_wcsicmp(it->path().extension().c_str(),L".lnk"))
        {
            ComPtr<IShellLinkW> link;
            ComPtr<IPersistFile> persist;
            wchar_t target[32768] {};
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))) &&
                SUCCEEDED(link.As(&persist)) && SUCCEEDED(persist->Load(command.c_str(),STGM_READ)) &&
                link->GetPath(target,32768,nullptr,SLGP_RAWPATH)==S_OK && target[0]) command = target;
        }
        auto modified = it->last_write_time(ec);
        if (ec) break;
        entries[name] = {name,Utf8(command),Utf8(it->path().wstring()),std::to_string(modified.time_since_epoch().count()),{}};
    }
    return ec ? HRESULT_FROM_WIN32(ec.value()) : S_OK;
}
std::wstring ObjectText(Object obj)
{
    BSTR text = nullptr;
    if (FAILED(obj->GetObjectText(0,&text)) || !text) return {};
    std::wstring result(text);
    SysFreeString(text);
    return result;
}
constexpr auto ServiceRoot=L"SYSTEM\\CurrentControlSet\\Services";
std::wstring ServiceKey(const Text& id) { return std::wstring(ServiceRoot)+L"\\"+Wide(id); }

Text RegistryString(const std::wstring& path,const wchar_t* field)
{
    wchar_t buffer[32768]{};
    DWORD size=sizeof(buffer);
    auto error=RegGetValueW(HKEY_LOCAL_MACHINE,path.c_str(),field,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,
        nullptr,buffer,&size);
    return error==ERROR_SUCCESS?Utf8(buffer):Text{};
}

Text FileVersion(const Text& file)
{
    const auto path=Wide(file);
    if (path.size()<4 || path[1]!=L':' || path[2]!=L'\\' ||
        GetDriveTypeW(path.substr(0,3).c_str())!=DRIVE_FIXED) return {};
    DWORD unused=0;
    auto size=GetFileVersionInfoSizeW(path.c_str(),&unused);
    if (!size || size>1024*1024) return {};
    std::vector<BYTE> data(size);
    VS_FIXEDFILEINFO* info=nullptr;
    UINT bytes=0;
    if (!GetFileVersionInfoW(path.c_str(),0,size,data.data()) ||
        !VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&info),&bytes) ||
        bytes<sizeof(VS_FIXEDFILEINFO) || info->dwSignature!=0xfeef04bd) return {};
    return std::to_string(HIWORD(info->dwFileVersionMS))+"."+std::to_string(LOWORD(info->dwFileVersionMS))+"."+
        std::to_string(HIWORD(info->dwFileVersionLS))+"."+std::to_string(LOWORD(info->dwFileVersionLS));
}

Time PendingRestartTime()
{
    HKEY key=nullptr;
    constexpr auto pending=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending";
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,pending,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS) return false;
    FILETIME last{};
    auto result=RegQueryInfoKeyW(key,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&last);
    RegCloseKey(key);
    ULARGE_INTEGER value{};
    value.LowPart=last.dwLowDateTime;
    value.HighPart=last.dwHighDateTime;
    return result==ERROR_SUCCESS?static_cast<Time>(value.QuadPart/10000000)-11644473600LL:0;
}

// A restart can refresh the CBS marker. For older changes, also look for
// a Windows Update transaction moving a staged package to Installed.
bool ServicingInstallAt(Time observed)
{
    const auto utc=[](Time seconds){
        ULARGE_INTEGER ticks{};
        ticks.QuadPart=(seconds+11644473600LL)*10000000ULL;
        FILETIME file{ticks.LowPart,ticks.HighPart};
        SYSTEMTIME st{};
        FileTimeToSystemTime(&file,&st);
        wchar_t buffer[32]{};
        swprintf_s(buffer,L"%04u-%02u-%02uT%02u:%02u:%02u.000Z",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond);
        return std::wstring(buffer);
    };
    auto query=L"*[System[Provider[@Name='Microsoft-Windows-Servicing'] and EventID=1 and TimeCreated[@SystemTime>='"+
        utc(observed-1200)+L"' and @SystemTime<='"+utc(observed)+L"']]]";
    auto events=EvtQuery(nullptr,L"Setup",query.c_str(),EvtQueryChannelPath|EvtQueryReverseDirection);
    if (!events) return false;
    bool found=false;
    for (int i=0;i<16 && !found;++i)
    {
        EVT_HANDLE event=nullptr;
        DWORD count=0,bytes=0,properties=0;
        if (!EvtNext(events,1,&event,100,0,&count)) break;
        wchar_t xml[4096]{};
        if (EvtRender(nullptr,event,EvtRenderEventXml,sizeof(xml),xml,&bytes,&properties))
            found=wcsstr(xml,L"<CbsPackageInitiateChanges") && wcsstr(xml,L"<Client>UpdateAgentLCU</Client>") &&
                wcsstr(xml,L"<InitialPackageState>5064</InitialPackageState>") &&
                wcsstr(xml,L"<IntendedPackageState>5112</IntendedPackageState>");
        EvtClose(event);
    }
    EvtClose(events);
    return found;
}

void CollectServiceEvidence(const Model& model,const Entries& previous,Entries& entries,int& budget,const std::atomic_bool& stop)
{
    wchar_t system[MAX_PATH]{},windows[MAX_PATH]{};
    if (!GetSystemDirectoryW(system,MAX_PATH) || !GetWindowsDirectoryW(windows,MAX_PATH)) return;
    const auto host=std::wstring(system)+L"\\svchost.exe";
    const auto installer=std::wstring(windows)+L"\\servicing\\TrustedInstaller.exe";
    std::set<Text> oldVersions;
    for (const auto& [id,item] : previous)
        if (!entries.count(id) || item.path!=entries.at(id).path)
            oldVersions.insert(PathVersion(item.path));
    for (const auto& e : model.history)
        if (e.section==Startup && e.kind=="startup" && e.row.level==Review &&
            e.row.key.find("Services/")==0 && e.row.title.find("Removed   ")==0 &&
            e.row.detail.find("Signature verified offline   /   ")!=Text::npos)
            oldVersions.insert(PathVersion(e.row.detail));
    oldVersions.erase("");
    for (auto& [id,item] : entries)
    {
        if (stop) return;
        const auto version=PathVersion(item.path);
        if (version.empty() && id!="BITS" && id!="TrustedInstaller") continue;
        const auto command=RegistryString(ServiceKey(id),L"ImagePath");
        if (command.empty() || Fingerprint(Wide(command))!=item.stamp) continue;
        if (id=="BITS")
        {
            auto dll=RegistryString(ServiceKey(id)+L"\\Parameters",L"ServiceDll");
            item.bitsHost=!_wcsicmp(Wide(item.path).c_str(),host.c_str()) &&
                !_wcsicmp(Wide(command).c_str(),(host+L" -k netsvcs -p").c_str()) &&
                !_wcsicmp(Wide(dll).c_str(),(std::wstring(system)+L"\\qmgr.dll").c_str()) &&
                item.fields["Type"]=="32" && item.fields["Account"]=="LocalSystem" &&
                item.fields.count("RequiredPrivileges") && item.fields.count("Permissions");
            continue;
        }
        if (id=="TrustedInstaller")
        {
            if (!_wcsicmp(Wide(command).c_str(),installer.c_str()) &&
                !_wcsicmp(Wide(item.fields["Account"]).c_str(),L"LocalSystem") &&
                item.fields["Type"]=="16") item.servicing=PendingRestartTime();
            if (item.servicing>0)
            {
                int remaining=8;
                for (auto it=model.history.rbegin();it!=model.history.rend() && remaining && !stop;++it)
                {
                    const auto& r=it->row;
                    if (it->kind!="startup" || r.key!="Services/TrustedInstaller" || r.level!=Review ||
                        r.when<=0 || r.when>Now() || r.title.find("Modified   ")!=0) continue;
                    --remaining;
                    if (ServicingInstallAt(r.when)) item.servicingUpdates.insert(r.when);
                }
            }
            continue;
        }
        const auto at=command.find(item.path);
        const auto versionAt=item.path.find(version);
        if (at>1 || (at==1 && command.front()!='"') || versionAt==Text::npos || FileVersion(item.path)!=version) continue;
        if (item.signature.empty() && budget>0)
        {
            --budget;
            item.signature=Signature(item.path);
        }
        else if (!oldVersions.empty() && item.signature.find("Signature verified offline   /   ")==0)
        {
            // Recheck the live file before using a cached publisher to explain
            // a historical replacement, even when its command hasn't changed.
            if (budget<=0) continue;
            --budget;
            item.signature=Signature(item.path);
        }
        if (item.signature.find("Signature verified offline   /   ")!=0) continue;
        item.verifiedVersion=version;
        // Prove that substituting only the executable version reproduces the
        // prior command hash. Do not save arguments or normalize their content.
        for (const auto& from : oldVersions)
        {
            if (from==version) continue;
            auto prior=command;
            prior.replace(at+versionAt,version.size(),from);
            item.previousCommands[from]=Fingerprint(Wide(prior));
        }
    }
}

void ServiceFields(const Text& name,Entry& entry)
{
    const auto path=ServiceKey(name);
    // Absent and unreadable values have different meanings. An omitted
    // property is carried forward by Compare, never compared as deletion.
    for (auto field : {L"RequiredPrivileges",L"ServiceSidType",L"DelayedAutoStart",L"Parameters\\ServiceDll"})
    {
        const bool dll=wcschr(field,L'\\')!=nullptr;
        std::vector<wchar_t> data(8192);
        DWORD size=static_cast<DWORD>(data.size()*sizeof(wchar_t));
        auto status=RegGetValueW(HKEY_LOCAL_MACHINE,(path+(dll?L"\\Parameters":L"")).c_str(),
            dll?L"ServiceDll":field,RRF_RT_ANY|RRF_NOEXPAND,nullptr,data.data(),&size);
        auto label=dll?"Service DLL":Utf8(field);
        if (status==ERROR_FILE_NOT_FOUND || status==ERROR_PATH_NOT_FOUND) entry.fields[label]="Absent";
        else if (status==ERROR_SUCCESS)
        {
            if (dll) entry.fields[label]=Utf8(std::wstring(data.data(),wcsnlen(data.data(),data.size())));
            else if (size==sizeof(DWORD))
            {
                DWORD value;
                memcpy(&value,data.data(),sizeof(value));
                entry.fields[label]=std::to_string(value);
            }
            else
            {
                std::wstring list(data.data(),size/sizeof(wchar_t));
                std::replace(list.begin(),list.end(),L'\0',L' ');
                entry.fields[label]=Utf8(list);
            }
        }
    }
}

bool Templates(Entries& result,const std::atomic_bool& stop)
{
    HKEY root=nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,ServiceRoot,0,KEY_ENUMERATE_SUB_KEYS,&root)!=ERROR_SUCCESS) return false;
    std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> guard(root, RegCloseKey);
    for (DWORD i=0;!stop && i<8192;++i)
    {
        wchar_t name[512]{};
        DWORD length=512;
        auto status=RegEnumKeyExW(root,i,name,&length,nullptr,nullptr,nullptr,nullptr);
        if (status==ERROR_NO_MORE_ITEMS) return true;
        if (status!=ERROR_SUCCESS) return false;
        auto type=ReadDword(root,name,L"Type");
        if ((std::atoi(type.c_str())&(SERVICE_USER_SERVICE|SERVICE_USERSERVICE_INSTANCE))!=SERVICE_USER_SERVICE) continue;
        auto id=Utf8(name);
        auto path=ServiceKey(id);
        auto command=RegistryString(path,L"ImagePath");
        auto mode=ReadDword(root,name,L"Start");
        if (command.empty() || mode.empty()) return false;
        Entry entry{id,Utf8(Executable(Wide(command))),id,Fingerprint(Wide(command)),{}};
        entry.fields={{"Type",type},{"Start mode",mode},{"Account",RegistryString(path,L"ObjectName")}};
        ServiceFields(id,entry);
        result.emplace(id,std::move(entry));
    }
    return false;
}

void VerifyInstances(Entries& entries,const Entries& templates)
{
    for (auto& [id,entry] : entries)
    {
        auto base=ServiceBase(id);
        auto known=templates.find(base);
        if (known==templates.end()) continue;
        const auto& expected=known->second;
        const auto path=ServiceKey(id);
        const auto type=ReadDword(HKEY_LOCAL_MACHINE,path.c_str(),L"Type");
        auto mode=ReadDword(HKEY_LOCAL_MACHINE,path.c_str(),L"Start");
        if (MatchesTemplate(id,entry,expected,type,mode)) entry.instanceOf=base;
    }
}

ComPtr<ITaskFolder> TaskRoot()
{
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root;
    Value empty;
    if (SUCCEEDED(CoCreateInstance(__uuidof(TaskScheduler),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service))) &&
        SUCCEEDED(service->Connect(empty,empty,empty,empty))) service->GetFolder(Bstr(L"\\"),&root);
    return root;
}

bool MissingConfirmed(const Text& source,const Text& id)
{
    if (source=="Scheduled tasks")
    {
        auto root=TaskRoot();
        ComPtr<IRegisteredTask> task;
        if (!root) return false;
        auto hr=root->GetTask(Bstr(Wide(id).c_str()),&task);
        return hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
    }
    if (source=="Services" || source=="Drivers" || source=="Service templates")
    {
        HKEY key=nullptr;
        auto status=RegOpenKeyExW(HKEY_LOCAL_MACHINE,ServiceKey(id).c_str(),0,KEY_QUERY_VALUE,&key);
        if (status==ERROR_SUCCESS) RegCloseKey(key);
        return status==ERROR_FILE_NOT_FOUND;
    }
    return true;
}

// Only definition objects are fingerprinted. No top-level scheduler state,
// last/next execution times, return codes or provider metadata.
bool TaskDefinition(Object obj,Entry& task,const Entry* previous)
{
    for (auto field : {L"Actions",L"Triggers",L"Principal",L"Settings"})
    {
        Value v;
        if (FAILED(obj->Get(field,0,&v,nullptr,nullptr))) return false;
        std::wstring definition;
        Text boundary;
        unsigned timers=0;
        auto append=[&](IUnknown* unknown){
            ComPtr<IWbemClassObject> item;
            if (!unknown || FAILED(unknown->QueryInterface(IID_PPV_ARGS(&item)))) return false;
            auto text=ObjectText(item.Get());
            if (text.empty()) return false;
            definition+=std::to_wstring(text.size())+L":"+text;
            if (!wcscmp(field,L"Principal"))
            {
                task.fields["Run level"]=Get(item.Get(),L"RunLevel");
                task.fields["Run as"]=Get(item.Get(),L"UserId")+" "+Get(item.Get(),L"GroupId");
            }
            if (!wcscmp(field,L"Settings")) task.fields["Enabled"]=Get(item.Get(),L"Enabled");
            if (!wcscmp(field,L"Actions") || !wcscmp(field,L"Triggers"))
            {
                const bool action=!wcscmp(field,L"Actions");
                auto& summary=task.fields[action?"Action details":"Trigger details"];
                Text type=Get(item.Get(),L"__CLASS");
                if (type.find("MSFT_Task")==0) type.erase(0,9);
                if (!summary.empty()) summary+=", ";
                summary+=type;
                for (auto name : {L"Execute",L"ClassId",L"StartBoundary",L"EndBoundary",L"Delay"})
                {
                    auto value=Get(item.Get(),name);
                    if (!value.empty()) summary+=" "+value;
                }
                if (!action)
                {
                    if (type=="TimeTrigger")
                    {
                        ++timers;
                        boundary=Get(item.Get(),L"StartBoundary");
                    }
                    Value repetition;
                    ComPtr<IWbemClassObject> pattern;
                    if (SUCCEEDED(item->Get(L"Repetition",0,&repetition,nullptr,nullptr)) &&
                        repetition.vt==VT_UNKNOWN && repetition.punkVal &&
                        SUCCEEDED(repetition.punkVal->QueryInterface(IID_PPV_ARGS(&pattern))))
                    {
                        auto interval=Get(pattern.Get(),L"Interval");
                        if (!interval.empty()) summary+=" every "+interval;
                    }
                }
            }
            return true;
        };
        if (v.vt==(VT_ARRAY|VT_UNKNOWN) && v.parray)
        {
            LONG first,last;
            if (FAILED(SafeArrayGetLBound(v.parray,1,&first)) || FAILED(SafeArrayGetUBound(v.parray,1,&last))) return false;
            for (LONG i=first;i<=last;++i)
            {
                ComPtr<IUnknown> element;
                if (FAILED(SafeArrayGetElement(v.parray,&i,element.GetAddressOf())) || !append(element.Get())) return false;
            }
        }
        else if (v.vt==VT_UNKNOWN) { if (!append(v.punkVal)) return false; }
        else if (v.vt!=VT_NULL && v.vt!=VT_EMPTY) return false;
        if (definition.empty() && wcscmp(field,L"Triggers")) return false;
        task.fields[Utf8(field)]=Fingerprint(definition);
        if (!wcscmp(field,L"Triggers") && timers==1 && !boundary.empty())
        {
            task.fields["Start boundary"]=boundary;
            if (!previous || !previous->fields.count("Start boundary") || !previous->fields.count("Triggers")) continue;
            const auto& prior=previous->fields.at("Start boundary");
            // An equal-length substitution also preserves the length prefixes of
            // every embedded WMI object. A second change invalidates the proof.
            if (prior.size()!=boundary.size() || prior.size()<19 || prior.substr(19)!=boundary.substr(19) ||
                prior>=boundary || prior.substr(0,10)!=boundary.substr(0,10)) continue;
            const auto at=definition.find(Wide(boundary));
            if (at==std::wstring::npos || definition.find(Wide(boundary),at+1)!=std::wstring::npos) continue;
            definition.replace(at,boundary.size(),Wide(prior));
            task.rescheduled=Fingerprint(definition)==previous->fields.at("Triggers");
        }
    }
    return true;
}

Text TaskPath(Object obj)
{
    Value actions;
    if (FAILED(obj->Get(L"Actions",0,&actions,nullptr,nullptr)) || actions.vt != (VT_ARRAY|VT_UNKNOWN) || !actions.parray) return {};
    LONG i = 0;
    ComPtr<IUnknown> unk;
    ComPtr<IWbemClassObject> action;
    if (SUCCEEDED(SafeArrayGetLBound(actions.parray,1,&i)) &&
        SUCCEEDED(SafeArrayGetElement(actions.parray,&i,unk.GetAddressOf())) && unk && SUCCEEDED(unk.As(&action)))
        return Get(action.Get(),L"Execute");
    return {};
}
}

Text CheckSignature(const Text& path) { return Signature(path); }

void InspectUpdateCache(Snapshot& out)
{
    auto& checks = out.rows[Protection];
    auto item = std::find_if(checks.begin(),checks.end(),[](const auto& r){return r.key=="updates";});
    if (item == checks.end()) return;
    ComPtr<IUpdateSession> session;
    ComPtr<IUpdateSearcher> searcher;
    ComPtr<ISearchResult> result;
    ComPtr<IUpdateCollection> updates;
    OperationResultCode status = orcNotStarted;
    LONG count = 0;
    // WUA's Security Updates classification. Never contact a server or install.
    Bstr query(L"IsInstalled=0 and CategoryIDs contains '0fa1201d-4330-4fa8-8ae9-b877473b6441'");
    if (FAILED(CoCreateInstance(__uuidof(UpdateSession),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&session))) ||
        FAILED(session->CreateUpdateSearcher(&searcher)) || FAILED(searcher->put_Online(VARIANT_FALSE)) ||
        FAILED(searcher->Search(query,&result)) || !result || FAILED(result->get_ResultCode(&status)) ||
        status != orcSucceeded || FAILED(result->get_Updates(&updates)) || FAILED(updates->get_Count(&count)))
    {
        item->summary = "Offline check unavailable";
        return;
    }
    item->summary = std::to_string(count) + " pending in local catalog";
    if (count) item->level = Review;
}

void InspectWindows(Model& model, Snapshot& out, CoverageMap& coverage, const std::atomic_bool& stop, bool startupOnly)
{
    Wmi wmi(stop);
    if (!startupOnly)
    {
        auto& checks = out.rows[Protection];
        checks = ProtectionRows(wmi);
        if (stop) return;
        model.CheckProtection(checks, Now());
    }
    int budget = 12;
    const auto apply = [&](const Text& source, HRESULT hr, Entries& entries)
    {
        if (stop) return;
        if (entries.size() > 4096) hr = HRESULT_FROM_WIN32(ERROR_MORE_DATA);
        auto existing = model.baseline.find(source);
        if (SUCCEEDED(hr) && existing!=model.baseline.end())
            for (const auto& [id,old] : existing->second)
            {
                if (stop) return;
                const auto current=entries.find(id);
                const bool lostPath=(source=="Services" || source=="Drivers") && current!=entries.end() &&
                    !old.path.empty() && current->second.path.empty();
                if (lostPath || (current==entries.end() && !MissingConfirmed(source,id)))
                {
                    hr=HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY);
                    break;
                }
            }
        coverage[source] = {source,source,FAILED(hr) ? ErrorText(hr) : std::to_string(entries.size()) + " entries checked",
            "Startup snapshots run at launch, on return, on refresh and every 15 minutes. Changes between snapshots can be missed. Command arguments are fingerprinted rather than stored.",
            FAILED(hr) ? Info : Normal};
        if (FAILED(hr))
        {
            if (hr==HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY))
            {
                coverage[source].summary="Incomplete check";
                coverage[source].detail="Some entries could not be verified. The last successful inventory has been kept.";
            }
            return;
        }
        if (existing != model.baseline.end())
            for (auto& [key, item] : entries)
            {
                auto previous = existing->second.find(key);
                if (previous != existing->second.end() && previous->second.path == item.path &&
                    (previous->second.stamp == item.stamp || source=="Scheduled tasks"))
                    item.signature = previous->second.signature;
                else if (!item.path.empty() && budget > 0 && !stop)
                {
                    --budget;
                    item.signature = Signature(item.path);
                }
            }
        if (source=="Services" && !stop)
        {
            static const Entries empty;
            CollectServiceEvidence(model,existing==model.baseline.end()?empty:existing->second,entries,budget,stop);
        }
        if (!stop) model.Compare(source,std::move(entries),Now());
    };
    for (auto hive : {HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE})
        for (auto branch : {L"Run",L"RunOnce",L"Policies\\Explorer\\Run"})
            for (bool wow : {false,true})
            {
                if (stop) return;
                if (wow && hive == HKEY_CURRENT_USER) continue;
                std::wstring path = wow ? L"SOFTWARE\\WOW6432Node\\" : L"SOFTWARE\\";
                path += L"Microsoft\\Windows\\CurrentVersion\\";
                path += branch;
                Entries entries;
                Text name = hive == HKEY_CURRENT_USER ? "User " : wow ? "Machine 32-bit " : "Machine ";
                auto hr = RunKey(hive,path,entries);
                apply(name + Utf8(branch),hr,entries);
            }
    for (bool user : {true,false})
    {
        Entries entries;
        auto hr = StartupFolder(user ? FOLDERID_Startup : FOLDERID_CommonStartup,entries);
        apply(user ? "User startup folder" : "Shared startup folder",hr,entries);
    }
    if (startupOnly) return;
    Entries templates;
    const bool validTemplates=Templates(templates,stop);
    SC_HANDLE manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    for (bool drivers : {false,true})
    {
        Entries entries;
        bool incomplete=false;
        auto hr = wmi.Query(L"ROOT\\CIMV2", drivers ?
            L"SELECT Name,DisplayName,PathName,StartMode FROM Win32_SystemDriver" :
            L"SELECT Name,DisplayName,PathName,StartMode,StartName FROM Win32_Service", [&](Object o){
                auto command = Wide(Get(o,L"PathName"));
                auto name = Get(o,L"Name");
                auto mode=Get(o,L"StartMode"), account=Get(o,L"StartName");
                if (name.empty() || mode.empty() || entries.count(name)) { incomplete=true; return; }
                Entry item{Get(o,L"DisplayName"),Utf8(Executable(command)),name+"   /   "+mode+"   "+account,
                    Fingerprint(command),{}};
                item.fields={{"Start mode",mode},{"Account",account}};
                auto type=ReadDword(HKEY_LOCAL_MACHINE,ServiceKey(name).c_str(),L"Type");
                if (!type.empty()) item.fields["Type"]=type;
                ServiceFields(name,item);
                if (manager)
                {
                    if (SC_HANDLE service=OpenServiceW(manager,Wide(name).c_str(),READ_CONTROL))
                    {
                        std::vector<wchar_t> data(8192);
                        DWORD bytes=0;
                        if (QueryServiceObjectSecurity(service,DACL_SECURITY_INFORMATION|OWNER_SECURITY_INFORMATION,
                            data.data(),static_cast<DWORD>(data.size()*sizeof(wchar_t)),&bytes))
                            item.fields["Permissions"]=Fingerprint(std::wstring(data.data(),bytes/sizeof(wchar_t)));
                        CloseServiceHandle(service);
                    }
                }
                entries.emplace(name,std::move(item));
            });
        if (!drivers && validTemplates) VerifyInstances(entries,templates);
        if (SUCCEEDED(hr) && (incomplete || entries.empty())) hr=HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY);
        apply(drivers ? "Drivers" : "Services",hr,entries);
    }
    if (manager) CloseServiceHandle(manager);
    apply("Service templates",validTemplates?S_OK:E_FAIL,templates);
    Entries tasks;
    bool incomplete=false;
    auto hr = wmi.Query(L"ROOT\\Microsoft\\Windows\\TaskScheduler",
        L"SELECT TaskName,TaskPath,Actions,Triggers,Settings,Principal FROM MSFT_ScheduledTask",[&](Object o) {
        auto name = Get(o,L"TaskName"), key = Get(o,L"TaskPath") + name;
        if (name.empty() || key==name || tasks.count(key)) { incomplete=true; return; }
        Entry entry{name,TaskPath(o),key,{},{}};
        const auto previous=model.baseline.find("Scheduled tasks");
        const auto prior=previous!=model.baseline.end() && previous->second.count(key)?&previous->second.at(key):nullptr;
        if (!TaskDefinition(o,entry,prior)) { incomplete=true; return; }
        // Compare against the old format exactly once during upgrade.
        if (prior && prior->fields.empty())
            entry.stamp=Fingerprint(ObjectText(o));
        tasks.emplace(key,std::move(entry));
    });
    if (SUCCEEDED(hr) && (incomplete || tasks.empty())) hr=HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY);
    if (SUCCEEDED(hr) && !stop)
        if (auto root=TaskRoot())
            for (auto& [key,entry] : tasks)
            {
                if (stop) return;
                ComPtr<IRegisteredTask> task;
                BSTR descriptor=nullptr;
                if (SUCCEEDED(root->GetTask(Bstr(Wide(key).c_str()),&task)) &&
                    SUCCEEDED(task->GetSecurityDescriptor(OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&descriptor)) && descriptor)
                {
                    entry.fields["Permissions"]=Fingerprint(descriptor);
                    PSECURITY_DESCRIPTOR security=nullptr;
                    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor,SDDL_REVISION_1,&security,nullptr))
                    {
                        PSID owner=nullptr;
                        BOOL defaulted=FALSE;
                        LPWSTR sid=nullptr;
                        if (GetSecurityDescriptorOwner(security,&owner,&defaulted) && owner && ConvertSidToStringSidW(owner,&sid))
                        {
                            entry.fields["Owner SID"]=Utf8(sid);
                            LocalFree(sid);
                        }
                        LocalFree(security);
                    }
                }
                SysFreeString(descriptor);
            }
    apply("Scheduled tasks",hr,tasks);
    Entries bindings;
    incomplete=false;
    hr = wmi.Query(L"ROOT\\subscription",L"SELECT * FROM __FilterToConsumerBinding",[&](Object o) {
        const auto filter = Get(o,L"Filter"), consumer = Get(o,L"Consumer");
        auto definition=ObjectText(o);
        if (filter.empty() || consumer.empty() || definition.empty() || bindings.count(filter+consumer)) incomplete=true;
        bindings[filter + consumer] = {consumer,{},filter,Fingerprint(definition),{}};
    });
    if (SUCCEEDED(hr) && incomplete) hr=HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY);
    apply("WMI subscriptions",hr,bindings);
}
}
