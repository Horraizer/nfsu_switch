"""Bound opt-in menu timestamp storage and power/target ownership."""
from pathlib import Path
import argparse

def check_results_exit(main,transition):
    # On applet exit during preparation only the results UI may return.
    # run() still drains the worker and hands the timed result to its caller.
    post=main[main.index('if(post_art && !pause_exit && !profile_stats'):main.index('if(failure.empty())return result;')]
    begin=post.index('const auto present_results=[&] {')
    worker=post.index('auto preparing_finish=std::async(std::launch::async,')
    close=post.index('if(!screen.poll_applet())',worker)
    focus=post.index('if(appletGetFocusState()',close)
    branch=''.join(line.split('//')[0] for line in post[close:focus].splitlines())
    assert ''.join(branch.split())=='if(!screen.poll_applet()){if(finish_sweep)throwCancel{};return;}'
    assert begin<worker<close<post.index('preparing_finish.get()')<post.index('try {present_results();}')
    assert post.index('try {present_results();}')<post.index('if (!renderer.close(close_error))')<post.index(
        'if(!pause_exit && post_race_result_ready(player_result) && result!=RaceReturn::restart')<post.index(
        'if(completed_place)*completed_place=race.session().player_won()?1U:')
    assert 'if(running_)running_=appletMainLoop();' in main
    driving=main[main.index('while (screen.poll_applet()) {',main.index('bool pause_exit=false;')):main.index('if(drag_shift_trace)drag_shift_trace->print();')]
    assert 'while(appletMainLoop())' not in driving
    assert 'while(screen.poll_applet())' in driving and 'if(pause_exit||!screen.poll_applet())break;' in driving
    assert driving.index('RaceReturn::abandon')<driving.index('if(closing_seconds>=')
    assert 'event_number==0 && !pause_exit && player_result.finish_valid && player_result.position==1' in main
    assert 'if(career_report&&(pause_exit||post_race_result_ready(player_result)))' in post
    assert 'defer_career_failure(result,completed_place?*completed_place:0,failure,terminal_failure)' in post
    assert 'outcome==RaceReturn::restart,&terminal_failure)' in transition
    assert 'while(outcome==RaceReturn::restart&&!terminal_failure&&screen.poll_applet())' in transition
    assert transition.index('career.intro_won(next,frontend_error)')<transition.index('if(intro_failure)std::rethrow_exception(intro_failure);')
    assert 'if(!sandbox&&!diagnostic_career)require(career_session.save(' in transition
    assert 'if(!diagnostic_career&&!career_session.save(save_base,career,profile,speech_error))' in transition
    assert transition.index('if(diagnostic_career){notice=')<transition.index('profiles.create_new_game_plus(')
    assert 'if(!diagnostic_career)require(publish_career_attempt(' in transition
    assert 'next_round=!diagnostic_career&&' in transition
    assert 'while(next_round&&screen.poll_applet());' in transition
    assert 'while(!leave && screen.poll_applet())' in transition
    assert transition.index('if(!screen.poll_applet())throw Cancel{};')<transition.index('if(career_scene_changed)require(')
    assert main.count('publish_career_attempt(')==1
    assert transition.index('outcome=run(root,')<transition.index(
        'publish_career_attempt(career,profile,outcome,completed,places,')<transition.index(
        'if(terminal_failure)std::rethrow_exception(terminal_failure);')


