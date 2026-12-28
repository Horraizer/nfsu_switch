#pragma once
#include "nfsu/frontend_music.h"
#include <chrono>
#include <cstdio>
#include <future>
#include <optional>
#include <utility>

namespace nfsu::audio {
// The race output belongs exclusively to the worker from launch until
// completion. A confirmation during that interval belongs to the new port.
class ResultsAudio {
    std::future<bool> opening_;
    std::optional<FrontendSound> confirmation_;
    bool tried_=false,playing_=false;
public:
    bool playing() const noexcept { return playing_; }
    bool opening() const noexcept { return opening_.valid(); }

    template<class Race,class Launch>
    void update(Race& race,FrontendMusic& menu,Launch launch) {
        try {
            if(opening()) {
                if(opening_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
                playing_=opening_.get();
                if(playing_&&confirmation_)menu.sound(*confirmation_);
                confirmation_.reset();
            }else if(!tried_&&race.finish_music_drained()) {
                tried_=true;
                opening_=launch();
            }
        }catch(const std::exception& e) {
            // A worker or thread creation failure must not lose results.
            tried_=true;confirmation_.reset();
            std::fprintf(stderr,"MULTIPLAYER_POST_MUSIC %s\n",e.what());
        }
    }

    template<class Race>
    void cue(FrontendSound id,Race& race,FrontendMusic& menu) {
        if(playing_)menu.sound(id);
        else if(!tried_)race.frontend_sound(id);
        else if(opening()&&(id==FrontendSound::select||id==FrontendSound::back))confirmation_=id;
    }
    template<class Race>
    bool pending(Race& race,FrontendMusic& menu) const {
        return opening()||(playing_?menu.sound_active():!tried_&&race.frontend_sound_active());
    }
};
}
