#pragma once
#include "nfsu/career.h"
#include <exception>
#include <stdexcept>
#include <utility>

namespace nfsu {
enum class RaceReturn { menu, restart, intro_won, quit_tournament, restart_tournament, sweep_complete, failed, abandon };

// A nonterminal menu return (system exit, capture limit) is not a
// confirmation. Only a timed result or an explicit choice can be saved.
inline bool career_decided(RaceReturn result,unsigned place) noexcept {
    return (result==RaceReturn::menu&&place!=0)||result==RaceReturn::intro_won||
        result==RaceReturn::restart||result==RaceReturn::restart_tournament||
        result==RaceReturn::abandon||result==RaceReturn::quit_tournament;
}

// Late presentation errors remain visible, but the caller first publishes
// the decision and must not launch a retry or next heat on this error.
inline bool defer_career_failure(RaceReturn result,unsigned place,const std::string& failure,
                                 std::exception_ptr* pending) {
    if(!pending||failure.empty()||!career_decided(result,place))return false;
    *pending=std::make_exception_ptr(std::runtime_error(failure));
    return true;
}

inline unsigned career_round(const CareerProfile& p) noexcept {
    return p.tournament.event==p.selected_event?p.tournament.round:0U;
}
using CareerMapKey=std::pair<unsigned,unsigned>;
inline CareerMapKey career_map_key(const CareerProfile& p) noexcept {
    return {p.selected_event,career_round(p)};
}

// Older saves could return to the map with standings still attached.
// Resume them before dispatching map inputs, just like a saved briefing.
inline void resume_career_tournament(CareerProfile& p) noexcept {
    if(p.page==CareerPage::map&&career_round(p))p.page=CareerPage::briefing;
}
inline bool cycle_career_difficulty(CareerProfile& p,bool previous) noexcept {
    if(p.page!=CareerPage::briefing||career_round(p))return false;
    p.difficulty=(p.difficulty+(previous?2:1))%3;
    return true;
}

class CareerTournamentLeave {
public:
    enum class Action { ordinary, ask, waiting, cancel, abandon };
    static constexpr const char* prompt="Leave tournament and lose all standings?";
    Action input(const CareerProfile& p,bool back,bool accept) noexcept {
        if(waiting_) {
            if(!back&&!accept)return Action::waiting;
            waiting_=false;
            return back?Action::cancel:Action::abandon;
        }
        if(!back||p.page!=CareerPage::briefing||!career_round(p))return Action::ordinary;
        waiting_=true;
        return Action::ask;
    }
private:
    bool waiting_=false;
};

// The only publication point for a numbered career attempt. The caller's
// store updates the live profile only after its durable write succeeds.
template<class Store>
bool publish_career_attempt(const CareerCatalog& career,const CareerProfile& profile,
    RaceReturn outcome,unsigned place,const std::array<unsigned,4>& places,int style,
    const CareerRaceReport& report,const Store& store,std::string& error) {
    if(!career_decided(outcome,place)){error.clear();return true;}
    auto next=profile;
    next.magazine_pending|=report.magazine_records;
    record_career_statistics(next.statistics,
        career.statistics_track_mask(profile.selected_event,career_round(profile)),report);
    if(outcome==RaceReturn::restart||outcome==RaceReturn::restart_tournament) {
        if(outcome==RaceReturn::restart_tournament)next.tournament={profile.selected_event,0,{}};
        ++next.restarts;
    }else if(!apply_career_race_result(career,next,place,places,style,error,report.finished_normally)) {
        return false;
    }
    store(next);
    return true;
}
}
