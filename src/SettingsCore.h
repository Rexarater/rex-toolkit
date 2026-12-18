#pragma once
#include <array>
#include <string>
#include <deque>
#include <algorithm>
#include <nlohmann/json.hpp>

namespace rex::settings
{
enum class Source { Security, Reminders, Downloads, Conversion, Compression, Transfer, Updates, Test, Summary };
enum class Delivery { Queued, Deferred, Disabled, Failed };

struct Preferences
{
    bool minimized = true, ask = false, tray = false, confirm = true, favorites = true;
    bool desktop = true, sounds = true, security = true, reminders = true, downloads = true;
    bool tasks = true, updates = true, quiet = false, urgent = true, automatic = true;
    bool foreground = true;
    int shortcut = 0;
    long long checked = 0;

    bool Enabled(Source source) const
    {
        if (!desktop) return false;
        switch (source)
        {
        case Source::Security: return security;
        case Source::Reminders: return reminders;
        case Source::Downloads: case Source::Transfer: return downloads;
        case Source::Conversion: case Source::Compression: return tasks;
        case Source::Updates: return updates;
        default: return true;
        }
    }
};

struct Option { const char* key; bool Preferences::*value; };
inline constexpr Option portable[] {
    {"ask", &Preferences::ask}, {"tray", &Preferences::tray}, {"confirm", &Preferences::confirm},
    {"favoritesMenu", &Preferences::favorites}, {"desktop", &Preferences::desktop},
    {"sounds", &Preferences::sounds}, {"security", &Preferences::security},
    {"reminders", &Preferences::reminders}, {"downloads", &Preferences::downloads},
    {"tasks", &Preferences::tasks}, {"updates", &Preferences::updates},
    {"quiet", &Preferences::quiet}, {"urgent", &Preferences::urgent},
    {"automatic", &Preferences::automatic}, {"foreground", &Preferences::foreground}
};

// Explicit allowlist. Never serialize the rest of AppSettings, paths, hotkeys or startup registration.
struct Portable
{
    Preferences prefs;
    bool allTools = false, closeToTray = false;
    int columns = 3;

    std::string Encode() const
    {
        nlohmann::json j = {{"format","rex-toolkit-preferences"}, {"version",1},
            {"allTools",allTools}, {"columns",columns}, {"closeToTray",closeToTray}};
        for (auto& option : portable) j[option.key] = prefs.*option.value;
        return j.dump(2);
    }

    bool Decode(const std::string& text, int maximum)
    {
        if (text.empty() || text.size() > 16384) return false;
        size_t keys = 0;
        try
        {
            using Json = nlohmann::json;
            auto j = Json::parse(text,[&](int depth,Json::parse_event_t event,Json&) {
                if (depth > 1) throw std::invalid_argument("Nested data");
                if (event == Json::parse_event_t::key) ++keys;
                return true;
            });
            if (!j.is_object() || j.size() != std::size(portable)+5 || j.size() != keys ||
                j.at("format") != "rex-toolkit-preferences" || !j.at("version").is_number_unsigned() ||
                j.at("version") != 1 || !j.at("columns").is_number_unsigned() ||
                j.at("columns") < 1 || j.at("columns") > maximum) return false;
            Portable next = *this;
            next.columns = j.at("columns").get<int>();
            next.allTools = j.at("allTools").get<bool>();
            next.closeToTray = j.at("closeToTray").get<bool>();
            for (auto& option : portable) next.prefs.*option.value = j.at(option.key).get<bool>();
            if (next.closeToTray && next.prefs.ask) return false;
            *this = next;
            return true;
        }
        catch (const std::exception&) { return false; }
    }
};

struct Notice { Source source; long long when; Delivery status; };
struct History
{
    std::deque<Notice> recent;
    std::array<unsigned,9> pending {};
    void Add(Source source,long long when,Delivery status)
    {
        if (status == Delivery::Deferred) ++pending[static_cast<size_t>(source)];
        recent.push_front({source,when,status});
        if (recent.size() > 32) recent.pop_back();
    }
    bool Waiting() const { return std::any_of(pending.begin(),pending.end(),[](unsigned n){return n!=0;}); }
};
}
