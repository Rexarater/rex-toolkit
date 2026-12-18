#include "ReminderService.h"

#include <chrono>
#include <filesystem>
#include <iostream>

namespace
{
bool Require(bool condition, const char* message)
{
    if (!condition) std::cerr << message << '\n';
    return condition;
}
}

int main()
{
    using namespace std::chrono;
    bool ok = true;
    ReminderService service;
    const auto now = *ReminderService::ParseLocalIso(L"2026-09-27T12:00:00");
    const auto make = [&](int delay, int alertMinutes = 0)
    {
        return service.CreateReminder(L"Test reminder", L"", now + seconds(delay), false,
            ReminderPriority::Normal, L"General", {}, alertMinutes);
    };
    struct DurationCase { const wchar_t* text; int seconds; };
    for (const DurationCase& test : {
        DurationCase { L"Test in 15 seconds", 15 },
        { L"in 15s", 15 }, { L"in fifteen secs", 15 }, { L"in a second", 1 },
        { L"in 30 sec", 30 }, { L"in 1 minute and 15 seconds", 75 },
        { L"in half a minute", 30 }, { L"in 1 hour and 30 minutes", 5400 },
        { L"in an hour", 3600 }, { L"in 2 days", 172800 }, { L"in 1 week", 604800 } })
    {
        auto due = now;
        bool allDay = true;
        const bool parsed = ReminderService::TryParseNaturalDue(test.text, now, due, allDay);
        ok &= Require(parsed && due == now + seconds(test.seconds) && !allDay, "Natural duration should preserve exact seconds and existing units.");
    }
    for (const wchar_t* text : { L"in 0 seconds", L"in 9999999999999999999999 seconds", L"in 400000000 seconds" })
    {
        auto due = now;
        bool allDay = false;
        ok &= Require(!ReminderService::TryParseNaturalDue(text, now, due, allDay), "Invalid or unbounded duration should not parse.");
    }
    const auto time = ReminderService::ParseDateAndTime(L"2026/09/27", L"12:00:15 PM", false);
    ok &= Require(time && *time == now + seconds(15), "Manual time should preserve seconds.");
    ok &= Require(!ReminderService::ParseDateAndTime(L"2026/09/27", L"12:00:60 PM", false), "Invalid seconds should be rejected.");
    ok &= Require(ReminderService::ParseDateAndTime(L"2026/09/27", L"12:00 PM", false) == now, "Minute-only times must remain supported.");

    Reminder shortReminder = make(15);
    ok &= Require(ReminderService::ParseLocalIso(shortReminder.dueAt) == now + seconds(15), "ISO storage must retain seconds.");
    ok &= Require(!ReminderScheduler::ShouldShowBanner(shortReminder, now + seconds(14)), "At-time reminder must not fire early.");
    ok &= Require(ReminderScheduler::StatusFor(shortReminder, now + seconds(15)) == ReminderStatus::DueNow, "Reminder must become due at 15 seconds.");
    ok &= Require(ReminderScheduler::ShouldShowBanner(shortReminder, now + seconds(15)), "Due banner must appear at the exact deadline.");
    ok &= Require(ReminderService::CountdownLabel(shortReminder, now) == L"in 15 seconds", "Sub-minute countdown should show seconds.");
    ok &= Require(ReminderService::CountdownLabel(shortReminder, now + milliseconds(14500)) == L"in 1 second", "Future countdown must not round to zero.");
    ok &= Require(ReminderService::CountdownLabel(shortReminder, now + seconds(15)) == L"Due now", "Exact deadline should say Due now.");
    ok &= Require(ReminderService::CountdownLabel(shortReminder, now + seconds(16)) == L"1 second overdue", "Overdue seconds should be accurate.");

    Reminder early = make(15, 5);
    ok &= Require(ReminderScheduler::StatusFor(early, now) == ReminderStatus::DueSoon, "Early reminders should retain their alert window.");
    service.DismissBanner(early, now + seconds(15));
    ok &= Require(!ReminderScheduler::ShouldShowBanner(early, now), "Hide should suppress the current early banner.");
    ok &= Require(early.completedAt.empty() && early.snoozedUntil.empty(), "Hide must not complete or snooze a reminder.");
    ok &= Require(ReminderScheduler::ShouldShowBanner(early, now + seconds(15)), "Hidden early banner should return at its due time.");

    Reminder overdue = make(-600);
    Reminder dueNow = make(0);
    ReminderList queue { 1, { overdue, dueNow, make(30, 5) } };
    ok &= Require(ReminderBannerManager::ChooseAlert(queue, now).reminderId == dueNow.id, "Newly due reminders must not be blocked by old overdue alerts.");
    service.CompleteReminder(queue.reminders[1], now);
    ok &= Require(ReminderBannerManager::ChooseAlert(queue, now).reminderId == overdue.id, "Completing a banner should reveal the next waiting alert.");
    queue.reminders.erase(queue.reminders.begin());
    ok &= Require(ReminderBannerManager::ChooseAlert(queue, now).severity == ReminderAlertSeverity::DueSoon, "Deleting an alert should reveal the next eligible reminder.");

    service.SnoozeReminder(overdue, now + minutes(5));
    ok &= Require(!ReminderScheduler::ShouldShowBanner(overdue, now + minutes(4)), "Snoozed reminders must stay hidden until the snooze expires.");
    ok &= Require(ReminderScheduler::StatusFor(overdue, now + minutes(5)) == ReminderStatus::DueNow, "Expired snoozes should alert as due now even if the original time is overdue.");
    ok &= Require(ReminderService::CountdownLabel(overdue, now + minutes(5)) == L"Due now", "Snooze countdown should use its new notification time.");
    service.CompleteReminder(overdue, now + minutes(5));
    ok &= Require(!ReminderScheduler::ShouldShowBanner(overdue, now + hours(24)), "Completed one-time reminders must stay completed.");

    Reminder recurring = make(-10);
    recurring.repeat.type = ReminderRepeatType::Daily;
    service.CompleteReminder(recurring, now);
    ok &= Require(recurring.completedAt.empty() && ReminderService::ParseLocalIso(recurring.dueAt) > now, "Complete must advance recurring reminders instead of disabling them.");
    ok &= Require(!ReminderScheduler::ShouldShowBanner(recurring, now), "Completed recurring occurrence should leave the banner queue.");

    // Only test-owned files are created in a unique temporary directory.
    const auto testDirectory = std::filesystem::temp_directory_path() / (L"rex-reminder-tests-" + shortReminder.id);
    const auto storagePath = testDirectory / L"reminders.json";
    std::wstring error;
    ReminderList saved { 1, { shortReminder, early, overdue, recurring } };
    ok &= Require(service.SaveReminders(storagePath, saved, error), "Reminder state should save successfully.");
    std::wstring warning;
    const ReminderList loaded = service.LoadReminders(storagePath, warning);
    ok &= Require(warning.empty() && loaded.reminders.size() == saved.reminders.size(), "Reminder state should reload without warnings.");
    if (loaded.reminders.size() == saved.reminders.size())
    {
        ok &= Require(loaded.reminders[0].dueAt == shortReminder.dueAt, "Seconds must survive a storage round trip.");
        ok &= Require(loaded.reminders[1].dismissedBannerUntil == early.dismissedBannerUntil, "Hide state must survive restart.");
        ok &= Require(!loaded.reminders[2].completedAt.empty(), "Completion must survive restart.");
        ok &= Require(loaded.reminders[3].dueAt == recurring.dueAt, "Next recurring occurrence must survive restart.");
    }
    std::error_code cleanupError;
    std::filesystem::remove(storagePath, cleanupError);
    std::filesystem::remove(testDirectory, cleanupError);
    return ok ? 0 : 1;
}
