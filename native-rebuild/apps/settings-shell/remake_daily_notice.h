#pragma once

namespace lume::remake {
// The settings popup belongs to the first visible session of a local calendar
// day. Neither sidebar visibility nor the island's delivery ledger depends on it.
class DailyUpdateNotice final {
public:
    enum class Opening { Silent, Available, AwaitCheck };

    template<class ClaimDay>
    void Visibility(bool visible, int day, Opening opening, ClaimDay claimDay) {
        if (visible == visible_) return;
        visible_ = visible;
        Cancel();
        if (!visible || day <= openedDay_) return;
        // Record the visit even when notifications are disabled or no update
        // exists. Failing to persist it must not cause repeat prompts on restart.
        openedDay_ = day;
        if (!claimDay(day)) return;
        if (opening == Opening::AwaitCheck && checkedDay_ == day) return;
        state_ = opening;
    }

    void Checked(int day, bool available) {
        checkedDay_ = day;
        if (state_ == Opening::AwaitCheck)
            state_ = available && day == openedDay_ ? Opening::Available : Opening::Silent;
        else if (!available)
            Cancel();
    }
    void Cancel() { state_ = Opening::Silent; }
    bool AwaitingCheck() const { return state_ == Opening::AwaitCheck; }
    bool Pending(int day) const { return state_ == Opening::Available && day == openedDay_; }
    bool Take(int day) {
        if (!Pending(day)) return false;
        Cancel();
        return true;
    }

private:
    bool visible_ = false;
    int openedDay_ = 0, checkedDay_ = 0;
    Opening state_ = Opening::Silent;
};
}
