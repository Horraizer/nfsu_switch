#pragma once
#include "nfsu/frontend.h"
#include "nfsu/race_session.h"
#include "nfsu/race_lap_hud.h"
#include "nfsu/race_statistics_sample.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
namespace nfsu {
// Original586580 flags0/2 suppress zero minutes; flags2 reserves the
// first column for '+'. English formatting is the existing native5 adapter.
inline std::string post_race_time(std::int32_t ticks,bool gap=false) {
    RaceLapHudText text;
    if(!format_lap_hud_ticks(ticks,RaceLapHudStyle::native5,text))return "--:--.--";
    if(ticks>=0 && ticks<240000)std::snprintf(text.data(),text.size(),"%5d.%02d",ticks/4000,(ticks%4000)/40);
    if(gap && ticks>=0) {
        if(text[0]!=' ') {
            const auto length=std::strlen(text.data());
            std::memmove(text.data()+1,text.data(),length-1);
        }
        text[0]='+';
    }
    return text.data();
}
// Native 49D4C0/49D5B0 leave the time empty for a final position
// without a timed finish. Explicit retirement statuses keep their own text.
inline const char* post_race_status_text(RacerStatus status) noexcept {
    switch(status) {
    case RacerStatus::knocked_out:return "Knocked Out";
    case RacerStatus::blown_engine:return "Blown Engine";
    case RacerStatus::totalled:return "Totaled";
    case RacerStatus::out_of_time:return "Timeup";
    default:return "--:--.--";
    }
}
inline bool post_race_has_time(RacerStatus status,bool valid,std::int32_t ticks) noexcept {
    return status==RacerStatus::normal_completion&&valid&&ticks>0;
}
inline bool post_race_has_time(const RaceResultRow& row) noexcept {
    return row.total_estimated||post_race_has_time(row.status,row.total_valid,row.total_ticks);
}
// Same-step places are assigned by progress. Crossing stamps can put
// the classified winner later, so all pages clamp the gap the same way.
inline std::string post_race_gap(const RaceResultRow& row,const RaceResultRow& winner) {
    return post_race_time(std::max(0,row.total_ticks-winner.total_ticks),true);
}
// PostRaceStats49CEE0 circuit binding. Speed/distance are measured from this
// port's completed fixed physics steps, not from render or wall-clock cadence.
// This is a statistics adapter, not a claim of retail telemetry bit parity.
inline unsigned post_race_drift_position(const RaceSession& session,unsigned actor) {
    if(session.human_rival()&&session.rival_count()==1&&actor<2) {
        const auto first=drift_duel_leader(session.style().item(0).total,session.rival(0).style().item(0).total);
        return actor==first?1U:2U;
    }
    return (actor?session.rival(actor-1):session).player_position();
}
class RaceResultStatistics {
public:
    void observe(const RaceSession& session) {
        const auto& t=session.timing();
        if(t.step<last_step_)*this={};
        if(t.step==last_step_)return;
        last_step_=t.step;
        if(!t.go_valid || t.step<=t.go_step || t.racers.empty())return;
        for(unsigned actor=0;actor<t.racers.size()&&actor<samples_.size();++actor) {
            auto& sample=samples_[actor];if(sample.done)continue;
            const auto& driver=actor?session.rival(actor-1):session;
            const auto& v=driver.car().velocity;
            const double speed=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);
            const double dt=session.world_frame_seconds();
            sample.top=std::max(sample.top,speed);sample.distance+=speed*dt;sample.seconds+=dt;
            const auto& racer=t.racers[actor];
            for(unsigned lap=1;lap<sample.positions.size();++lap) {
                if(sample.positions[lap]||racer.lap_ticks[lap]<=0)continue;
                if(session.is_drift()) {
                    sample.positions[lap]=post_race_drift_position(session,actor);
                    const float total=driver.style().item(0).total;
                    sample.scores[lap]=total-sample.last_score;sample.last_score=total;continue;
                }
                rank_lap(session,lap);
            }
            sample.done=racer.finish_valid||racer.status!=RacerStatus::not_finished;
        }
    }
    double player_metres()const noexcept{return samples_[0].distance;}
    const RaceStatisticsSample& sample(unsigned actor)const {return samples_.at(actor);}
    void replace_samples(const std::array<RaceStatisticsSample,4>& samples,std::size_t step) noexcept {
        samples_=samples;last_step_=step;
    }
    PostRaceValues values(const RaceSession& session,const std::string& car,unsigned actor=0,bool metric=false)const {
        const auto& t=session.timing();const auto& r=t.racers.at(actor);
        const auto& sample=samples_.at(actor);
        const auto& driver=actor?session.rival(actor-1):session;
        const std::string name=actor?session.rival_name(actor-1):session.player_name();
        const auto& positions_=sample.positions;const auto& scores_=sample.scores;
        const auto top_=sample.top,distance_=sample.distance,seconds_=sample.seconds;
        // Unit selection is local presentation. Preserve the original USA
        // conversions without changing stored or network samples.
        const double speed=metric?3.6:2.237, distance=metric?.001:.000625;
        const char* speed_unit=metric?"KM/H":"MPH";
        const char* distance_unit=metric?"KM":"MI";
        PostRaceValues out;
        if(session.is_drift()) {
            //49CD90/49D940/49DF30: two statistics and per-lap scores.
            const auto& score=driver.style().item(0);
            out["RacerName"]=name+" - "+car;
            out["RaceFinishedPosition"]="0"+std::to_string(post_race_drift_position(session,actor));
            out["DataName_1"]="BEST DRIFT SCORE:";
            out["Data_1"]=std::to_string(int(score.best));
            out["DataName_2"]="LONGEST DRIFT:";
            char duration[48];std::snprintf(duration,sizeof duration,"%.2f sec",score.longest);
            out["Data_2"]=duration;
            out["AllLapTimesTitle"]="ALL LAP SCORES";
            out["PositionAfterEachLapTitle"]="";
            for(unsigned lap=1;lap<positions_.size();++lap)if(positions_[lap]) {
                const auto key=std::to_string(lap);
                out["LapNumber_"+key]=key;
                out["AllLapTimes_"+key]=std::to_string(int(scores_[lap]));
                out["PositionAfterEachLap_"+key]=std::to_string(positions_[lap]);
            }
            return out;
        }
        const char* labels[]={"FINISH TIME:","TIME BEHIND:","BEST LAP TIME:",
            "TOP SPEED:","AVERAGE SPEED:","TRIP ODOMETER:","LAPS LED:"};
        for(unsigned i=0;i<7;++i)out["DataName_"+std::to_string(i+1)]=labels[i];
        out["RacerName"]=name+" - "+car;
        // result_rows supplies one row per racer, including projected times
        // for unclassified rivals at closure. Never write estimates to timing.
        const auto rows=session.result_rows();
        for(const auto& row:rows)if(row.racer==actor) {
            const bool timed=post_race_has_time(row);
            out["RaceFinishedPosition"]=(row.position<10?"0":"")+std::to_string(row.position);
            out["Data_1"]=timed?format_race_ticks(row.total_ticks):"--:--.--";
            out["Data_2"]=timed&&row.position!=1&&post_race_has_time(rows.front())?
                post_race_gap(row,rows.front()):post_race_status_text(row.status);
            break;
        }
        if(session.is_drag()) {
            //49CC70 ->49D4C0/49D5B0/49DB30/49DE00/49DE80.
            out["DataName_3"]="TOP SPEED:";
            out["DataName_4"]="PERFECT SHIFTS:";
            out["DataName_5"]="PERFECT SHIFT %:";
            out["DataName_6"]=out["DataName_7"]="";
            char text[64];std::snprintf(text,sizeof text,"%.2f %s",top_*speed,speed_unit);
            out["Data_3"]=text;
            out["Data_4"]=std::to_string(driver.drag_perfect_shifts())+"/"+std::to_string(driver.drag_shifts());
            //49DE80 uses a binary32 fraction and one decimal, including0/0.
            const float percent=driver.drag_shifts()?float(driver.drag_perfect_shifts())/float(driver.drag_shifts())*100.F:0.F;
            std::snprintf(text,sizeof text,"%3.1f%%",percent);out["Data_5"]=text;
            out["AllLapTimesTitle"]=out["PositionAfterEachLapTitle"]="";
            return out;
        }
        const bool sprint=session.course().route.point_to_point;
        if(sprint) {
            const char* labels[]={"TOP SPEED:","AVERAGE SPEED:","TRIP ODOMETER:"};
            for(unsigned i=0;i<3;++i)out["DataName_"+std::to_string(i+3)]=labels[i];
            out["DataName_6"]=out["DataName_7"]="";
            char text[64];std::snprintf(text,sizeof text,"%.2f %s",top_*speed,speed_unit);out["Data_3"]=text;
            std::snprintf(text,sizeof text,"%.2f %s",(seconds_?distance_/seconds_:0)*speed,speed_unit);out["Data_4"]=text;
            std::snprintf(text,sizeof text,"%.2f %s",distance_*distance,distance_unit);out["Data_5"]=text;
            out["AllLapTimesTitle"]=out["PositionAfterEachLapTitle"]="";return out;
        }
        std::int32_t best=kRaceNoTime;
        unsigned led=0;
        for(unsigned lap=1;lap<positions_.size();++lap)if(r.lap_ticks[lap]>0) {
            best=std::min(best,r.lap_ticks[lap]);
            const auto index=std::to_string(lap);
            out["LapNumber_"+index]=index;
            out["AllLapTimes_"+index]=format_race_ticks(r.lap_ticks[lap]);
            out["PositionAfterEachLap_"+index]=std::to_string(positions_[lap]);
            if(positions_[lap]==1)++led;
        }
        out["Data_3"]=best==kRaceNoTime?"--:--.--":format_race_ticks(best);
        auto number=[](double value,const char* unit){char b[64];std::snprintf(b,sizeof b,"%.2f %s",value,unit);return std::string(b);};
        out["Data_4"]=number(top_*speed,speed_unit);
        out["Data_5"]=number((seconds_?distance_/seconds_:0)*speed,speed_unit);
        out["Data_6"]=number(distance_*distance,distance_unit);
        out["Data_7"]=std::to_string(led);
        return out;
    }
private:
    // Revisit just this lap when a new crossing arrives. Equal stamps
    // can occur on adjacent steps. Resolve them in authority actor order
    // before sending samples to a guest with a different local actor zero.
    void rank_lap(const RaceSession& session,unsigned lap) {
        const auto& timing=session.timing();
        // A lapped field can skip cuts. All eliminations on one step
        // belong to the same lap, given by the total retired through it.
        const auto cut_here=[&](const RaceRacerTiming& r) {
            if(r.status!=RacerStatus::knocked_out||r.highest_lap!=int(lap))return false;
            return std::count_if(timing.racers.begin(),timing.racers.end(),[&](const auto& other) {
                return other.status==RacerStatus::knocked_out&&other.finish_step<=r.finish_step;
            })==int(lap);
        };
        for(unsigned i=0;i<timing.racers.size()&&i<samples_.size();++i) {
            const auto& r=timing.racers[i];
            if(r.lap_ticks[lap]<=0)continue;
            auto& place=samples_[i].positions[lap];
            const bool classified=r.status==RacerStatus::normal_completion||cut_here(r);
            if(classified&&r.position>0&&r.highest_lap==int(lap)) {
                place=unsigned(r.position);
                continue;
            }
            place=1;
            const auto ticks=r.lap_total_ticks[lap];
            for(std::size_t n=0;n<timing.racers.size();++n) {
                // Its split may be earlier, but its last place is reserved.
                if(cut_here(timing.racers[n]))continue;
                const auto other=timing.racers[n].lap_total_ticks[lap];
                if(other>0&&(other<ticks||(other==ticks&&n<i)))++place;
            }
        }
    }
    std::size_t last_step_=0;
    std::array<RaceStatisticsSample,4> samples_{};
};
//4ACE64 clamps visual reputation to1;49F920 converts it to an integer
// before49F566 multiplies the category subtotal. Race points are not changed.
inline int post_race_style_multiplier(float reputation) {
    return std::isfinite(reputation)?int(std::clamp(reputation,1.F,5.F)):1;
}
inline int post_race_style_subtotal(const RaceSession& session) {
    int sum=0;
    for(unsigned i=session.is_drift()?1:0;i<kRaceStyleKinds;++i)
        if(session.style().rule(i).enabled)sum+=int(session.style().item(i).total);
    return sum;
}
// Bind the genuine PostRaceResults/StyleAnimator/RewardPopup object names.
inline bool post_race_result_ready(const RaceRacerTiming& result) noexcept {
    return result.finish_valid||result.status==RacerStatus::knocked_out||
        result.status==RacerStatus::blown_engine||result.status==RacerStatus::totalled||
        result.status==RacerStatus::out_of_time;
}
inline PostRaceValues post_race_report(const RaceSession& session,PostRaceValues values,
    const std::array<std::string,4>& car_labels,unsigned prize,std::uint32_t previous_style=0,float visual_reputation=0) {
    values["RaceMode"]=session.is_drag()?"drag":session.is_drift()?"drift":session.course().route.point_to_point?"sprint":"circuit";
    const auto rows=session.result_rows();
    for(unsigned n=0;n<4;++n) {
        const auto key=std::to_string(n+1);
        const bool drift=session.is_drift();
        const unsigned actor=drift?session.drift_competition().standings()[n].actor:n<rows.size()?unsigned(rows[n].racer):4;
        values["Pos"+key]=actor<rows.size()||drift?std::to_string(n+1):"";
        values["Name"+key]=actor==0?session.player_name():drift?session.drift_competition().standings()[n].name:
            actor<=session.rival_count()?session.rival_name(actor-1):"";
        values["CarModel_"+key]=actor<car_labels.size()?car_labels[actor]:"";
        values["BestLap_"+key]="";
        values["Time"+key]=values["Lead"+key]="";
        if(drift) {
            values["Time"+key]=std::to_string(int(session.drift_competition().standings()[n].score));
            values["Lead"+key]=values["Time"+key];
        }else if(n<rows.size()) {
            const auto& r=rows[n];
            const bool timed=post_race_has_time(r);
            values["Time"+key]=timed?post_race_time(r.total_ticks):post_race_status_text(r.status);
            values["Lead"+key]=values["Time"+key];
            if(n&&timed&&post_race_has_time(rows[0]))
                values["Lead"+key]=post_race_gap(r,rows[0]);
            if(r.best_lap_ticks!=kRaceNoTime && !session.is_drag())values["BestLap_"+key]=format_race_ticks(r.best_lap_ticks);
        }
        if(actor==0)values["PlayerRow"]=key;
    }
    int subtotal=0;
    for(unsigned i=session.is_drift()?1:0;i<kRaceStyleKinds;++i)if(session.style().rule(i).enabled && int(session.style().item(i).total)!=0) {
        const auto points=int(session.style().item(i).total);subtotal+=points;
        const auto key=std::to_string(i);
        values["StyleLabel"+key]=session.style().rule(i).label;
        values["StyleValue"+key]=std::to_string(points);
    }
    values["StyleCategory"]="";values["StyleCategoryPoints"]="";
    values["CountingStylePoints"]=std::to_string(subtotal);
    const int multiplier=post_race_style_multiplier(visual_reputation);
    values["StyleMultiplier"]=std::to_string(multiplier);values["TotalPointsAnimate"]=std::to_string(subtotal*multiplier);
    values["UserName"]=session.player_name();
    values["CareerStyleBase"]=std::to_string(previous_style);
    values["RewardBlurbString"]="Congratulations!  You have "+std::to_string(prize)+" added to your Bank.";
    values["Victory_Title"]="Race Victory Reward";
    return values;
}

