#include "nfsu/startup_journal.h"
#include "nfsu/campaign_sweep.h"
#include <cstdio>
#include <cstdlib>
#include <string>
namespace {
int fail_sync(int) {errno=EIO;return -1;}
unsigned sync_calls=0;
int fail_final_sync(int fd) {return ++sync_calls==1?nfsu::startup_journal_sync(fd):fail_sync(fd);}
}
int main(int argc,char** argv) {
    if(argc!=2)return 1;
    const std::string mode=argv[1];
    if(mode=="--write-and-abort") {
        nfsu::StartupJournal journal;
        if(!journal.open("startup.log") || !journal.mark("allocation.before","name=scene requested=2457600"))return 2;
        // No destructor or normal stream cleanup: models a fatal SDK abort.
        std::_Exit(23);
    }
    if(mode=="--exclusive") {
        nfsu::StartupJournal journal;
        return !journal.open("startup.log") && errno==EEXIST?0:3;
    }
    if(mode=="--sync-failure") {
        nfsu::StartupJournal journal(fail_sync);
        if(!journal.open("sync-failure.log"))return 4;
        if(journal.mark("allocation.before","name=scene") || std::string(journal.error()).find("fsync failed")==std::string::npos)return 5;
        return !journal.close()?0:6;
    }
    if(mode=="--close-failure") {
        nfsu::StartupJournal journal(fail_final_sync);
        if(!journal.open("close-failure.log") || !journal.mark("renderer.ready","ok=1"))return 7;
        return !journal.close() && std::string(journal.error()).find("final fsync failed")!=std::string::npos?0:8;
    }
    const nfsu::CampaignSweepCase intro_case{0,0,1,0},first{1,0,4,0},second{1,1,5,1};
    const std::vector<nfsu::CampaignSweepCase> cases{intro_case,first,second};
    const nfsu::CampaignSweepRun smoke{"build",cases,false},finish{"build",cases,true};
    if(mode=="--sweep-abort") {
        nfsu::StartupJournal journal;
        if(!journal.open("event-0-round-1.log") || !journal.mark("case.begin",smoke.identity(intro_case).c_str(),false) ||
           !journal.mark("race.first_frame","",false))return 10;
        std::_Exit(23);
    }
    if(mode=="--sweep-resume") {
        using namespace nfsu;
        const auto intro=read_campaign_sweep_record("event-0-round-1.log",smoke,intro_case);
        const auto read_first=[&](const CampaignSweepRun& run) {
            return read_campaign_sweep_record("event-1-round-1.log",run,first);
        };
        if(intro.status!=CampaignSweepStatus::interrupted || intro.stage!="race.first_frame" ||
           read_first(smoke).status!=CampaignSweepStatus::pending)return 11;
        StartupJournal log;
        if(!log.open("event-1-round-1.log") || !log.mark("case.begin",smoke.identity(first).c_str(),false) ||
           !log.mark("race.target","after_go_ms=2000 frames=1 track_draws=2 car_draws=3",false) || !log.mark("case.pass","elapsed_ms=3000",false) ||
           !log.close())return 12;
        if(!log.open("event-1-round-2.log") || !log.mark("case.begin",smoke.identity(second).c_str(),false) ||
           !log.mark("race.gpu_upload","",false) || !log.mark("case.fail","reason=upload refused",false) ||
           !log.close())return 13;
        const auto passed=read_first(smoke);
        const auto failed=read_campaign_sweep_record("event-1-round-2.log",smoke,second);
        if(passed.status!=CampaignSweepStatus::passed || passed.stage!="race.target" ||
           failed.status!=CampaignSweepStatus::failed || failed.stage!="race.gpu_upload")return 14;
        for(const bool torn:{false,true}) {
            std::ofstream f("torn.log",std::ios::binary|std::ios::trunc);
            f<<"MENU STARTUP seq=1 stage=case.begin "<<smoke.identity(second)<<"\n";
            if(torn)f<<"MENU STARTUP seq=2 stage=race.target after_go_ms=2000 frames=1 track_draws=2 car_draws=3\n";
            f<<"MENU STARTUP seq=3 stage=case.pass elapsed_ms=3000";
            if(!torn)f<<'\n';
            f.close();
            if(read_campaign_sweep_record("torn.log",smoke,second).status!=CampaignSweepStatus::interrupted)return 15;
        }
        for(const auto* tail:{"seq= stage=case.pass elapsed_ms=3000","seq=3 stage=case.pass elapsed_ms=",
                              "seq=3 stage=case.pass elapsed_ms=0","seq=3 stage=case.pass elapsed_ms=1x"}) {
            std::ofstream f("bad-terminal.log",std::ios::binary|std::ios::trunc);
            f<<"MENU STARTUP seq=1 stage=case.begin "<<smoke.identity(first)<<"\n"
             <<"MENU STARTUP seq=2 stage=race.target after_go_ms=2000 frames=1 track_draws=2 car_draws=3\n"
             <<"MENU STARTUP "<<tail<<"\n";
            f.close();
            if(read_campaign_sweep_record("bad-terminal.log",smoke,first).status!=CampaignSweepStatus::interrupted)
                return 22;
        }
        if(smoke.folder()==finish.folder() ||
           read_first(finish).status!=CampaignSweepStatus::interrupted ||
           read_first({"other",cases,false}).status!=CampaignSweepStatus::interrupted ||
           read_first({"build",{intro_case,first},false}).status!=CampaignSweepStatus::interrupted ||
           read_campaign_sweep_record(first.filename(),smoke,{1,0,8,0}).status!=CampaignSweepStatus::interrupted)
            return 16;
        for(int i=0;i<3;++i) {
            const auto path="finish-"+std::to_string(i)+".log";
            if(!log.open(path.c_str()) || !log.mark("case.begin",finish.identity(first).c_str(),false) ||
               (i && !log.mark("career.saving","",false)) ||
               !log.mark("race.target",i==1?"after_go_ms=2000":"saved_win=0 next_round=2 bank=500",false) ||
               !log.mark("case.pass","elapsed_ms=3000",false) || !log.close())return 17;
            const auto status=read_campaign_sweep_record(path,finish,first).status;
            if(status!=(i==2?CampaignSweepStatus::passed:CampaignSweepStatus::interrupted))return 18;
        }
        unsigned target_id=0;
        const auto target_status=[&](const CampaignSweepRun& run,const CampaignSweepCase& test,const char* detail) {
            const std::string path="target-"+std::to_string(++target_id)+".log";
            if(!log.open(path.c_str()) || !log.mark("case.begin",run.identity(test).c_str(),false) ||
               (run.finish && !log.mark("career.saving","",false)) || !log.mark("race.target",detail,false) ||
               !log.mark("case.pass","elapsed_ms=3000",false) || !log.close())
                throw std::runtime_error("cannot write sweep target fixture");
            return read_campaign_sweep_record(path,run,test).status;
        };
        if(target_status(smoke,first,"after_go_ms=2025 frames=61 track_draws=2 car_draws=3")!=CampaignSweepStatus::passed ||
           target_status(finish,second,"saved_win=1 next_round=0 bank=500")!=CampaignSweepStatus::passed ||
           target_status(finish,intro_case,"saved_win=1 next_round=0 bank=0")!=CampaignSweepStatus::passed)return 19;
        int accepted=0;
        for(const auto* detail:{"after_go_ms=","after_go_ms= frames=61","after_go_ms=2000x",
                                "after_go_ms=0","after_go_ms=1999 frames=61 track_draws=2 car_draws=3",
                                "saved_win=1 next_round=2 bank=500","saved_win=0 next_round=0 bank=500",
                                "saved_win=1 next_round=0 bank=500","saved_win=0 next_round=3 bank=500",
                                "saved_win=0 next_round=","saved_win=1 next_round= bank=500",
                                "saved_win=1 next_round=0x bank=500","saved_win=0 next_round=4294967296"}) {
            if(target_status(detail[0]=='a'?smoke:finish,first,detail)!=CampaignSweepStatus::interrupted) {
                std::fprintf(stderr,"accepted invalid sweep target [%s]\n",detail);
                ++accepted;
            }
        }
        for(const auto* detail:{"after_go_ms=2000","after_go_ms=2000 frames=0 track_draws=2 car_draws=3",
                                "after_go_ms=2000 frames=1 track_draws=0 car_draws=3",
                                "after_go_ms=2000 frames=1 track_draws=2 car_draws=0",
                                "after_go_ms=2000 frames=1 track_draws=2",
                                "after_go_ms=2000 frames=1 track_draws=2 car_draws=3x",
                                "after_go_ms=2000 frames=-1 track_draws=2 car_draws=3",
                                "after_go_ms=2000 frames=18446744073709551616 track_draws=2 car_draws=3",
                                "after_go_ms=2000 frames=1 track_draws=2 car_draws=3 car_draws=0",
                                "saved_win=1 next_round=0","saved_win=1 next_round=0 bank=",
                                "saved_win=1 next_round=0 bank=-1","saved_win=1 next_round=0 bank=4294967296",
                                "saved_win=1 next_round=0 bank=1x","saved_win=0 next_round=2 bank="}) {
            const bool smoke_case=detail[0]=='a';
            const bool final=std::string_view(detail).find("saved_win=1")==0;
            if(target_status(smoke_case?smoke:finish,final?second:first,detail)!=CampaignSweepStatus::interrupted) {
                std::fprintf(stderr,"accepted incomplete sweep target [%s]\n",detail);
                ++accepted;
            }
        }
        if(accepted)return 20;
        if(target_status(finish,second,"saved_win=0 next_round=3 bank=500")!=CampaignSweepStatus::interrupted ||
           target_status(finish,second,"saved_win=1 next_round=2 bank=500")!=CampaignSweepStatus::interrupted)return 21;
        return 0;
    }
    return 9;
}
