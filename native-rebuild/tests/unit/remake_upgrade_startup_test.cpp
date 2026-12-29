#include "apps/settings-shell/upgrade_startup.h"
#include <map>
#include <stdexcept>
#include <iostream>
using namespace lume;
using namespace lume::remake;
using application_settings::StartupEntry;
using application_settings::SameStartupEntry;
using application_settings::EnabledStartupEntry;
namespace {
void Check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
struct Port final : UpgradeStartupPort {
    std::map<std::wstring, StartupEntry> run, approved;
    UpgradeStartupTask task;
    bool failWrite=false, failRetire=false, failTask=false;
    unsigned writes=0, removals=0;
    bool ReadValue(std::wstring_view name, bool approval, StartupEntry& out) override {
        out=(approval?approved:run)[std::wstring(name)];return true;
    }
    bool ReplaceValue(std::wstring_view name, bool approval, const StartupEntry& before, const StartupEntry& after) override {
        auto& value=(approval?approved:run)[std::wstring(name)];
        if (!SameStartupEntry(value,before) || failWrite || (failRetire && name==L"Lumedesktop" && !approval)) return false;
        value=after;++writes;return true;
    }
    bool ReadTask(std::wstring_view, UpgradeStartupTask& out) override { out=task;return true; }
    bool RemoveTask(std::wstring_view, const UpgradeStartupTask&) override {
        if(failTask)return false;task={};++removals;return true;
    }
};
StartupEntry Entry(const wchar_t* path) { return EnabledStartupEntry(L"\""+std::wstring(path)+L"\" --tray-only"); }
StartupEntry Approval(unsigned char first=3) {return {true,3,{first,0,6,9,12,13,0,3,0,0,0,0}};}
constexpr wchar_t exe[]=L"D:\\Lume\\LumeShell.exe";
constexpr wchar_t old[]=L"D:\\Lume\\LumeRemake.exe";
void Existing() {
    Port p;p.run[L"Lume"]=Entry(exe);p.approved[L"Lume"]=Approval();
    auto result=UpgradeStartup(p,exe,true);
    Check(result.ok&&!result.changed&&!p.writes,"original startup identity is already canonical");
    Check(SameStartupEntry(p.approved[L"Lume"],Approval()),"original TaskManager disable bytes remain unchanged");
}
void Preview() {
    Port p;p.run[L"Lumedesktop"]=Entry(old);p.approved[L"Lumedesktop"]=Approval();
    p.task={true,true,true,true,old,L"--tray-only"};
    auto result=UpgradeStartup(p,exe,true);
    Check(result.ok&&result.changed&&!p.run[L"Lumedesktop"].exists&&p.removals==1,"owned preview entry and task retire");
    Check(SameStartupEntry(p.run[L"Lume"],Entry(exe)),"replacement uses the canonical executable");
    Check(SameStartupEntry(p.approved[L"Lume"],Approval()),"preview TaskManager disable bytes transfer exactly");
    Check(UpgradeStartup(p,exe,true).ok,"repeated launch is harmless");
}
void Off() {
    Port p;p.run[L"Lumedesktop"]=Entry(old);p.task={true,true,true,true,old,L"--tray-only"};
    Check(UpgradeStartup(p,exe,false).ok&&!p.run[L"Lume"].exists&&!p.run[L"Lumedesktop"].exists,
        "saved off remains off while retired tasks stop starting the client");
    Port q;q.run[L"Lume"]=Entry(exe);q.run[L"Lumedesktop"]=Entry(old);
    q.approved[L"Lume"]=Approval();q.approved[L"Lumedesktop"]=Approval(2);
    Check(UpgradeStartup(q,exe,true).ok&&SameStartupEntry(q.approved[L"Lume"],Approval()),
        "enabled preview never re-enables an original TaskManager-disabled entry");
}
void Boundaries() {
    Port p;p.run[L"Lume"]=Entry(L"E:\\Other\\LumeShell.exe");p.run[L"Lumedesktop"]=Entry(old);
    Check(UpgradeStartup(p,exe,true).ok&&!p.writes&&p.run[L"Lumedesktop"].exists,"other original install is retained");
    Port q;q.run[L"Lumedesktop"]=Entry(L"E:\\Other\\LumeRemake.exe");
    Check(UpgradeStartup(q,exe,true).ok&&!q.writes,"other preview install is retained");
    Port r;r.run[L"Lumedesktop"]=Entry(L"C:\\Programs\\Preview\\LumeRemake.exe");
    Check(UpgradeStartup(r,exe,true,L"C:\\Programs\\Preview\\LumeRemake.exe").ok&&r.writes,
        "explicit registered previous preview can follow the installer to D");
    Port s;s.run[L"Lumedesktop"]=Entry(old);s.task={true,false,true,true,old,L"--tray-only"};
    Check(UpgradeStartup(s,exe,true).ok&&!s.removals,"another task principal is preserved");
    Port t;t.run[L"Lumedesktop"]=Entry(old);t.task={true,true,true,true,old,L"--custom"};
    Check(UpgradeStartup(t,exe,true).ok&&!t.removals,"custom task arguments remain untouched");
}
void Recovery() {
    Port p;p.run[L"Lumedesktop"]=Entry(old);p.failWrite=true;
    Check(!UpgradeStartup(p,exe,true).ok&&p.run[L"Lumedesktop"].exists&&!p.removals,"write failure retains source startup");
    p.failWrite=false;p.failTask=true;p.task={true,true,true,true,old,L"--tray-only"};
    Check(!UpgradeStartup(p,exe,true).ok&&p.run[L"Lumedesktop"].exists,"task failure leaves source for retry");
    p.failTask=false;
    Check(UpgradeStartup(p,exe,true).ok&&!p.run[L"Lumedesktop"].exists,"retry completes without losing intent");
    Port q;q.task={true,true,true,false,old,L"--tray-only"};
    Check(UpgradeStartup(q,exe,true).ok&&!q.task.exists&&q.approved[L"Lume"].bytes[0]==3,
        "disabled orphan task is retired and stays Windows-disabled in the canonical namespace");
    Port r;r.run[L"Lumedesktop"]=EnabledStartupEntry(L"\"D:\\Lume\\LumeRemake.exe\" --custom");
    Check(UpgradeStartup(r,exe,true).ok&&!r.writes,"unrecognized Run arguments are retained");
}
}
int main(){try{Existing();Preview();Off();Boundaries();Recovery();
std::cout<<"PASS: original and preview startup identity, disabled bytes, exact ownership, failure and retry\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
