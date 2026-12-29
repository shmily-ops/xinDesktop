#include "apps/settings-shell/remake_daily_notice.h"
#include <iostream>

namespace {
using Notice = lume::remake::DailyUpdateNotice;
using Opening = Notice::Opening;
constexpr int Today = 20261231, Tomorrow = 20270101;
int failures = 0;
void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        ++failures;
    }
}
struct Visits {
    int persisted = 0, writes = 0;
    void Open(Notice& notice, Opening opening, int day = Today) {
        notice.Visibility(true, day, opening, [&](int date) {
            if (date <= persisted) return false;
            ++writes;
            persisted = date;
            return true;
        });
    }
    void Hide(Notice& notice) {
        notice.Visibility(false, Today, Opening::Silent, [](int) {
            Check(false, "a hidden window must not claim a day");
            return false;
        });
    }
};

void TrayAndRestart() {
    Visits visits;
    Notice first;
    visits.Hide(first);
    first.Checked(Today, true);
    Check(!first.Pending(Today) && !visits.writes, "silent startup does not consume today's opening");
    visits.Open(first, Opening::Available);
    visits.Open(first, Opening::Available);
    Check(first.Pending(Today) && first.Take(Today) && !first.Take(Today), "one popup for cached update");
    visits.Hide(first);
    visits.Open(first, Opening::Available);
    Notice restarted;
    visits.Open(restarted, Opening::Available);
    Check(!first.Take(Today) && !restarted.Take(Today), "reopen and relaunch cannot prompt again");
    visits.Open(restarted, Opening::Available, Tomorrow);
    Check(!restarted.Take(Tomorrow) && visits.writes == 1, "resizing after midnight is not a new opening");
    visits.Hide(restarted);
    visits.Open(restarted, Opening::Available, Tomorrow);
    Check(restarted.Take(Tomorrow) && visits.writes == 2, "first visible opening on a new day is eligible");
}

void CheckTiming() {
    Visits visits;
    Notice waiting;
    visits.Open(waiting, Opening::AwaitCheck);
    Check(!waiting.Take(Today), "no popup before an eligible result");
    waiting.Checked(Today, true);
    Check(waiting.Take(Today), "startup result can supply the first opening");
    waiting.Checked(Today, true);
    Check(!waiting.Take(Today), "later polls never renew the popup");

    Visits currentVisits;
    Notice current;
    currentVisits.Open(current, Opening::AwaitCheck);
    current.Checked(Today, false);
    current.Checked(Today, true);
    Check(!current.Take(Today), "current, incompatible or failed initial result consumes the opening");
    Notice newProcess;
    currentVisits.Open(newProcess, Opening::Available);
    Check(!newProcess.Take(Today), "an opening without an update is persisted across restarts");

    Visits trayVisits;
    Notice tray;
    tray.Checked(Today, false);
    trayVisits.Open(tray, Opening::AwaitCheck);
    tray.Checked(Today, true);
    Check(!tray.Take(Today), "a completed tray check cannot be replaced by a later periodic check");
}

void Interruptions() {
    for (const auto opening : {Opening::Available, Opening::AwaitCheck}) {
        Visits visits;
        Notice hidden;
        visits.Open(hidden, opening);
        visits.Hide(hidden);
        hidden.Checked(Today, true);
        visits.Open(hidden, Opening::Available);
        Check(!hidden.Take(Today), "hiding before presentation permanently disarms the day's popup");

        Visits manualVisits;
        Notice manual;
        manualVisits.Open(manual, opening);
        manual.Cancel();
        manual.Checked(Today, true);
        Check(!manual.Take(Today), "manual checks, downloads and opting out cancel pending delivery");

        Visits lateVisits;
        Notice late;
        lateVisits.Open(late, opening);
        late.Checked(Tomorrow, true);
        Check(!late.Take(Tomorrow), "a delayed message cannot become tomorrow's first opening");
    }
    Visits visits;
    Notice silent;
    visits.Open(silent, Opening::Silent);
    visits.Hide(silent);
    visits.Open(silent, Opening::Available);
    Check(!silent.Take(Today) && visits.persisted == Today, "turning notifications on later cannot open a popup");
    Notice unwritable;
    unwritable.Visibility(true, Today, Opening::Available, [](int) { return false; });
    Check(!unwritable.Take(Today), "storage failures suppress automatic prompts");
}
}

int main() {
    TrayAndRestart();
    CheckTiming();
    Interruptions();
    return failures ? 1 : 0;
}