def check(root,renderer,main):
    mark=renderer[renderer.index('const auto mark_frontend='):renderer.index('mark_frontend(0);')]
    assert 'if(!frontend || !frontend_profile_passes)return;' in mark
    assert 'slot*208+point*16' in mark
    for slot in range(2):
        addresses=[slot*208+point*16 for point in range(13)]
        assert all(a%16==0 and a+16<=416 for a in addresses)
    assert '!impl_->block(416,' in renderer
    assert 'mark_frontend(10);' in renderer and 'mark_frontend(11);' in renderer
    assert '+slot*26' in renderer and '+slot*208,0,208' in renderer
    assert 'frontend && frontend_profile_passes' in renderer[renderer.index('const auto first_dynamic = package ?',renderer.index('bool record_frame(')):renderer.index('mark_frontend(8);')]
    for call in ('mark_frontend(0);','mark_frontend(face+1);','mark_frontend(7);','mark_frontend(8);','mark_frontend(9);'):
        assert call in renderer
    split=renderer[renderer.index('cmd.barrier(DkBarrier_Fragments, 0);',renderer.index('const auto first_dynamic = package ?',renderer.index('bool record_frame('))):renderer.index('if(!checkpoint(previous_dynamic?',renderer.index('const auto first_dynamic = package ?',renderer.index('bool record_frame(')))]
    assert 'if(frontend && frontend_profile_passes)' in split
    assert 'cmd.reportCounter(DkCounter_Timestamp,frontend_query_memory.getGpuAddr()+slot*208+12*16);' in split
    assert split.count('cmd.barrier(')==1
    assert 'fxaa_enabled=presentation && source.race_environment && !split_screen;' in renderer
    frame=renderer[renderer.index('bool record_frame('):renderer.index('bool present(std::string& error')]
    assert frame.index('if(fxaa_enabled) {')<frame.index('if (hud) emit_overlay(')
    assert frame.index('if (hud) emit_overlay(')<frame.index('query_memory.getGpuAddr()+slot*query_stride+16')
    assert 'sprites_end<car_end || words[17]<sprites_end' in renderer
    assert 'main_sprites=%.3f upscale=%.3f' in renderer
    assert 'consume_frontend_query(slot);' in renderer
    present=renderer[renderer.index('bool present(std::string& error'):renderer.index('bool capture(')]
    assert 'if(!loading_only && frontend && frontend_profile_passes)' in present
    assert 'frontend_query_pending[slot]=!loading_only && frontend && frontend_profile_passes;' in present
    assert 'if(!loading_only && !write_uniforms(*commands, slot,error))return false;' in present
    loading=present[present.index('if(loading_only) {'):present.index('} else if (!record_frame(')]
    assert 'emit_overlay(slot,frontend->vertices.data()' in loading
    assert 'record_frame(' not in loading and 'write_uniforms(' not in loading
    startup=main[main.index('const auto intro=play_original_intro('):main.index('const auto run_career_action=[&]')]
    splash=startup[startup.index('const auto show_startup_splash='):startup.index('show_startup_splash(true);')]
    assert splash.index('screen.startup_splash(art,0);')<splash.index('music.start(')<splash.index('padGetButtonsDown(&pad)')
    assert splash.index('if(alpha!=prompt_alpha || draw_song || drew_song)')<splash.index('screen.startup_splash(art,tick,')
    assert startup.count('music.start(')==1 and 'if(start_music)' in splash
    profile_loop=startup.index('!choose_profile(true)')
    assert startup.index('show_startup_splash(true);')<profile_loop
    assert profile_loop<startup.index('show_startup_splash(false);')
    assert profile_loop<startup.index('trace("profile.after")')
    assert startup.index('trace("profile.after")')<startup.index('FrontendAction pending=FrontendAction::none;')
    assert 'refresh_profile()' not in startup
    picker=startup[startup.index('const auto choose_profile='):startup.index('trace("profile.before")')]
    assert picker.index('art.record_profiles(')<picker.index('padGetButtonsDown(&pad)')
    assert 'const bool diagnostic_career=ab_record||ab_replay;' in startup
    assert 'require(profiles.list(' not in picker and 'if(!profiles.list(entries,selected,frontend_error,&incomplete))' in picker
    assert 'HidNpadButton_Y' in picker and 'refresh();continue;' in picker
    assert picker.index('if(diagnostic_career)')<picker.index('profiles.create(')
    assert 'if(diagnostic_career&&entries.empty())notice="A/B needs a profile. Create one in normal mode."' in picker
    assert 'if(diagnostic_career||incomplete)controls=' in picker
    assert 'startup?"Y: Retry   B: Back   +: Exit"' in picker
    assert 'if(startup&&(pressed&HidNpadButton_Plus))throw Cancel{};' in picker
    assert 'art.record_profiles(width,height,entries,selected,notice,frontend_ui,controls);' in picker
    assert 'if(diagnostic_career){refresh();continue;}' in picker
    assert '(!diagnostic_career&&!profiles.select(entries[selected].id,frontend_error))' in picker
    assert main.count('CareerSaveSession{}.load(active_profile->base,')==2
    assert 'load_career(active_profile->base,' not in main
    assert 'if(wet_road_seen)presentation.road_reflections=wet_road_reflections;' in startup
    assert 'if(replay||wet_road_seen)presentation.road_reflections=wet_road_reflections;' in main
    assert 'presentation_file.save_camera(options.camera_pov)' in main
    assert 'auto presentation=presentation_file.load(true);' in startup
    assert 'presentation_file.save_option(option_row,presentation)' in main
    start=main.index('const auto run_career_action=[&]')
    transition=main[start:main.index('\n                while (appletMainLoop()) {',start)]
    assert transition.index('frontend_renderer.reset();')<transition.index('frontend_gpu_profile.reset();')<transition.index('run(root,')
    assert transition.count('run(root,')==3
    check_results_exit(main,transition)
    close=transition[transition.index('const auto close_career='):transition.index('const auto prepare_garage=')]
    assert close.index('frontend_renderer->close(')<close.index('frontend_renderer.reset();')<close.index('frontend_gpu_profile.reset();')
    for start, call in (('}else if(accept&&row==Row::start)', 'result=run(root,'),
                        ('}else if(profile.page==CareerPage::briefing)', 'outcome=run(root,')):
        begin=transition.index(start)
        launch=transition[begin:transition.index(call,begin)]
        assert launch.index('close_career();music.stop();')<launch.index('release_showroom();')<launch.index('LoadingScreen ')
    drain=close[close.index('const auto close_career='):close.index('const auto release_showroom=')]
    assert drain.index('garage_load.join();')<drain.index('frontend_renderer->close(')<drain.index('retired_garage.reset();')
    for marker in ('frontend_scene.release_scene();','resident_car.clear();','garage_signature.clear();',
                   'garage_resident_base.clear();','garage_preview_indices.clear();','career_scene_changed=true;'):
        assert marker in close[close.index('const auto release_showroom='):close.index('const auto publish_career_scene=')]
    restore=transition[transition.index('const bool live_trade='):transition.index('if(sandbox||(profile.page==CareerPage::garage')]
    assert restore.index('!sandbox||!frontend_scene.environment()')<restore.index('load_owned_ride(')<restore.index('publish_career_scene();')
    intro=transition[transition.index('intro_result=run(root,'):transition.index('while(intro_result==RaceReturn::restart && !intro_failure && screen.poll_applet())')]
    assert 'selected_car,screen,pad,false,nullptr,0,&art,' in intro
    assert 'false,profile.name,' in intro and '&music,nullptr,intro_result==RaceReturn::restart,&intro_failure);' in intro
    assert 'open_underground(action,root,*active_profile,career,profile,frontend_error,career_session)' in transition
    assert 'career_session.save(save_base,career,next,frontend_error)' in transition
    assert 'career_session.save(save_base,career,profile,speech_error)' in transition
    assert 'career_hints' not in main and '(profile.frontend_hints&bit)' in transition
    assert 'entries.push_back(entry);' in picker
    assert 'profiles.select(pending_plus.id,frontend_error)' in transition
    for key in ('career_info','statistics'):
        assert f',{key},frontend_ui,presentation.metric_speed)' in main
    assert 'art.prepare_career_map(root,profile,frontend_error)' in transition
    assert 'load_owned_ride(root,width,height,garage_globals,' in transition
    assert main.index('std::unique_ptr<HandheldGpuProfile> frontend_gpu_profile;')<main.index('std::unique_ptr<DekoRenderer> frontend_renderer;')
    assert 'constexpr std::uint32_t menu_height=720;' in main
    assert 'art.atlas(),frontend_error,menu_height,profile_frame && !ab_minimal,active_trace,frontend_scene.draw_capacity())' in main
    opening=main[main.index('const auto open_frontend=[&]'):main.index('open_frontend();')]
    request='frontend_gpu_profile=std::make_unique<HandheldGpuProfile>(gpu_boost,!profile_frame&&!startup_trace);'
    assert opening.index(request)<opening.index('gpu_boost=frontend_gpu_profile->active();')<opening.index('frontend_renderer->open_frontend(')
    assert 'if(!allow_fallback || explicit_gpu_boost)throw std::runtime_error(reason);' in main
    # Diagnostic cadence reads only an existing post-present timestamp. It adds
    # no GPU command, wait or barrier and excludes opt-in profiling runs.
    counter=main[main.index('FrontendPresentationWindow presentation_window;'):main.index('if(presentation.diagnostic_logs && menu.selected()!=previous_selection) {',main.index('FrontendPresentationWindow presentation_window;'))]
    assert 'if(presentation.diagnostic_logs && !profile_frame && frontend_presentation_stats.sample(armTicksToNs(presented),presentation_window)' in counter
    assert main.index('present_frontend(frontend_ui,frontend_error,&present_timing)')<main.index('const auto presented=armGetSystemTick();')<main.index('FrontendPresentationWindow presentation_window;')
    assert all(word not in counter for word in ('wait','barrier','renderer->','armGetSystemTick'))
    assert 'frontend_presentation_stats.reset();' in opening
    assert 'self.clock_.resume();self.stats_.reset();' in main
    assert 'MENU PRESENT measured_intervals=' in counter and 'measured_fps=' in counter
    assert 'configuration, not measured clocks' in main
    # The existing upscale path puts UI on native presentation target.
    upscale=renderer[renderer.index('if (scene_target.upscale) {',renderer.index('bool record_frame(')):renderer.index('mark_frontend(9);')]
    assert upscale.index('cmd.bindRenderTargets(&present_view, nullptr);')<upscale.index('emit_overlay(slot,frontend->vertices.data()')

