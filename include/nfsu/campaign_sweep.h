#pragma once
#include "nfsu/race_events.h"
#include "nfsu/sha256.h"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace nfsu {
struct CampaignSweepCase {
    unsigned event,round;
    int track,direction;

    std::string filename() const {
        return "event-"+std::to_string(event)+"-round-"+std::to_string(round+1)+".log";
    }
};

// Keep the retail manifest independent of the port's supported race list.
// Missing or mismatched runtime support is reported as a failed case.
inline std::vector<CampaignSweepCase> campaign_sweep_cases(const RaceEventTable& table,unsigned last_event) {
    if(!table.ok())throw std::runtime_error("invalid campaign sweep event table");
    std::vector<CampaignSweepCase> cases;
    for(const auto& event:table.records) {
        if(event.number>last_event || event.kind==kRaceEventKindNeverAvailable)continue;
        for(unsigned i=0;i<event.races.size();++i) {
            const auto& race=event.races[i];
            cases.push_back({event.number,i,race.track,race.direction});
        }
    }
    std::sort(cases.begin(),cases.end(),[](const auto& a,const auto& b) {
        return a.event!=b.event?a.event<b.event:a.round<b.round;
    });
    if(cases.empty() || cases.front().event!=0 || cases.back().event!=last_event)
        throw std::runtime_error("incomplete campaign sweep event range");
    return cases;
}

// Derive this from the full catalog before applying --sweep-event. A
// single-event retry must match the corresponding unfiltered run.
struct CampaignSweepRun {
    std::string build,manifest;
    bool finish;
    std::vector<std::pair<unsigned,unsigned>> later_rounds;

    CampaignSweepRun(std::string tag,const std::vector<CampaignSweepCase>& cases,bool full)
        :build(std::move(tag)),finish(full) {
        Sha256 digest;
        for(const auto& test:cases) {
            if(full && test.round)later_rounds.emplace_back(test.event,test.round);
            const auto row=case_fields(test)+"\n";
            digest.update(row.data(),row.size());
        }
        manifest=sha256_hex(digest.finish());
    }
    // The writer saves a one-based round after advancing, or zero on
    // the final win. Use the same unfiltered manifest as the run ID.
    unsigned next_round(const CampaignSweepCase& test)const {
        const auto next=std::make_pair(test.event,test.round+1);
        return std::find(later_rounds.begin(),later_rounds.end(),next)==later_rounds.end()?0:test.round+2;
    }
    static std::string case_fields(const CampaignSweepCase& test) {
        return "event="+std::to_string(test.event)+" round="+std::to_string(test.round+1)+
               " track="+std::to_string(test.track)+" direction="+std::to_string(test.direction);
    }
    std::string mode()const {return finish?"finish":"smoke";}
    std::string folder()const {return mode()+"-"+manifest;}
    std::string identity(const CampaignSweepCase& test)const {
        return "build="+build+" mode="+mode()+" manifest="+manifest+" "+case_fields(test);
    }
};

enum class CampaignSweepStatus { pending, interrupted, failed, passed };
struct CampaignSweepRecord {
    CampaignSweepStatus status=CampaignSweepStatus::pending;
    std::string stage;
};

inline CampaignSweepRecord read_campaign_sweep_record(const std::filesystem::path& path,
    const CampaignSweepRun& run,const CampaignSweepCase& test) {
    if(!std::filesystem::exists(path))return {};
    std::ifstream log(path,std::ios::binary);
    if(!log)throw std::runtime_error("cannot read campaign sweep case "+path.filename().string());
    CampaignSweepRecord result{CampaignSweepStatus::interrupted,"case.open"};
    bool began=false,saving=false,reached_target=false;
    // Consume exactly the fields emitted by the target writer. A separator
    // belongs to the following prefix, and no suffix may go unparsed.
    const auto number_field=[](std::string_view& detail,std::string_view prefix,auto& value) {
        if(detail.substr(0,prefix.size())!=prefix)return false;
        const auto* end=detail.data()+detail.size();
        const auto number=std::from_chars(detail.data()+prefix.size(),end,value);
        if(number.ec!=std::errc{})return false;
        detail.remove_prefix(static_cast<std::size_t>(number.ptr-detail.data()));
        return true;
    };
    std::string line;
    // A truncated line from a process abort is never a terminal marker.
    while(std::getline(log,line) && !log.eof()) {
        constexpr const char* prefix="MENU STARTUP seq=";
        const auto at=line.find(" stage=");
        if(line.rfind(prefix,0)!=0 || at==std::string::npos)continue;
        auto sequence=std::string_view(line).substr(0,at);
        unsigned seq=0;
        if(!number_field(sequence,prefix,seq)||!seq||!sequence.empty())return result;
        const auto from=at+7;
        const auto end=line.find(' ',from);
        const auto stage=line.substr(from,end-from);
        const auto detail=end==std::string::npos?std::string{}:line.substr(end+1);
        if(!began || stage=="case.begin") {
            if(began || stage!="case.begin" || detail!=run.identity(test))
                return {CampaignSweepStatus::interrupted,"case.identity"};
            began=true;
        }
        if(stage=="career.saving")saving=true;
        if(stage=="race.target") {
            std::string_view fields=detail;
            if(run.finish) {
                const auto next=run.next_round(test);
                unsigned round=0,bank=0;
                reached_target=saving && number_field(fields,next?"saved_win=0 next_round=":
                    "saved_win=1 next_round=",round) && round==next &&
                    number_field(fields," bank=",bank) && fields.empty();
            }else {
                unsigned ms=0;
                std::uint64_t frames=0;
                std::size_t track=0,cars=0;
                reached_target=number_field(fields,"after_go_ms=",ms) && ms>=2000 &&
                    number_field(fields," frames=",frames) && frames &&
                    number_field(fields," track_draws=",track) && track &&
                    number_field(fields," car_draws=",cars) && cars && fields.empty();
            }
        }
        if(stage=="case.fail")return {CampaignSweepStatus::failed,result.stage};
        if(stage=="case.pass") {
            std::string_view fields=detail;
            std::uint64_t elapsed=0;
            if(reached_target && number_field(fields,"elapsed_ms=",elapsed) && elapsed && fields.empty())
                result.status=CampaignSweepStatus::passed;
            return result;
        }
        result.stage=stage;
    }
    if(log.bad())throw std::runtime_error("cannot read complete campaign sweep case "+path.filename().string());
    return result;
}
}
