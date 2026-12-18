#include "SecurityHelper.h"
#include <lm.h>
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>

namespace rex::security
{
namespace
{
constexpr wchar_t PreferencesKey[] = L"Software\\RexToolkit\\Security";
using Service = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>,decltype(&CloseServiceHandle)>;
using Local = std::unique_ptr<void,decltype(&LocalFree)>;

struct Payload
{
    HRSRC resource = FindResourceW(nullptr,MAKEINTRESOURCEW(880),RT_RCDATA);
    DWORD size = resource ? SizeofResource(nullptr,resource) : 0;
    const BYTE* data = resource ? static_cast<const BYTE*>(LockResource(LoadResource(nullptr,resource))) : nullptr;
    bool Valid() const { return data && size>1024 && data[0]=='M' && data[1]=='Z'; }
    DWORD Extract(const std::wstring& path, bool replace) const
    {
        if (!Valid()) return ERROR_RESOURCE_DATA_NOT_FOUND;
        const auto temp = path+L".new";
        HANDLE file = CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file==INVALID_HANDLE_VALUE) return GetLastError();
        DWORD written=0;
        DWORD result = WriteFile(file,data,size,&written,nullptr) ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        if (!result && written!=size) result=ERROR_WRITE_FAULT;
        if (!result && !MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0)))
            result=GetLastError();
        if (result) DeleteFileW(temp.c_str());
        return result;
    }
};

DWORD State(SC_HANDLE service,DWORD target)
{
    SERVICE_STATUS status {};
    for (int i=0;i<200;++i)
    {
        if (!QueryServiceStatus(service,&status)) return GetLastError();
        if (status.dwCurrentState==target) return ERROR_SUCCESS;
        if (status.dwCurrentState==SERVICE_STOPPED)
            return status.dwWin32ExitCode ? status.dwWin32ExitCode : ERROR_SERVICE_NOT_ACTIVE;
        if (target==SERVICE_STOPPED && status.dwCurrentState==SERVICE_RUNNING && !ControlService(service,SERVICE_CONTROL_STOP,&status))
            return GetLastError();
        Sleep(100);
    }
    return ERROR_TIMEOUT;
}

DWORD ReaderGroup(PSID sid,bool add,bool* added=nullptr)
{
    BYTE group[SECURITY_MAX_SID_SIZE];
    DWORD size=sizeof(group);
    if (!CreateWellKnownSid(WinBuiltinEventLogReadersGroup,nullptr,group,&size)) return GetLastError();
    wchar_t name[256]{},domain[256]{};
    DWORD n=256,d=256;
    SID_NAME_USE use {};
    if (!LookupAccountSidW(nullptr,group,name,&n,domain,&d,&use)) return GetLastError();
    LOCALGROUP_MEMBERS_INFO_0 member{sid};
    auto info=reinterpret_cast<BYTE*>(&member);
    const auto result=add ? NetLocalGroupAddMembers(nullptr,name,0,info,1) : NetLocalGroupDelMembers(nullptr,name,0,info,1);
    if (added) *added=result==ERROR_SUCCESS;
    if ((add && result==ERROR_MEMBER_IN_ALIAS) || (!add && result==ERROR_MEMBER_NOT_IN_ALIAS)) return ERROR_SUCCESS;
    return result;
}

DWORD PrepareRelay(PSID serviceSid)
{
    // With over-the-shoulder UAC credentials the desktop user can differ from
    // the installer. Never accept an arbitrary reader SID on the command line.
    DWORD pid=0;
    GetWindowThreadProcessId(GetShellWindow(),&pid);
    if (!pid) return ERROR_NO_SUCH_LOGON_SESSION;
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!process) return GetLastError();
    HANDLE token=nullptr;
    const DWORD opened=OpenProcessToken(process,TOKEN_QUERY,&token) ? ERROR_SUCCESS : GetLastError();
    CloseHandle(process);
    if (opened) return opened;
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE];
    DWORD size=0;
    const DWORD queried=GetTokenInformation(token,TokenUser,user,sizeof(user),&size) ? ERROR_SUCCESS : GetLastError();
    CloseHandle(token);
    if (queried) return queried;
    LPWSTR reader=nullptr,writer=nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user)->User.Sid,&reader)) return GetLastError();
    Local freeReader(reader,LocalFree);
    if (!ConvertSidToStringSidW(serviceSid,&writer)) return GetLastError();
    Local freeWriter(writer,LocalFree);
    // Only admins and SYSTEM can change the persistent key's ACL. The helper
    // can create a volatile child and write its snapshot, the user can read.
    const auto acl=std::wstring(L"D:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;")+reader+
        L")(A;CI;0x2001f;;;"+writer+L")";
    PSECURITY_DESCRIPTOR sd=nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&sd,nullptr)) return GetLastError();
    Local freeDescriptor(sd,LocalFree);
    SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
    HKEY key=nullptr;
    DWORD result=RegCreateKeyExW(HKEY_LOCAL_MACHINE,ParametersKey,0,nullptr,0,KEY_ALL_ACCESS,&sa,&key,nullptr);
    if (result) return result;
    // Remove the former volatile buffer before renewing its inherited access.
    result=RegDeleteKeyW(key,L"Live");
    if (!result || result==ERROR_FILE_NOT_FOUND)
    {
        PACL dacl=nullptr;
        BOOL present=FALSE,defaulted=FALSE;
        if (!GetSecurityDescriptorDacl(sd,&present,&dacl,&defaulted) || !present || !dacl)
            result=ERROR_INVALID_ACL;
        else result=SetSecurityInfo(key,SE_REGISTRY_KEY,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,
            nullptr,nullptr,dacl,nullptr);
    }
    RegCloseKey(key);
    return result;
}

