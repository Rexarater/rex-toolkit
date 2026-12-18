#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windns.h>
#include <netlistmgr.h>
#include <shellapi.h>
#include <wrl/client.h>
#include "Security.h"
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <fstream>

namespace rex::security
{
namespace
{
// Optional local IEEE MA-L registry. Never send a MAC to a lookup service.
void Manufacturers(std::map<Text, Device>& devices)
{
    wchar_t exe[32768] {};
    if (!GetModuleFileNameW(nullptr,exe,32768)) return;
    const auto path = std::filesystem::path(exe).parent_path()/L"tools"/L"oui.csv";
    std::error_code ec;
    if (GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED ||
        std::filesystem::file_size(path,ec)>16*1024*1024 || ec) return;
    std::map<Text,std::vector<Device*>> wanted;
    for (auto& [key,d] : devices)
    {
        const auto& mac=d.mac;
        if (mac.size()!=17 || (std::strtoul(mac.substr(0,2).c_str(),nullptr,16)&2)) continue;
        wanted[mac.substr(0,2)+mac.substr(3,2)+mac.substr(6,2)].push_back(&d);
    }
    std::ifstream input(path);
    Text line;
    while (!wanted.empty() && std::getline(input,line))
    {
        if (line.size()<13 || line.compare(0,5,"MA-L,") || line[11]!=',') continue;
        auto it = wanted.find(line.substr(5,6));
        if (it == wanted.end()) continue;
        size_t start = line[12]=='"' ? 13 : 12;
        const auto end = line.find(start==13?'"':',',start);
        const auto company = Utf8(Wide(line.substr(start,std::min<size_t>(end-start,180))));
        for (auto d : it->second) d->manufacturer=company;
        wanted.erase(it);
    }
}
Text Address(int family, const void* address)
{
    wchar_t value[INET6_ADDRSTRLEN] {};
    return InetNtopW(family,const_cast<void*>(address),value,INET6_ADDRSTRLEN) ? Utf8(value) : "?";
}
Text CachedName(const sockaddr_in& address)
{
    const auto* bytes = reinterpret_cast<const unsigned char*>(&address.sin_addr);
    std::wstring ptr;
    for (int n = 3; n >= 0; --n) ptr += std::to_wstring(bytes[n]) + L".";
    ptr += L"in-addr.arpa";
    PDNS_RECORDW records = nullptr;
    Text name;
    if (DnsQuery_W(ptr.c_str(), DNS_TYPE_PTR, DNS_QUERY_NO_WIRE_QUERY | DNS_QUERY_NO_HOSTS_FILE,
        nullptr, &records, nullptr) == ERROR_SUCCESS)
    {
        for (auto r = records; r; r = r->pNext)
            if (r->wType == DNS_TYPE_PTR && r->Data.PTR.pNameHost) { name = Utf8(r->Data.PTR.pNameHost); break; }
        DnsRecordListFree(records,DnsFreeRecordList);
    }
    return name;
}
Text ProcessName(DWORD pid)
{
    if (pid == 4) return "System";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h)
    {
        wchar_t path[4096] {};
        DWORD size = 4096;
        const BOOL ok = QueryFullProcessImageNameW(h,0,path,&size);
        CloseHandle(h);
        if (ok) return Utf8(path);
    }
    return "PID " + std::to_string(pid);
}
Text State(DWORD value)
{
    static const char* labels[] = {"Unknown","Closed","Listening","SYN sent","SYN received","Established",
        "FIN wait 1","FIN wait 2","Close wait","Closing","Last ACK","Time wait","Removed"};
    return value < std::size(labels) ? labels[value] : "Unknown";
}
template<class T, class Query, class Handler>
DWORD Table(Query query, Handler fn)
{
    DWORD size = 0;
    auto status = query(nullptr, &size);
    for (int i=0; i<3 && status == ERROR_INSUFFICIENT_BUFFER; ++i)
    {
        if (size > 16*1024*1024) return ERROR_MORE_DATA;
        std::vector<BYTE> buffer(size);
        status = query(buffer.data(), &size);
        if (!status)
        {
            const auto* table = reinterpret_cast<const T*>(buffer.data());
            for (DWORD n=0;n<table->dwNumEntries;++n) fn(table->table[n]);
        }
    }
    return status;
}
}
bool PrivateDiscoveryAddress(ULONG value,unsigned prefix)
{
    if (prefix>30) return false;
    return (value>>24==10 && prefix>=8) || (value>>20==0xac1 && prefix>=12) ||
        (value>>16==0xc0a8 && prefix>=16);
}
namespace
{
struct Adapter
{
    Text name,network;
    std::set<Text> gateways;
    ULONG local=0,mask=0;
    bool eligible=false;
};
Text GuidName(const GUID& guid)
{
    wchar_t value[40]{};
    StringFromGUID2(guid,value,40);
    return Utf8(value);
}
std::map<ULONG,Adapter> Adapters()
{
    using Microsoft::WRL::ComPtr;
    std::map<ULONG,Adapter> result;
    std::map<Text,std::pair<Text,bool>> profiles;
    ComPtr<INetworkListManager> manager;
    ComPtr<IEnumNetworkConnections> connections;
    if (SUCCEEDED(CoCreateInstance(__uuidof(NetworkListManager),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&manager))) &&
        SUCCEEDED(manager->GetNetworkConnections(&connections)))
    {
        ComPtr<INetworkConnection> link;
        ULONG fetched=0;
        while (connections->Next(1,link.ReleaseAndGetAddressOf(),&fetched)==S_OK)
        {
            GUID id{},network{};
            ComPtr<INetwork> profile;
            NLM_NETWORK_CATEGORY category{};
            if (SUCCEEDED(link->GetAdapterId(&id)) && SUCCEEDED(link->GetNetwork(&profile)) &&
                SUCCEEDED(profile->GetNetworkId(&network)) && SUCCEEDED(profile->GetCategory(&category)))
                profiles[GuidName(id)]={GuidName(network),category==NLM_NETWORK_CATEGORY_PRIVATE};
        }
    }
    ULONG size=16384;
    std::vector<BYTE> data;
    for (int i=0;i<3 && size<=1024*1024;++i)
    {
        data.resize(size);
        auto head=reinterpret_cast<PIP_ADAPTER_ADDRESSES>(data.data());
        auto status=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER |
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,nullptr,head,&size);
        if (status==ERROR_BUFFER_OVERFLOW) continue;
        if (status) return {};
        for (auto a=head;a;a=a->Next)
        {
            GUID guid{};
            if (ConvertInterfaceLuidToGuid(&a->Luid,&guid)!=NO_ERROR) continue;
            const auto key=GuidName(guid);
            const auto& profile=profiles[key];
            Adapter info;
            info.name=a->FriendlyName?Utf8(a->FriendlyName):key;
            info.network=(profile.first.empty()?"Interface only ":profile.first+" / ")+key;
            for (auto g=a->FirstGatewayAddress;g;g=g->Next)
            {
                auto s=reinterpret_cast<SOCKADDR_INET*>(g->Address.lpSockaddr);
                if (s && s->si_family==AF_INET) info.gateways.insert(Address(AF_INET,&s->Ipv4.sin_addr));
                if (s && s->si_family==AF_INET6) info.gateways.insert(Address(AF_INET6,&s->Ipv6.sin6_addr));
            }
            MIB_IF_ROW2 iface{};
            iface.InterfaceLuid=a->Luid;
            if (profile.second && a->OperStatus==IfOperStatusUp && !(a->Flags&IP_ADAPTER_NO_MULTICAST) &&
                (a->IfType==IF_TYPE_ETHERNET_CSMACD || a->IfType==IF_TYPE_IEEE80211) &&
                GetIfEntry2(&iface)==NO_ERROR && iface.InterfaceAndOperStatusFlags.HardwareInterface)
                for (auto u=a->FirstUnicastAddress;u;u=u->Next)
                {
                    const auto addr=reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
                    if (!addr || addr->sin_family!=AF_INET || u->OnLinkPrefixLength<8 || u->OnLinkPrefixLength>30) continue;
                    const auto value=ntohl(addr->sin_addr.s_addr);
                    if (!PrivateDiscoveryAddress(value,u->OnLinkPrefixLength)) continue;
                    info.local=addr->sin_addr.s_addr;
                    info.mask=htonl(0xffffffffUL<<(32-u->OnLinkPrefixLength));
                    info.eligible=true;
                    break;
                }
            if (a->IfIndex) result[a->IfIndex]=info;
            if (a->Ipv6IfIndex) result[a->Ipv6IfIndex]=info;
        }
        break;
    }
    return result;
}
}