// Shared Quick Race table for two real humans. No virtual drift opponents,
// campaign style/reward queue, bank mutation or event completion is involved.
inline std::array<unsigned,2> post_race_two_human_order(const RaceSession& session) {
    if(session.is_drift()) {
        const auto first=drift_duel_leader(session.style().item(0).total,session.rival(0).style().item(0).total);
        return {{first,1-first}};
    }
    const auto rows=session.result_rows();
    return {{unsigned(rows.at(0).racer),unsigned(rows.at(1).racer)}};
}
inline PostRaceValues post_race_two_human_report(const RaceSession& session,PostRaceValues values,
                                                const std::array<std::string,2>& labels) {
    values["RaceMode"]=session.is_drag()?"drag":session.is_drift()?"drift":session.course().route.point_to_point?"sprint":"circuit";
    const auto rows=session.result_rows();
    const std::array<float,2> scores{{session.style().item(0).total,session.rival(0).style().item(0).total}};
    const auto order=post_race_two_human_order(session);
    for(unsigned n=0;n<4;++n) {
        const auto key=std::to_string(n+1);
        for(const auto* field:{"Pos","Name","CarModel_","BestLap_","Time","Lead"})values[std::string(field)+key]="";
        if(n>=2||n>=rows.size())continue;
        const unsigned actor=session.is_drift()?order[n]:unsigned(rows[n].racer);
        values["Pos"+key]=key;values["Name"+key]=actor?session.rival_name(0):session.player_name();
        values["CarModel_"+key]=labels[actor];
        if(!actor)values["PlayerRow"]=key;
        if(session.is_drift()) {
            values["Time"+key]=values["Lead"+key]=std::to_string(int(scores[actor]));
        } else {
            const auto& row=rows[n];const bool timed=post_race_has_time(row);
            values["Time"+key]=timed?post_race_time(row.total_ticks):post_race_status_text(row.status);
            values["Lead"+key]=n&&timed&&post_race_has_time(rows[0])?
                post_race_gap(row,rows[0]):values["Time"+key];
            if(row.best_lap_ticks!=kRaceNoTime&&!session.is_drag())values["BestLap_"+key]=format_race_ticks(row.best_lap_ticks);
        }
    }
    values["UserName"]=session.player_name();
    return values;
}

