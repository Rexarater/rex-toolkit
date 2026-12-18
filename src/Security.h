#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace rex::security
{
using Time = std::int64_t;
using Text = std::string; // UTF-8, including on disk
Text Utf8(const std::wstring& text);
std::wstring Wide(const Text& text);
Text Stamp(Time time);
Time Now();
enum Section { Access, Protection, Startup, Tampering, Devices, Reports, Connections, Coverage, Preferences, Overview, PendingReview };
enum Level { Normal, Info, Review, Urgent };
enum Notice { Failures, Remote, Changes, Safeguards, Neighbors, Returns, NoticeCount };
constexpr UINT Updated = WM_APP + 162;
struct Row
{
    Text key, title, summary, detail;
    Level level = Info;
    Time when = 0;
    bool recognized = false;
    // Populated from the parent Event for the access timeline. The stored row format stays compatible.
    Text activity;
    int count = 1;
    bool reviewed = false;
    Time first = 0;
    Text explanation, correlation;
    Text comparison; // Display-only field changes. Never part of the review key.
    unsigned facets = 0;
    int active = 0, listeners = 0, udp = 0;
};
struct Event
{
    Section section = Access;
    Row row;
    Text kind;
    int count = 1;
    Time first = 0;
    bool read = false;
    Text failureGroup;
};
struct Observation
{
    Text key, kind, title, detail, account;
    Time when = 0;
    Level level = Info;
    bool historical = false;
    Text accountSid, startupKey;
};
struct Entry
{
    Text name, path, config, stamp, signature;
    std::map<Text,Text> fields;
    Text instanceOf; // Only set after checking the live instance and its template.
    // Transient evidence. Never serialize command lines or trust a saved verification flag.
    bool bitsHost=false, rescheduled=false;
    Time servicing=0;
    std::set<Time> servicingUpdates;
    Text verifiedVersion;
    std::map<Text,Text> previousCommands;
    Time observed=0, modified=0;
};
struct Device
{
    Text address, mac, state, alias, name, manufacturer;
    Time first = 0, last = 0;
    bool known = false;
    Text network, adapter, previous, method;
    bool gateway=false;
    Time reachable=0;
};
enum ConnectionFacet : unsigned { ActiveTcp=1, Listening=2, LocalPeer=4, ExternalPeer=8 };
struct AwayReport
{
    Time start=0, end=0;
    int incidents=0, pending=0, recovered=0;
    bool limited=false, uncertain=false;
    Text duration, coverage, summary, breakdown;
    std::vector<std::pair<Section,Row>> timeline;
};
Text Duration(Time seconds);
bool HealthEvent(const Row& row);
Text CompareFields(const Row& row);
Text Describe(const Entry& e);
enum class Discovery { Automatic, Periodic, Manual };
struct Policy
{
    int threshold = 3, minutes = 5, days = 30;
    unsigned enabled = (1u << NoticeCount) - 1;
    Discovery discovery = Discovery::Automatic;
    bool gaming = false;
    Time retainedThrough = 0;
    bool Notify(Notice n) const { return (enabled & (1u << n)) != 0; }
    void RestoreDefaults(Time now);
    bool Expired(Time stamp,Time now) const;
    bool Discover(bool due,bool returning,bool requested) const;
    Time NextDiscovery(Time now) const;
};
struct Alert { Text title, body; Level level = Info; };
struct AlertDelivery
{
    size_t deferred = 0;
    Alert first;
    void Prepare(std::vector<Alert>& notices,bool suppress);
};
bool FullscreenActive();
struct ReviewEntry
{
    Section source;
    Row row;
    std::vector<Row> related;
};
Text ReviewReason(Section source,const Row& row);
Text IncidentKey(Section source,const Row& row);
Text ServiceBase(const Text& name);
Text PathVersion(const Text& path);
Text DetailValue(const Text& detail,const Text& field);
bool ExpectedBitsTransition(const Entry& before,const Entry& after);
bool MatchesTemplate(const Text& id,const Entry& service,const Entry& definition,const Text& type,const Text& mode);
struct Snapshot
{
    std::map<Section, std::vector<Row>> rows;
    std::vector<ReviewEntry> reviewEntries, activityEntries;
    std::map<Text,Text> taskDetails;
    std::map<Section, int> attention;
    std::set<Section> urgent;
    int failedAttempts = 0, failureIncidents = 0;
    Policy policy;
    Time checked = 0;
    bool limited = false, busy = true;
    bool helperInstalled = false, helperRunning = false, helperNeedsUpdate = false;
    std::uint64_t policyRevision = 0, exportRevision = 0;
    bool exportSucceeded = false;
    Time networkChecked = 0;
    std::shared_ptr<const std::vector<Row>> inventory;
    std::map<Text,AwayReport> reports;
    bool discovering=false;
    Text discoveryResult;
    Time connectionsChecked=0;
    std::map<Text,std::shared_ptr<HICON__>> applicationIcons;
};
struct Model
{
    Policy policy;
    std::vector<Event> history;
    std::map<Text, Time> seen;
    std::map<Text, std::map<Text, Entry>> baseline;
    std::map<Text, Text> recognized, protections;
    std::map<Text, Device> devices;
    mutable std::shared_ptr<const std::vector<Row>> inventory;
    void BuildViews(Snapshot& out) const;
    void TrackSources(const std::map<Text,Row>& coverage,Time now);
    std::map<Text,std::pair<Text,Time>> sourceState;
    bool seeded = false, running = false;
    Time checkpoint = 0, away = 0, pendingReturn = 0, lastReturn = 0;
    Text awayReason;
    bool blind = false, locked = false;
    std::map<int, Time> lastAlerts;
    std::vector<Alert> alerts;
    Text owner,ownerSid;
    std::map<Text,bool> localAliases;
    void IdentifyOwner();
    bool LocalAlias(const Text& detail);
    void ReassessAccess();
    void ClassifyServices(const std::map<Text,Entry>& entries,size_t first);
    void CorrelateTasks();
    bool initial = false;
    struct RecentFailure { Time when; Text account,key; bool hello; Time millis; Text codes; };
    std::vector<RecentFailure> recentFailures;
    bool MatchFailure(const Observation& event);
    void IngestBatch(std::vector<Observation>& batch,Time recoveryBefore);
    void Signal(Notice type, const Text& message, Level level, Time time);
    void Ingest(const Observation& event);
    void ImportEarlier(const std::vector<Observation>& events, Time before);
    void EndAway(Time now);
    void Record(Section section, Row row, const Text& kind);
    void Compare(const Text& mechanism, std::map<Text, Entry> entries, Time now);
    void ObserveDevices(const std::map<Text, Device>& observed, Time now);
    void CheckProtection(const std::vector<Row>& rows, Time now);
    void Recognize(const Text& key,const Text& detail={},Time when=0);
    void ReassessInstances(const std::map<Text, Entry>& services);
    void Trim(Time now);
    void Populate(Snapshot& out) const;
    bool Save(const std::filesystem::path& file) const;
    bool Load(const std::filesystem::path& file);
    bool Export(const std::filesystem::path& file) const;
    void ClearHistory();
    void MarkReviewed(const Text& key, const Text& detail, Time when);
};
enum class Action { Refresh, CheckLogins, EnhancedStart, Connections, Session, ReviewAll, ReviewOne, ReviewGroup, Recognize, Rename, PolicyChange, ClearHistory, Updates, Discover, Export, FindDevices, CancelDiscovery };
struct Command { Action action; Text key, value; Time time = 0; Policy policy; std::uint64_t revision = 0; std::vector<Row> records; };

class Monitor
{
public:
    ~Monitor();
    void Start(HWND window, bool sessionNotifications = true);
    void Stop();
    void Send(Command command);
    std::shared_ptr<const Snapshot> Read(std::vector<Alert>& alerts);
private:
    void Run();
    HWND window_ = nullptr;
    bool sessionNotifications_ = false;
    HANDLE signal_ = nullptr;
    std::atomic_bool stopping_ {false};
    std::atomic_bool cancelDiscovery_ {false};
    std::thread worker_;
    std::mutex mutex_;
    std::vector<Command> commands_;
    std::shared_ptr<const Snapshot> snapshot_;
    std::vector<Alert> alerts_;
};

Observation Decode(const std::wstring& xml, bool historical);
Text ErrorText(DWORD error);
using CoverageMap = std::map<Text, Row>;
void InspectWindows(Model& model, Snapshot& out, CoverageMap& coverage, const std::atomic_bool& stop, bool startupOnly = false);
void InspectUpdateCache(Snapshot& out);
void InspectNetwork(Model& model, CoverageMap& coverage,const std::set<Text>& responses={});
Text DiscoverLocal(std::set<Text>& responses,const std::atomic_bool& cancel,const std::atomic_bool& stop);
unsigned PeerFacet(const Text& ip);
bool PrivateDiscoveryAddress(ULONG hostAddress,unsigned prefix);
void CountEndpoint(Row& app,DWORD state,const Text& peer);
Text CheckSignature(const Text& path);
void InspectConnections(Snapshot& out, CoverageMap& coverage, std::set<Text>& listeners);
}