// One LAN multicast request per eligible interface. Never fetch a response URL,
// enumerate addresses, query ports on a host, or treat a response as trusted.
Text DiscoverLocal(std::set<Text>& responses,const std::atomic_bool& cancel,const std::atomic_bool& stop)
{
    if (cancel || stop) return "Discovery cancelled.";
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2,2),&wsa)) return "Windows networking unavailable.";
    struct Cleanup { ~Cleanup(){WSACleanup();} } cleanup;
    std::set<ULONG> visited;
    const auto deadline=GetTickCount64()+3900;
    int sent=0;
    for (const auto& [index,a] : Adapters())
    {
        if (cancel || stop || sent>=2 || GetTickCount64()>=deadline) break;
        if (!a.eligible || !visited.insert(a.local).second) continue;
        SOCKET sock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if (sock==INVALID_SOCKET) continue;
        struct Close { SOCKET s; ~Close(){closesocket(s);} } closer{sock};
        sockaddr_in local{},target{};
        local.sin_family=target.sin_family=AF_INET;
        local.sin_addr.s_addr=a.local;
        target.sin_addr.s_addr=htonl(0xeffffffa);
        target.sin_port=htons(1900);
        DWORD ttl=1;
        u_long nonblocking=1;
        if (bind(sock,reinterpret_cast<sockaddr*>(&local),sizeof(local)) ||
            setsockopt(sock,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&a.local),sizeof(a.local)) ||
            setsockopt(sock,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof(ttl)) ||
            ioctlsocket(sock,FIONBIO,&nonblocking)) continue;
        constexpr char query[]="M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: upnp:rootdevice\r\n\r\n";
        if (sendto(sock,query,sizeof(query)-1,0,reinterpret_cast<sockaddr*>(&target),sizeof(target))<0) continue;
        ++sent;
        const auto until=std::min(deadline,GetTickCount64()+1600);
        for (unsigned packets=0;packets<128 && !cancel && !stop && GetTickCount64()<until;)
        {
            fd_set reads;
            FD_ZERO(&reads); FD_SET(sock,&reads);
            timeval wait{0,75000};
            const auto ready=select(0,&reads,nullptr,nullptr,&wait);
            if (!ready) continue;
            if (ready<0) break;
            ++packets;
            char buffer[2048];
            sockaddr_in sender{};
            int len=sizeof(sender);
            const auto bytes=recvfrom(sock,buffer,sizeof(buffer),0,reinterpret_cast<sockaddr*>(&sender),&len);
            if (bytes<12 || memcmp(buffer,"HTTP/1.1 200",12) || ((sender.sin_addr.s_addr^a.local)&a.mask) ||
                sender.sin_addr.s_addr==a.local) continue;
            responses.insert(a.network+"/"+Address(AF_INET,&sender.sin_addr));
        }
    }
    if (cancel || stop) { responses.clear(); return "Discovery cancelled."; }
    return sent?std::to_string(responses.size())+" local addresses replied. Only cache matches appear below.":
        "No eligible private IPv4 interface or multicast unavailable. Showing cached devices.";
}