DWORD Install(SC_HANDLE service,PSID sid,const std::wstring& path,bool repair,bool& added,bool& extracted)
{
    DWORD result=PrepareRelay(sid);
    if (result) return result;
    SERVICE_SID_INFO identity{SERVICE_SID_TYPE_UNRESTRICTED};
    if (!ChangeServiceConfig2W(service,SERVICE_CONFIG_SERVICE_SID_INFO,&identity)) return GetLastError();
    wchar_t privileges[]=SE_CHANGE_NOTIFY_NAME L"\0";
    SERVICE_REQUIRED_PRIVILEGES_INFOW required{privileges};
    if (!ChangeServiceConfig2W(service,SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO,&required)) return GetLastError();
    if (repair && !ChangeServiceConfigW(service,SERVICE_NO_CHANGE,SERVICE_AUTO_START,SERVICE_NO_CHANGE,
        nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr)) return GetLastError();
    result=ReaderGroup(sid,true,&added);
    if (result) return result;
    result=Payload{}.Extract(path,repair);
    if (result) return result;
    extracted=true;
    if (!StartServiceW(service,0,nullptr)) return GetLastError();
    return State(service,SERVICE_RUNNING);
}
}

bool HasHelperPayload() { return Payload{}.Valid(); }
bool SetupDecided()
{
    DWORD value=0,size=sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER,PreferencesKey,L"SetupShown",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS && value==1;
}
void RememberDecision()
{
    const DWORD value=1;
    RegSetKeyValueW(HKEY_CURRENT_USER,PreferencesKey,L"SetupShown",REG_DWORD,&value,sizeof(value));
}

DWORD ConfigureHelper(bool remove)
{
    // UAC is requested only by the UI. This entry point never elevates itself.
    if (!IsUserAnAdmin()) return ERROR_ELEVATION_REQUIRED;
    PWSTR folder=nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&folder))) return ERROR_PATH_NOT_FOUND;
    const auto path=std::wstring(folder)+L"\\RexToolkitSecurityMonitor.exe";
    CoTaskMemFree(folder);
    const auto command=L"\""+path+L"\"";
    Service manager(OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_CREATE_SERVICE),CloseServiceHandle);
    if (!manager) return GetLastError();
    Service service(OpenServiceW(manager.get(),ServiceName,SERVICE_ALL_ACCESS),CloseServiceHandle);
    const bool repair=service!=nullptr;
    if (repair)
    {
        alignas(QUERY_SERVICE_CONFIGW) BYTE config[8192];
        auto cfg=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(config);
        DWORD size=0;
        if (!QueryServiceConfigW(service.get(),cfg,sizeof(config),&size)) return GetLastError();
        if (cfg->dwServiceType!=SERVICE_WIN32_OWN_PROCESS || _wcsicmp(cfg->lpBinaryPathName,command.c_str()) ||
            _wcsicmp(cfg->lpServiceStartName,ServiceAccount)) return ERROR_SERVICE_EXISTS;
        const DWORD stopped=State(service.get(),SERVICE_STOPPED);
        if (stopped) return stopped;
    }
    else
    {
        const DWORD error=GetLastError();
        if (error!=ERROR_SERVICE_DOES_NOT_EXIST || remove) return error;
        if (GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES) return ERROR_FILE_EXISTS;
        service.reset(CreateServiceW(manager.get(),ServiceName,L"Rex's Toolkit Security Monitor",SERVICE_ALL_ACCESS,
            SERVICE_WIN32_OWN_PROCESS,SERVICE_AUTO_START,SERVICE_ERROR_NORMAL,command.c_str(),nullptr,nullptr,
            L"EventLog\0",ServiceAccount,nullptr));
        if (!service) return GetLastError();
    }
    BYTE sid[SECURITY_MAX_SID_SIZE];
    wchar_t domain[256]{};
    DWORD size=sizeof(sid),length=256;
    SID_NAME_USE type {};
    if (!LookupAccountNameW(nullptr,ServiceAccount,sid,&size,domain,&length,&type))
    {
        const DWORD error=GetLastError();
        if (!repair) DeleteService(service.get());
        return error;
    }
    if (remove)
    {
        DWORD result=ReaderGroup(sid,false);
        if (result) return result;
        if (!DeleteFileW(path.c_str()) && GetLastError()!=ERROR_FILE_NOT_FOUND) return GetLastError();
        return DeleteService(service.get()) ? ERROR_SUCCESS : GetLastError();
    }
    bool added=false,extracted=false;
    const DWORD result=Install(service.get(),sid,path,repair,added,extracted);
    if (result && !repair)
    {
        State(service.get(),SERVICE_STOPPED);
        if (added) ReaderGroup(sid,false);
        DeleteService(service.get());
        if (extracted) DeleteFileW(path.c_str());
    }
    return result;
}
}
