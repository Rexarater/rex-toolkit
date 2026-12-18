#include "SecurityHelper.h"
#include "SecurityEvents.h"
#include <algorithm>
#include <string_view>
#include <nlohmann/json.hpp>

namespace rex::security
{
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Observation, key, kind, title, detail, account, when, level, historical, accountSid, startupKey)

void Relay::Append(std::vector<Observation>& batch)
{
    // History arrives newest first. Keep the newest events across both filters.
    for (auto& e : batch)
        if (std::none_of(events.begin(),events.end(),[&](const auto& old){return old.key==e.key;}))
            events.push_back(std::move(e));
    std::stable_sort(events.begin(),events.end(),[](const auto& a,const auto& b){return a.when<b.when;});
    if (events.size() > MaxRelayEvents)
    {
        const auto end = events.end()-MaxRelayEvents;
        droppedThrough = std::max(droppedThrough,(end-1)->when);
        events.erase(events.begin(),end);
    }
}

Text Relay::Encode()
{
    nlohmann::json doc{{"version",1},{"pid",pid},{"updated",updated}};
    for (const auto& [name,row] : coverage)
        doc["sources"][name] = {row.summary,row.level};
    for (;;)
    {
        doc["events"] = events;
        doc["dropped"] = droppedThrough;
        auto bytes = doc.dump();
        if (bytes.size() <= MaxRelayBytes || events.empty()) return bytes;
        const auto end = events.begin()+std::max<size_t>(1,events.size()/4);
        droppedThrough = std::max(droppedThrough,(end-1)->when);
        events.erase(events.begin(),end);
    }
}

bool Relay::DecodePacket(const Text& bytes, DWORD expectedPid, Time now)
{
    if (!expectedPid || bytes.empty() || bytes.size()>MaxRelayBytes) return false;
    try
    {
        const auto doc = nlohmann::json::parse(bytes);
        if (doc.at("version")!=1 || doc.at("pid")!=expectedPid || doc.at("events").size()>MaxRelayEvents) return false;
        Relay next;
        next.pid = expectedPid;
        next.updated = doc.at("updated").get<Time>();
        if (next.updated < now-150 || next.updated > now+30) return false;
        next.droppedThrough = doc.at("dropped").get<Time>();
        next.events = doc.at("events").get<std::vector<Observation>>();
        for (const auto& source : EventFilters)
        {
            // Older installed services still supply interactive failures but
            // lack the independent subscription for all Security 4625 types.
            if (std::string_view(source.label)==FailureFilter.label && !doc.at("sources").contains(source.label)) continue;
            const auto& status = doc.at("sources").at(source.label);
            auto level = status.at(1).get<int>();
            if (level<Normal || level>Urgent) return false;
            next.coverage[source.label] = {source.label,source.label,status.at(0).get<Text>()+" (helper)",
                Utf8(source.channel)+" via enhanced monitoring. Only events recorded by Windows are available.",
                static_cast<Level>(level)};
        }
        *this = std::move(next);
        return true;
    }
    catch (...) { return false; }
}
}