void InspectNetwork(Model& model, CoverageMap& coverage,const std::set<Text>& responses)
{
    PMIB_IPNET_TABLE2 table = nullptr;
    DWORD result = GetIpNetTable2(AF_UNSPEC, &table);
    coverage["neighbors"] = {"neighbors","Network neighbors",result ? ErrorText(result) : "Passive discovery",
        "Windows IPv4 and IPv6 neighbor cache, across adapters. VPNs, sleeping devices, private MACs and network isolation affect visibility. This is not a router inventory.",
        result ? Info : Normal};
    if (result || !table) return;
    std::unique_ptr<MIB_IPNET_TABLE2, decltype(&FreeMibTable)> guard(table, FreeMibTable);
    std::map<Text, Device> list;
    auto adapters=Adapters();
    for (ULONG n=0; n<table->NumEntries && list.size()<512; ++n)
    {
        const auto& row = table->Table[n];
        if (!row.PhysicalAddressLength || row.PhysicalAddressLength > sizeof(row.PhysicalAddress) ||
            (row.PhysicalAddress[0] & 1) || row.State == NlnsIncomplete || row.State == NlnsUnreachable ||
            std::all_of(row.PhysicalAddress,row.PhysicalAddress+row.PhysicalAddressLength,[](BYTE b){return b==0;})) continue;
        std::ostringstream os;
        os << std::hex << std::uppercase << std::setfill('0');
        for (ULONG j=0;j<row.PhysicalAddressLength;++j) os << (j ? "-" : "") << std::setw(2) << unsigned(row.PhysicalAddress[j]);
        const auto& adapter=adapters[row.InterfaceIndex];
        auto network=adapter.network.empty()?"Interface only "+std::to_string(row.InterfaceLuid.Value):adapter.network;
        auto& d = list[network+"/"+os.str()];
        d.network=network;
        d.adapter=adapter.name;
        d.mac = os.str();
        const bool ipv4 = row.Address.si_family == AF_INET;
        const Text ip = ipv4 ? Address(AF_INET,&row.Address.Ipv4.sin_addr) : Address(AF_INET6,&row.Address.Ipv6.sin6_addr);
        if (ip.empty()) continue;
        d.gateway|=adapter.gateways.count(ip)!=0;
        if (d.address.size()<512) d.address += (d.address.empty() ? "" : ", ") + ip;
        if (responses.count(network+"/"+ip)) d.method="Windows neighbor cache and local SSDP response";
        else if (d.method.empty()) d.method="Windows neighbor cache";
        if (ipv4 && d.name.empty()) d.name = CachedName(row.Address.Ipv4);
        if (row.State == NlnsReachable) { d.state="Reachable according to Windows"; d.reachable=Now(); }
        else if (d.state.empty()) d.state = row.State == NlnsStale ? "Stale neighbor entry" : "Cached neighbor";
    }
    if (list.size()>=512)
    {
        coverage["neighbors"].level=Info;
        coverage["neighbors"].summary="Partial results (device limit)";
        return;
    }
    Manufacturers(list);
    model.ObserveDevices(list,Now());
}