p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);root=p.parse_args().root
r=(root/'switch/deko_renderer.cpp').read_text();m=(root/'switch/race_main.cpp').read_text();check(root,r,m)
for name,bad_r,bad_m in [
    ('forget applet exit',r,m.replace('if(running_)running_=appletMainLoop();','running_=appletMainLoop();')),
    ('start next heat after exit',r,m.replace('next_round&&screen.poll_applet()', 'next_round&&appletMainLoop()')),
    ('discard timed result on close',r,m.replace('if(finish_sweep)throw Cancel{};', 'throw Cancel{};')),
    ('ignore finish sweep cancellation',r,m.replace('if(finish_sweep)throw Cancel{};', '')),
    ('award unfinished race',r,m.replace('if(!pause_exit && post_race_result_ready(player_result) && result!=','if(!pause_exit && result!=')),
    ('hide AB prerequisite',r,m.replace('if(diagnostic_career&&entries.empty())notice=', 'if(false)notice=')),
    ('offer creation in AB',r,m.replace('if(diagnostic_career||incomplete)controls=', 'if(incomplete)controls=')),
    ('ignore AB exit',r,m.replace('if(startup&&(pressed&HidNpadButton_Plus))throw Cancel{};', '')),
    ('ignore race exit',r,m.replace('if(pause_exit||!screen.poll_applet())','if(pause_exit||!appletMainLoop())')),
    ('drop confirmation during pause fade',r,m.replace('RaceReturn::abandon','RaceReturn::menu')),
    ('diagnostic writes career',r,m.replace('!sandbox&&!diagnostic_career','!sandbox')),
    ('diagnostic publishes finish',r,m.replace('if(!diagnostic_career)require(publish_career_attempt(', 'require(publish_career_attempt(')),
    ('drop timed UG0 result on failure',r,m.replace('event_number==0 && !pause_exit &&','event_number==0 && failure.empty() &&')),
    ('lose late restart error',r,m.replace('restart,&terminal_failure)','restart)')),
    ('start retry on failed close',r,m.replace('restart&&!terminal_failure&&','restart&&')),
    ('load missing selected profile',r,m.replace('CareerSaveSession{}.load(active_profile->base,','load_career(active_profile->base,')),
    ('camera persists launch overrides',r,m.replace('presentation_file.save_camera(options.camera_pov)','presentation_file.save(options)')),
    ('menu persists launch overrides',r,m.replace('presentation_file.save_option(option_row,presentation)','presentation_file.save(presentation)')),
    ('duplicate career publication',r,m.replace('publish_career_attempt(', 'publish_career_attempt();publish_career_attempt(')),
    ('pending query during loading',r.replace('frontend_query_pending[slot]=!loading_only && ','frontend_query_pending[slot]='),m),
    ('clear timestamps during loading',r.replace('if(!loading_only && frontend && frontend_profile_passes)','if(frontend && frontend_profile_passes)'),m),
    ('loading writes borrowed uniforms',r.replace('if(!loading_only && !write_uniforms','if(!write_uniforms'),m),
    ('profile accepts fallback',r,m.replace('gpu_boost,!profile_frame&&!startup_trace','gpu_boost,true')),
    ('explicit boost ignored',r,m.replace('!allow_fallback || explicit_gpu_boost','!allow_fallback')),
    ('inactive boost retained',r,m.replace('gpu_boost=frontend_gpu_profile->active();','')),
    ('counter always enabled',r,m.replace('presentation.diagnostic_logs && !profile_frame && frontend_presentation_stats.sample','!profile_frame && frontend_presentation_stats.sample')),
    ('retained quick room',r,m.replace('release_showroom();','',1)),
    ('missing quick restore',r,m.replace('!sandbox||!frontend_scene.environment()','!sandbox')),
    ('minimal menu pass profiling enabled',r,m.replace('menu_height,profile_frame && !ab_minimal,active_trace','menu_height,profile_frame,active_trace')),('FXAA applied to menu',r.replace('fxaa_enabled=presentation && source.race_environment && !split_screen;','fxaa_enabled=presentation;'),m),('profiling always on',r.replace('if(!frontend || !frontend_profile_passes)return;',''),m),('timestamp overlap',r.replace('slot*208+point*16','slot*32+point*16'),m),('extra sprite barrier',r.replace('cmd.reportCounter(DkCounter_Timestamp,frontend_query_memory.getGpuAddr()+slot*208+12*16);','cmd.barrier(DkBarrier_Fragments,0); cmd.reportCounter(DkCounter_Timestamp,frontend_query_memory.getGpuAddr()+slot*208+12*16);'),m),('power guard held into race',r,m.replace('frontend_gpu_profile.reset();','')),('menu scene height lowered',r,m.replace('menu_height=720;','menu_height=540;')),('UI target lowered',r.replace('cmd.bindRenderTargets(&present_view, nullptr);',''),m),('profile counter mixed in',r,m.replace('!profile_frame && frontend_presentation_stats.sample','frontend_presentation_stats.sample')),('reentry counter not reset',r,m.replace('frontend_presentation_stats.reset();','')),('extra counter GPU wait',r,m.replace('FrontendPresentationWindow presentation_window;','FrontendPresentationWindow presentation_window; frontend_renderer->wait();'))]:
    assert bad_r!=r or bad_m!=m, 'inactive negative control: '+name
    try:check(root,bad_r,bad_m)
    except (AssertionError,ValueError):print('PASS negative control: '+name)
    else:raise AssertionError('negative control accepted: '+name)
print('PASS bounded menu timestamp and power/target ownership source checks; not measured clocks or GPU execution')