inline void bind_post_race_tournament(PostRaceValues& values,const CareerTournament& tournament) {
    if(!tournament.round||tournament.round>tournament.places.size())return;
    const auto& places=tournament.places[tournament.round-1];
    const auto order=tournament.order(),totals=tournament.totals();
    for(unsigned row=0;row<order.size();++row) {
        const auto config=order[row],place=places[config];
        if(place<1||place>order.size())continue;
        // 49AB60: the report already has names, cars and times in finish
        // order. Match the tournament configuration to that exact row.
        const auto race=std::to_string(place),overall=std::to_string(row+1);
        values["PointEarned_"+race]="Points Earned: "+std::to_string(CareerTournament::points_for_place(place));
        values["TotalPoints_"+race]="Total Points: "+std::to_string(totals[config]);
        // 49AF90: keep the final ranking separate so Back restores the heat.
        values["OverallName"+overall]=values.at("Name"+race);
        values["OverallCarModel_"+overall]=values.at("CarModel_"+race);
        values["OverallTotalPoints_"+overall]=values.at("TotalPoints_"+race);
    }
}

//49F1B0/49F2B0 category cadence:0.5s pause, count to1.75s,
//hold until strictly after2.55s;49F403/49F490 multiplier/total stages.
class PostRaceStyleAnimator {
public:
    explicit PostRaceStyleAnimator(const PostRaceValues& values) {
        for(unsigned i=0;i<kRaceStyleKinds;++i) {
            const auto key=std::to_string(i);auto p=values.find("StyleValue"+key),l=values.find("StyleLabel"+key);
            if(p!=values.end()&&l!=values.end())items_.push_back({l->second,std::stoi(p->second)});
        }
        auto b=values.find("CareerStyleBase");if(b!=values.end())base_=std::stoll(b->second);
        for(const auto& p:items_)total_+=p.second;
        auto m=values.find("StyleMultiplier");if(m!=values.end())multiplier_=std::stoi(m->second);
    }
    void advance(double seconds) {if(std::isfinite(seconds)&&seconds>0&&seconds<=1)elapsed_+=seconds;}
    void finish() {elapsed_=duration();}
    bool done()const {return elapsed_>=duration();}
    void bind(PostRaceValues& values)const {
        const auto index=std::min(items_.size(),std::size_t(elapsed_/2.55));
        //49F120 restarts StyleCategory Flashy for each category.49F33A..
        //49F385 flash subtotal/new category or multiplier;49F470/49F5A5
        //restart TotalPointsAnimate. UI scripts use1200 ticks per second.
        const auto clock=[](double seconds){return std::to_string(unsigned(std::min(std::max(seconds,0.0)*1200,16777215.0)));};
        if(!items_.empty())values["CategoryFlashTick"]=clock(elapsed_-std::min(index,items_.size()-1)*2.55);
        if(index&&items_.size()>1)values["CountingFlashTick"]=clock(elapsed_-std::min(index,items_.size()-1)*2.55);
        if(index==items_.size()) {
            const auto t=elapsed_-items_.size()*2.55;
            values["MultiplierFlashTick"]=clock(t);
            if(t>.5)values["TotalFlashTick"]=clock(t-(t>=3.5?3.5:.5));
        }
        int sum=0;for(std::size_t i=0;i<index;++i)sum+=items_[i].second;
        values["StyleCategory"]=index<items_.size()?items_[index].first:items_.empty()?"":items_.back().first;
        values["StyleCategoryPoints"]=index<items_.size()?std::to_string(items_[index].second):items_.empty()?"":std::to_string(items_.back().second);
        if(index<items_.size()) {
            const auto ticks=std::int64_t(elapsed_*4000)-std::int64_t(index)*10200;
            const float t=float(ticks)*.00025F;
            const int part=t<=.5F?0:t<=1.75F?int(float(items_[index].second)*((t-.5F)/1.25F)+.5F):items_[index].second;
            values["StyleStage"]="0";values["CountingStylePoints"]=std::to_string(sum+part);
            values["CareerStyleDisplayed"]=std::to_string(base_);
        }else {
            const double t=elapsed_-items_.size()*2.55;
            values["StyleStage"]=t<=.5?"1":"2";
            values["CountingStylePoints"]=std::to_string(total_);
            const int awarded=total_*multiplier_;
            const int part=t<=1?0:t<3.5?int(float(awarded)*float((t-1)/2.5)+.5F):awarded;
            values["TotalPointsAnimate"]=std::to_string(part);
            values["CareerStyleDisplayed"]=std::to_string(std::max<std::int64_t>(0,base_+part));
        }
    }
private:
    double duration()const {return items_.size()*2.55+3.5;}
    std::vector<std::pair<std::string,int>> items_;
    double elapsed_=0;int total_=0,multiplier_=1;std::int64_t base_=0;
};

}
