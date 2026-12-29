#include "core/widget/widget_preferences.h"
#include <cstdlib>
#include <iostream>
using namespace lume::widget;
void Expect(bool value,const char* message){if(!value){std::cerr<<message<<'\n';std::exit(1);}}
int main(){
    const Limits limits{340,216,320,204,720,720};
    auto prefs=Defaults(limits);std::string text;
    Expect(prefs.width==340&&prefs.height==216&&!prefs.enabled,"original defaults");
    Expect(Encode(prefs,text,limits),"encode performance dimensions");
    Preferences decoded;
    Expect(Decode(text,decoded,limits)&&decoded.height==216,"roundtrip");
    prefs.enabled=true;prefs.locked=true;prefs.frosted=true;prefs.placed=true;prefs.x=-1200;prefs.y=-100;
    Expect(Encode(prefs,text,limits)&&Decode(text,decoded,limits)&&decoded.x==-1200&&decoded.locked&&decoded.frosted,"negative monitor coordinates survive");
    const auto saved=decoded;
    {
        auto custom=Defaults(limits);custom.width=393;custom.height=307;custom.x=-937;custom.y=219;
        custom.placed=true;custom.enabled=false;custom.locked=false;custom.frosted=false;
        custom.solid=true;custom.panelColor=0x123456;custom.textColor=0x234567;std::string value;Preferences restored;
        Expect(Encode(custom,value,limits)&&Decode(value,restored,limits)&&restored.width==393&&
            restored.height==307&&restored.x==-937&&restored.y==219&&restored.placed&&
            !restored.enabled&&!restored.locked&&restored.solid&&restored.panelColor==0x123456&&restored.textColor==0x234567,
            "all shared widget geometry color and explicit false choices survive roundtrip");
        auto reset=DefaultAppearance(custom,limits);
        Expect(reset.textColor==0xffffff&&reset.panelColor==0x2c2c2e&&reset.x==custom.x&&reset.placed==custom.placed,
            "appearance reset restores both colors while preserving placement");
        auto invalid=value;invalid.insert(1,"\"textColor\":0,");
        Expect(!Decode(invalid,restored,limits),"duplicate text colors rejected");
        for(const auto color:{-1,0x1000000}){
            custom.textColor=color;
            Expect(!Encode(custom,text,limits),"out-of-range text colors never persisted");
            invalid=value;const auto first=invalid.find("\"textColor\":");
            invalid.replace(first,invalid.find('}',first)-first,"\"textColor\":"+std::to_string(color));
            Expect(!Decode(invalid,restored,limits),"out-of-range text colors rejected on load");
        }
    }
    {
        const std::string head="{\"version\":1,\"enabled\":true,\"locked\":false,\"material\":\"";
        const std::string tail="\",\"placed\":true,\"x\":7,\"y\":8,\"width\":400,\"height\":300}";
        Preferences liquid,earlier;liquid.frosted=earlier.frosted=true;std::string again;
        Expect(Decode(head+"liquid-glass"+tail,liquid,limits)&&Decode(head+"liquid-glass-studio"+tail,earlier,limits)&&
            !earlier.frosted&&!earlier.solid&&earlier.frosted==liquid.frosted&&earlier.solid==liquid.solid&&
            earlier.enabled==liquid.enabled&&earlier.locked==liquid.locked&&earlier.placed==liquid.placed&&
            earlier.x==liquid.x&&earlier.y==liquid.y&&earlier.width==liquid.width&&earlier.height==liquid.height&&
            earlier.panelColor==liquid.panelColor&&earlier.textColor==0xffffff&&liquid.textColor==0xffffff,
            "earlier widget settings keep the white text default");
        Expect(Encode(earlier,again,limits)&&again==head+"liquid-glass"+tail,"liquid-glass-studio is never written back");
    }
    Expect(!Decode(text+"x",decoded,limits)&&decoded.x==saved.x,"invalid input never changes destination");
    auto duplicate=text;duplicate.insert(1,"\"enabled\":true,");
    Expect(!Decode(duplicate,decoded,limits),"duplicate keys rejected");
    prefs.width=100;
    Expect(!Encode(prefs,text,limits),"invalid geometry not persisted");
    Expect(!Decode(std::string(9000,' '),decoded,limits),"bounded input");
    {
        // A live window measured on a display with another DPI can come out a
        // pixel outside the limits; clamping keeps the save from rolling the
        // widget back to off.
        auto edge=Defaults(limits);edge.width=limits.maxWidth+1;edge.height=limits.minHeight-1;
        edge.x=-100001;edge.y=100001;
        const auto clamped=Clamped(edge,limits);
        Expect(clamped.width==limits.maxWidth&&clamped.height==limits.minHeight&&
            clamped.x==-100000&&clamped.y==100000,"a DPI-rounded window is clamped into the limits");
        auto inside=Defaults(limits);inside.width=400;inside.height=300;inside.x=50;inside.y=60;
        const auto kept=Clamped(inside,limits);
        Expect(kept.width==400&&kept.height==300&&kept.x==50&&kept.y==60,
            "clamping preserves geometry already inside the limits");
    }
    {
        const Limits standard{400,190,152,152,720,720};
        auto custom=Defaults(standard);
        custom.width=400;custom.height=260;
        Expect(ScalePercent(custom,400,190)!=100,
            "the size percentage accounts for height as well as width");
        const auto baseline=Scaled(custom,100,400,190,standard);
        Expect(baseline.width==400&&baseline.height==190&&ScalePercent(baseline,400,190)==100,
            "100 percent restores the common rectangular baseline");
        const auto larger=Scaled(custom,150,400,190,standard);
        Expect(larger.width==600&&larger.height==285,
            "larger rectangular sizes keep the baseline aspect ratio");
        const Limits square{400,190,152,152,720,720};
        const auto squareDefault=Scaled(Defaults(square),100,190,190,square);
        Expect(squareDefault.width==190&&squareDefault.height==190&&
            ScalePercent(squareDefault,190,190)==100,
            "square components share the 190 DIP clock-card baseline");
    }
    {
        const auto percentLimits=PercentSizing(Limits{400,190,152,152,720,720});
        const std::string legacy=R"({"version":1,"enabled":false,"locked":true,"material":"frosted-glass","placed":true,"x":-88,"y":61,"width":320,"height":152})";
        Preferences migrated;bool needsMigration=false;
        Expect(Decode(legacy,migrated,percentLimits,&needsMigration)&&needsMigration&&
            migrated.width==400&&migrated.height==190&&!migrated.enabled&&migrated.locked&&
            migrated.frosted&&migrated.x==-88&&migrated.y==61&&migrated.placed,
            "old disabled widgets migrate only size while retaining position lock and material");
        std::string current;
        Expect(Encode(migrated,current,percentLimits)&&current.find("\"version\":2")!=std::string::npos,
            "size migration is versioned on save");
        auto adjusted=migrated;adjusted.width=320;adjusted.height=152;
        Expect(Encode(adjusted,current,percentLimits)&&Decode(current,migrated,percentLimits,&needsMigration)&&
            !needsMigration&&migrated.width==320&&migrated.height==152,
            "saved user dimensions never migrate again");
        Preferences unaffected;
        Expect(Decode(legacy,unaffected,Limits{400,190,152,152,720,720})&&
            unaffected.width==320&&unaffected.height==152,
            "shared codec callers without a component size slider remain v1-compatible");
    }
    std::cout<<"widget preferences passed\n";
}
