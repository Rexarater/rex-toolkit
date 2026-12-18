#include "Security.h"
#include <winevt.h>
#include <xmllite.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <array>

namespace rex::security
{
using Microsoft::WRL::ComPtr;
namespace
{
Time Utc(const Text& value)
{
    unsigned y, m, d, h, min, s;
    if (sscanf_s(value.c_str(), "%u-%u-%uT%u:%u:%u", &y, &m, &d, &h, &min, &s) != 6) return 0;
    SYSTEMTIME st {WORD(y), WORD(m), 0, WORD(d), WORD(h), WORD(min), WORD(s), 0};
    FILETIME ft {};
    if (!SystemTimeToFileTime(&st, &ft)) return 0;
    ULARGE_INTEGER t {};
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    return static_cast<Time>(t.QuadPart / 10000000) - 11644473600LL;
}
Text Reason(const Text& code)
{
    if (code == "0xc000006a") return "Incorrect password";
    if (code == "0xc0000064") return "Unknown account";
    if (code == "0xc0000234") return "Account locked";
    if (code == "0xc0000072") return "Disabled account";
    if (code == "0xc000006d") return "Credentials rejected";
    if (code == "0xc000015b") return "Sign-in type not granted";
    return code.empty() ? "Not provided" : code;
}
}

Observation Decode(const std::wstring& xml, bool historical)
{
    if (xml.empty() || xml.size() > 131072) return {};
    ComPtr<IXmlReader> reader;
    if (FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(reader.GetAddressOf()), nullptr))) return {};
    const auto bytes = Utf8(xml);
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
    if (!stream || FAILED(reader->SetInput(stream.Get()))) return {};
    reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    std::map<Text, Text> fields;
    Text name;
    XmlNodeType type {};
    auto value = [&]() -> Text {
        const wchar_t* raw = nullptr;
        UINT size = 0;
        if (FAILED(reader->GetValue(&raw, &size)) || !raw) return {};
        return Utf8(std::wstring(raw, std::min(512u, size)));
    };
    while (reader->Read(&type) == S_OK)
    {
        if (type == XmlNodeType_Element)
        {
            const wchar_t* tag = nullptr;
            if (FAILED(reader->GetLocalName(&tag, nullptr)) || !tag) return {};
            name = Utf8(tag);
            if (name == "TimeCreated" && reader->MoveToAttributeByName(L"SystemTime", nullptr) == S_OK)
                fields["time"] = value();
            else if (name == "Provider" && reader->MoveToAttributeByName(L"Name", nullptr) == S_OK)
                fields["provider"] = value();
            else if (name == "Data" && reader->MoveToAttributeByName(L"Name", nullptr) == S_OK)
                name = value();
            reader->MoveToElement();
        }
        else if (type == XmlNodeType_Text && !name.empty()) fields[name] = value();
        else if (type == XmlNodeType_EndElement) name.clear();
    }
    auto& f = fields;
    Observation e;
    e.when = Utc(f["time"]);
    if (!e.when || f["EventRecordID"].empty()) return {};
    e.historical = historical;
    e.key = f["Channel"] + "/" + f["EventRecordID"] + "/" + f["time"];
    e.account = f["TargetUserName"];
    e.accountSid = f["TargetUserSid"];
    const int id = std::atoi(f["EventID"].c_str());
    e.detail = Stamp(e.when) + "   /   " + f["Channel"] + "   /   Event " + f["EventID"];
    const auto line = [&](const Text& label, const Text& data) {
        if (!data.empty() && data != "-") e.detail += "\n" + label + "   " + data;
    };
    const auto set = [&](Text kind, Text title, Level level = Info) {
        e.kind = kind; e.title = title; e.level = level;
    };
    if (f["Channel"]=="Microsoft-Windows-HelloForBusiness/Operational")
    {
        if (id!=7001 || f["provider"]!="Microsoft-Windows-HelloForBusiness") return {};
        set("failure","Failed Windows Hello sign-in",Review);
        e.account=f["UserName"];
        line("Status",f["AuthenticationErrorStatus"]);
        line("Substatus",f["AuthenticationErrorSubStatus"]);
        e.detail+="\nWindows Hello reported a failed device sign-in. The exact sign-in method may be unknown.";
    }
    else if (f["Channel"]=="Microsoft-Windows-Biometrics/Operational")
    {
        // A sensor mismatch by itself can occur outside the sign-in screen.
        if ((id!=1400 && id!=1402) || f["provider"]!="Microsoft-Windows-Biometrics") return {};
        set("failure","Failed fingerprint sign-in",Review);
        e.account=f["Username"];
        line("Reason",id==1400?"Stored fingerprint sign-in credential was invalid":"No biometric sign-in credential was available");
    }
    else if (id == 4624 || id == 4625)
    {
        if (f["Channel"]!="Security") return {};
        const auto t = f["LogonType"];
        const bool remote = t == "10" || t == "12";
        const bool unlock = t == "7" || t == "13";
        if (id==4624)
        {
            if (!remote && !unlock && t != "2" && t != "11") return {};
            line("Target SID",e.accountSid);
            line("Target domain",f["TargetDomainName"]);
            line("Virtual account",f["VirtualAccount"]);
            line("Logon session",f["TargetLogonId"]);
            line("Linked session",f["TargetLinkedLogonId"]);
            line("Initiator SID",f["SubjectUserSid"]);
        }
        const Text origin=remote?"Remote desktop":unlock?"Workstation unlock":
            t=="2"?"Interactive":t=="11"?"Cached interactive":t=="3"?"Network":t=="4"?"Batch":
            t=="5"?"Service":t=="8"?"Network cleartext":t=="9"?"New credentials":
            t=="0"?"System":"Other or unspecified";
        line("Origin",origin);
        line("Logon type", t);
        line("Authentication", f["AuthenticationPackageName"]);
        line("Source IP", f["IpAddress"]);
        if (id == 4625)
        {
            set("failure",remote?"Failed remote sign-in":unlock?"Failed workstation unlock":
                t=="2" || t=="11"?"Failed interactive sign-in":t=="3"?"Failed network sign-in":
                t=="4"?"Failed batch sign-in":t=="5"?"Failed service sign-in":
                t=="8"?"Failed network cleartext sign-in":t=="9"?"Failed new credentials sign-in":
                "Failed Windows sign-in",Review);
            line("Workstation",f["WorkstationName"]);
            line("Process",f["ProcessName"]);
            const auto code = f["SubStatus"].empty() || f["SubStatus"] == "0x0" ? f["Status"] : f["SubStatus"];
            line("Reason", Reason(code));
            line("Status",f["Status"]);
            line("Substatus",f["SubStatus"]);
            if (t=="3" || t=="4" || t=="5" || t=="8" || t=="9")
                e.detail+="\nApplications and background tasks can generate this event without a person at the PC.";
        }
        else if (remote) set("remote", "Remote interactive sign-in", Urgent);
        else
        {
            const auto& sid=e.accountSid;
            const bool localSystem=sid=="S-1-5-18" || sid=="S-1-5-19" || sid=="S-1-5-20";
            const bool desktop=(sid.rfind("S-1-5-90-0-",0)==0 && e.account.rfind("DWM-",0)==0) ||
                (sid.rfind("S-1-5-96-0-",0)==0 && e.account.rfind("UMFD-",0)==0);
            const bool service=sid.rfind("S-1-5-80-",0)==0 && f["TargetDomainName"]=="NT SERVICE" &&
                (f["VirtualAccount"]=="%%1842" || f["VirtualAccount"]=="Yes");
            if (t=="2" && (localSystem || desktop || service) &&
                (f["IpAddress"].empty() || f["IpAddress"]=="-" || f["IpAddress"]=="127.0.0.1" || f["IpAddress"]=="::1"))
                set("system-login","Windows system session",Info);
            else set(unlock ? "unlock" : "login", unlock ? "Workstation unlocked" : "Interactive sign-in");
        }
    }
    else switch (id)
    {
    case 4800: set("lock","Workstation locked"); break;
    case 4801: set("unlock","Workstation unlocked"); break;
    case 4647: e.account = f["SubjectUserName"]; set("logoff","User signed out"); break;
    case 4740: set("lockout","Account locked out",Urgent); line("Source", f["CallerComputerName"]); break;
    case 6005: set("boot","Event Log started / possible startup"); break;
    case 6006: set("shutdown","Event Log stopped / possible shutdown"); break;
    case 6008: set("gap","Unexpected shutdown reported",Info); break;
    case 42:
        if (f["provider"]=="Microsoft-Windows-Kernel-Power")
        {
            if (f["EffectiveState"]=="5") set("hibernate","Computer entered hibernation");
            else set("sleep","Sleep or hibernation started");
        }
        break;
    case 1: if (f["provider"] == "Microsoft-Windows-Power-Troubleshooter") set("wake","Computer resumed"); break;
    case 1102: set("change","Security log cleared",Urgent); break;
    case 4697: case 4698: case 4699: case 4700: case 4701: case 4702:
    {
        const auto& entryName=id==4697?f["ServiceName"]:f["TaskName"];
        if (f["Channel"]!="Security" || entryName.empty()) return {};
        const Text action=id<=4698?"Added":id==4699?"Removed":"Modified";
        e.startupKey=(id==4697?"Services/":"Scheduled tasks/")+entryName;
        set("configuration-audit",action+"   "+entryName,Review);
        line("Entry",e.startupKey);
        line("Change",id==4700?"Enabled":id==4701?"Disabled":action);
        // Exclude TaskContent and ServiceFileName, which can contain secrets.
        break;
    }
    case 4719: set("change","Audit policy changed",Urgent); line("Policy change",f["AuditPolicyChanges"]); break;
    case 4720: set("change","User account created",Review); break;
    case 4704: case 4705:
        set("change",id==4704?"Account rights granted":"Account rights removed",Review);
        line("Rights",f["PrivilegeList"]); line("Account SID",f["TargetSid"]); break;
    case 4733:
        if (f["TargetSid"]!="S-1-5-32-544") return {};
        set("change","Member removed from Administrators",Review);
        line("Member",f["MemberName"]); line("SID",f["MemberSid"]); break;
    case 4732:
        if (f["TargetSid"] != "S-1-5-32-544") return {};
        set("change","Member added to Administrators",Urgent); line("Member",f["MemberName"]); line("SID",f["MemberSid"]); break;
    case 4946: case 4947: case 4948: case 4950: case 5025:
        set("change",id == 5025 ? "Firewall service stopped" : "Firewall configuration changed",id == 5025 ? Urgent : Review);
        line("Rule",f["RuleName"]); break;
    case 2003: case 2004: case 2005: case 2006:
        set("change","Firewall policy or rule changed",Review); line("Rule",f["RuleName"]); break;
    case 1116: set("threat","Defender reported a threat",Urgent); line("Detection",f["Threat Name"]); break;
    case 5001: set("change","Defender real-time protection disabled",Urgent); break;
    case 5007:
    {
        auto path = f["New Value"];
        if (path.empty()) path = f["NewValue"];
        auto lower = Wide(path);
        std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c){ return std::towlower(c); });
        if (lower.find(L"exclusions") == std::wstring::npos) return {};
        set("change","Defender exclusion changed",Urgent);
        line("New value",path);
        break;
    }
    case 7036:
    {
        const auto service = f["param1"];
        if (f["param2"] != "stopped" || (service.find("Defender") == Text::npos &&
            service.find("Security Center") == Text::npos && service.find("Firewall") == Text::npos &&
            service.find("Windows Event Log") == Text::npos)) return {};
        set("change","Security service stopped",Urgent); line("Service",service); break;
    }
    default: return {};
    }
    line("Account",e.account);
    line("Initiator",f["SubjectUserName"]);
    if (e.kind == "change") e.detail += "\nAdministrative actions and software updates can also cause this event.";
    return e;
}

}