unsigned PeerFacet(const Text& ip)
{
    IN_ADDR v4{};
    IN6_ADDR v6{};
    if (InetPtonA(AF_INET,ip.c_str(),&v4)==1)
    {
        const ULONG v=ntohl(v4.s_addr);
        if (!v || v>>28>=14) return 0;
        return v>>24==10 || v>>24==127 || v>>20==0xac1 || v>>16==0xc0a8 || v>>16==0xa9fe ? LocalPeer:ExternalPeer;
    }
    if (InetPtonA(AF_INET6,ip.c_str(),&v6)==1)
    {
        if (IN6_IS_ADDR_V4MAPPED(&v6)) return PeerFacet(Address(AF_INET,v6.u.Byte+12));
        if (IN6_IS_ADDR_UNSPECIFIED(&v6) || IN6_IS_ADDR_MULTICAST(&v6)) return 0;
        return IN6_IS_ADDR_LINKLOCAL(&v6) || IN6_IS_ADDR_LOOPBACK(&v6) || (v6.u.Byte[0]&0xfe)==0xfc?LocalPeer:ExternalPeer;
    }
    return 0;
}
void CountEndpoint(Row& app,DWORD state,const Text& peer)
{
    if (!state) ++app.udp;
    if (state==MIB_TCP_STATE_ESTAB)
    {
        ++app.active;
        app.facets|=ActiveTcp|PeerFacet(peer);
    }
    if (state==MIB_TCP_STATE_LISTEN) { ++app.listeners; app.facets|=Listening; }
}
void InspectConnections(Snapshot& out, CoverageMap& coverage, std::set<Text>& listeners)
{
    const bool compare = coverage.count("connections") && coverage.at("connections").level == Normal;
    std::set<Text> current;
    std::map<DWORD,Text> names;
    std::map<Text,Row> apps;
    std::set<Text> freshApps;
    const auto now = Now();
    auto add = [&](DWORD pid, Text protocol, Text local, Text remote, DWORD state) {
        if (!names.count(pid)) names[pid] = ProcessName(pid);
        const auto& name = names[pid];
        auto& group = apps[name];
        if (group.key.empty())
        {
            group.key=name;
            group.title=Utf8(std::filesystem::path(Wide(name)).filename().wstring());
        }
        group.when = now;
        const auto ip=!remote.empty() && remote[0]=='['?remote.substr(1,remote.find_first_of("%]")-1):remote.substr(0,remote.rfind(':'));
        CountEndpoint(group,state,ip);
        bool fresh = false;
        if (state == MIB_TCP_STATE_LISTEN)
        {
            auto key = name + "/" + local;
            current.insert(key);
            fresh = compare && !listeners.count(key);
            if (fresh) freshApps.insert(name);
        }
        if (group.detail.size() > 30000) return;
        group.detail += (fresh ? "New listener   " : "") + protocol + "   PID " + std::to_string(pid) +
            "   " + (state ? State(state) : "Bound endpoint") + "\n" + local +
            (remote.empty() ? "" : "   to   " + remote) + "\n\n";
    };
    auto endpoint = [](int family, const void* addr, DWORD port, DWORD scope = 0) {
        auto ip = Address(family,addr);
        if (family == AF_INET6) ip = "[" + ip + (scope ? "%" + std::to_string(scope) : "") + "]";
        return ip + ":" + std::to_string(ntohs(static_cast<u_short>(port)));
    };
    auto tcp = [](ULONG family) { return [family](void* p, DWORD* n){
        return GetExtendedTcpTable(p,n,TRUE,family,TCP_TABLE_OWNER_PID_ALL,0); }; };
    auto udp = [](ULONG family) { return [family](void* p, DWORD* n){
        return GetExtendedUdpTable(p,n,TRUE,family,UDP_TABLE_OWNER_PID,0); }; };
    auto a = Table<MIB_TCPTABLE_OWNER_PID>(tcp(AF_INET),[&](const auto& r){
        add(r.dwOwningPid,"TCP",endpoint(AF_INET,&r.dwLocalAddr,r.dwLocalPort),
            r.dwState == MIB_TCP_STATE_LISTEN ? "" : endpoint(AF_INET,&r.dwRemoteAddr,r.dwRemotePort),r.dwState); });
    auto b = Table<MIB_TCP6TABLE_OWNER_PID>(tcp(AF_INET6),[&](const auto& r){
        add(r.dwOwningPid,"TCP6",endpoint(AF_INET6,r.ucLocalAddr,r.dwLocalPort,r.dwLocalScopeId),
            r.dwState == MIB_TCP_STATE_LISTEN ? "" : endpoint(AF_INET6,r.ucRemoteAddr,r.dwRemotePort,r.dwRemoteScopeId),r.dwState); });
    auto c = Table<MIB_UDPTABLE_OWNER_PID>(udp(AF_INET),[&](const auto& r){
        add(r.dwOwningPid,"UDP",endpoint(AF_INET,&r.dwLocalAddr,r.dwLocalPort),"",0); });
    auto d = Table<MIB_UDP6TABLE_OWNER_PID>(udp(AF_INET6),[&](const auto& r){
        add(r.dwOwningPid,"UDP6",endpoint(AF_INET6,r.ucLocalAddr,r.dwLocalPort,r.dwLocalScopeId),"",0); });
    if (!a && !b) listeners = std::move(current);
    bool partial = a || b || c || d;
    coverage["connections"] = {"connections","Connection tables",partial ? "Partial or unavailable" : "Snapshot available",
        "Local tables cannot reliably prove who initiated a connection. UDP endpoints do not identify remote peers.",partial ? Info : Normal};
    auto& rows = out.rows[Connections];
    if (a && b && c && d) return;
    rows.clear();
    out.applicationIcons.clear();
    out.connectionsChecked=now;
    for (auto& [name,group] : apps)
    {
        group.summary=std::to_string(group.active)+" established TCP   /   "+std::to_string(group.listeners)+
            " listening   /   "+std::to_string(group.udp)+" UDP endpoints"+(freshApps.count(name)?"   /   New listener":"");
        if (group.detail.size() > 30000) group.detail += "Additional endpoints omitted.";
        group.detail="Snapshot   "+Stamp(now)+
            "\nTCP direction and UDP peers unknown. Listening does not imply external access.\n\n"+group.detail;
        rows.push_back(std::move(group));
    }
    std::stable_sort(rows.begin(),rows.end(),[](const Row& a, const Row& b){ return a.active > b.active; });
    // Only on explicit connection snapshots. Avoid removable/network paths
    // and bound file inspection even for very large connection tables.
    int budget=8;
    for (auto& app : rows)
    {
        auto path=Wide(app.key);
        Text signature="Signature not checked";
        if (path.size()>3 && path[1]==L':' && path[2]==L'\\' &&
            GetDriveTypeW(path.substr(0,3).c_str())==DRIVE_FIXED)
        {
            if (budget>0) { --budget; signature=CheckSignature(app.key); }
            HICON icon=nullptr;
            if (out.applicationIcons.size()<32 && ExtractIconExW(path.c_str(),0,nullptr,&icon,1)==1 && icon)
                out.applicationIcons.emplace(app.key,std::shared_ptr<HICON__>(icon,DestroyIcon));
        }
        app.detail=app.key+"\n"+signature+"\n"+app.detail;
    }
}
}
