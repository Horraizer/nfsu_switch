"""Check ordinary-race GPU sample wiring and reject the observed null-context bug."""
from pathlib import Path
import argparse


def check_nested_targets(main, renderer):
    # The loading-only submit cannot touch the borrowed scene before get().
    sync = main[main.index('const auto sync_race_target='):main.index('const auto resume_cube_updates=')]
    assert sync.index('appletGetOperationMode()') < sync.index('deko_effective_scene_height(')
    assert sync.index('scene.set_low_car_reflections(false);') < sync.index('prepare_frame();')
    assert sync.index('prepare_frame();') < sync.index('renderer.reconfigure_target(')
    assert sync.index('renderer.reconfigure_target(') < sync.index('renderer.set_frontend_overlay(*overlay,error,final)')
    assert 'final?results_atlas:pause_atlas' in sync and '!final && request_blur' in sync
    pause = main[main.index('if(ordinary_ui&&pause_requested'):main.index('pause_buttons.close(')]
    assert pause.index('while(screen.poll_applet())') < pause.index('sync_race_target(pause_atlas,nullptr,record_race_frame)')
    assert pause.index('sync_race_target(') < pause.index('renderer.present_frontend(') < pause.index('resume_cube_updates();')
    loading = main[main.index('auto preparing_finish=std::async'):main.index('finish_loading.reset();')]
    assert loading.index('preparing_finish.get()') < loading.index(
        'if(preparation_complete && sync_race_target(&finish_loading->atlas(),&results_art.atlas(),record_finish_scene))')
    assert loading.count('sync_race_target(') == 1
    assert 'resume_cube_updates();' not in loading
    results = main[main.index('flow_mark("post.begin"'):main.index('try {present_results();}')]
    poll = 'sync_race_target(&results_art.atlas(),&results_art.atlas(),record_finish_scene)'
    assert results.count(poll) == 2
    assert results.index('while(screen.poll_applet())') < results.index(poll) < results.index('while(armGetSystemTick()<cue_deadline')
    assert results.index('while(armGetSystemTick()<cue_deadline') < results.rindex(poll) < results.index('renderer.present_frontend(')
    assert results.count('resume_cube_updates();') == 2
    # Preserve only a drained, frozen image. Copy completion must precede
    # freeing it. Both the direct resize and the 1080 fallback use this path.
    assert renderer.count('if(!reset_target(error))return false;') == 2
    carry = renderer[renderer.index('bool DekoRenderer::reset_target('):renderer.index('bool DekoRenderer::open_race_target(')]
    assert 'impl_->light_history.frozen && impl_->streaks_initialized' in carry
    assert 'std::move(impl_->device)' in carry and 'std::move(impl_->diagnostics)' in carry
    assert 'next->gpu_bytes=next->gpu_peak_bytes=memory.getSize();' in carry
    assert 'next->previous_streak=memory;' in carry and 'next->blocks.push_back(std::move(*owner));' in carry
    resize = renderer[renderer.index('bool DekoRenderer::open_race_target('):renderer.index('bool DekoRenderer::present_split(')]
    restore = 'if(!impl_->restore_paused_history(error))return false;'
    assert resize.count(restore) == 2
    assert resize.index('replacement_overlay_fits(') < resize.index(restore) < resize.index('impl_->prepare_optional_water_pass(')
    assert resize.index('if (!impl_->shutdown(error))') < resize.index('if(!reset_target(error))') < resize.index('scene_height=720;') < resize.rindex(restore)
    copy = renderer[renderer.index('bool restore_paused_history('):renderer.index('bool replacement_overlay_fits(')]
    assert copy.index('cmd.blitImage(') < copy.index('if(!submit(error))') < copy.index('release_completed_block(previous_streak,')
    assert copy.index('release_completed_block(previous_streak,') < copy.index('streaks_initialized=true;')


def check(main, renderer):
    call = main[main.index('require(renderer.present(error,'):]
    call = call[:call.index('),error);')]
    assert 'profile_frame ?' not in call
    assert 'ab_minimal?nullptr:&present,&scene_frame,' in call
    context = main[main.index('const DekoSceneFrame scene_frame{'):main.index('const auto present_start', main.index('const DekoSceneFrame scene_frame{'))]
    assert 'const bool profiling_grid=grid_probe&&active_before&&stage_before!=RaceStage::none;' in main
    assert '(driving_before||profiling_grid)&&!finished' in context
    assert 'profile_frame || cpu_probe' in context
    present = renderer[renderer.index('bool present(std::string& error, DekoPresentTiming*'):renderer.index('bool capture(')]
    assert 'query_recording=profile_enabled && (!frontend || scene_frame) && (!scene_frame || scene_frame->sample);' in present
    split = renderer[renderer.index('bool present_split('):renderer.index('bool present(std::string& error, DekoPresentTiming*')]
    assert 'query_recording=profile_enabled&&timing;' in split
    assert present.index('frame_fences[slot].wait()') < present.index('consume_query(slot)') < present.index('query_recording=')
    direct = main[main.index('const DekoSceneFrame scene_frame{'):]
    # Ordinary live races skip these probes unless explicitly requested.
    # Both target paths must retain queries after a resolution change.
    flat = ' '.join(main.split())
    assert 'const bool measured_race=!replay_mode&&!ab_enabled&&!sweep&&!panel_mode&&!nos_self_check;' in flat
    assert 'std::strstr(NFSU_RACE_BUILD_TAG' not in main
    assert '#ifdef NFSU_SWITCH_DRAG_START_TRACE const bool drag_trace=event_number==4;' in flat
    assert '#if defined(NFSU_SWITCH_SPIKE_PROBE) || defined(NFSU_SWITCH_GRID_PROBE) const bool spike_probe=!panel_mode&&!ab_enabled;' in flat
    assert '#ifdef NFSU_SWITCH_GRID_PROBE const bool grid_probe=spike_probe;' in flat
    assert 'if(measured_race&&!periodic_stats&&!drag_trace&&!recovery_trace)race.omit_replay_hashes();' in flat
    assert main.index('race.omit_replay_hashes()') < main.index('race.start(')
    assert ('const bool periodic_stats=!ab_minimal && (!measured_race || profile_frame || spike_probe || '
            'presentation.diagnostic_logs || handling_telemetry || hud_trace);') in flat
    assert 'const bool cpu_probe=periodic_stats && (spike_probe || presented%60==0);' in flat
    assert 'renderer.open_race_target(frame.commands,error,scene.draw_capacity(),profile_frame||periodic_stats,' in flat
    assert 'renderer.reconfigure_target(frame.commands,error,scene.draw_capacity(), profile_frame || periodic_stats,' in flat
    cadence = ('if (periodic_stats && !profile_frame && (presented == 1 || presented % 120 == 0 || '
               '(finished && !printed_final_perf))) { const auto& sampled_gpu=renderer.gpu_profile(); '
               'std::printf("GPU_PROBE_PROGRESS samples=')
    assert cadence in ' '.join(direct[:direct.index('PERF BUILD')].split())
    assert main.count('GPU_PROBE_PROGRESS samples=') == 1
    assert 'if(periodic_stats && !panel_mode && !profile_stats && !ab_enabled) {' in direct
    assert 'GPU_PROBE scene samples=' in direct
    panel = main[main.index('if (panel_mode) {'):main.index('const DekoSceneFrame scene_frame{')]
    assert 'GPU_PROBE_PROGRESS samples=' not in panel


parser = argparse.ArgumentParser()
parser.add_argument('--root', type=Path, required=True)
args = parser.parse_args()
main = (args.root/'switch/race_main.cpp').read_text(encoding='ascii')
renderer = (args.root/'switch/deko_renderer.cpp').read_text(encoding='ascii')
check(main, renderer)
check_nested_targets(main, renderer)
for mutation in ('sync_race_target(pause_atlas,nullptr,record_race_frame)',
                 'preparation_complete && sync_race_target', 'resume_cube_updates();',
                 'sync_race_target(&results_art.atlas(),&results_art.atlas(),record_finish_scene)'):
    try:
        check_nested_targets(main.replace(mutation, '', 1), renderer)
    except (AssertionError, ValueError):
        continue
    raise AssertionError('mode change regression not detected: '+mutation)
for name, changed in [
    ('ordinary null frame', main.replace('ab_minimal?nullptr:&present,&scene_frame,', 'ab_minimal?nullptr:&present,profile_frame ? &scene_frame : nullptr,')),
    ('missing ordinary progress', main.replace('GPU_PROBE_PROGRESS samples=', 'GPU_PROBE_HIDDEN samples=')),
    ('normal play always probed', main.replace('!measured_race || profile_frame', 'measured_race || profile_frame')),
    ('drop diagnostics', main.replace('presentation.diagnostic_logs || handling_telemetry', 'handling_telemetry')),
    ('tag enables diagnostics', main.replace('event_number==4;', 'event_number==4&&std::strstr(NFSU_RACE_BUILD_TAG,"drag-start-");')),
    ('drop replay hash', main.replace('if(measured_race&&!periodic_stats', 'if(!periodic_stats')),
    ('bypass CPU gate', main.replace('cpu_probe=periodic_stats && ', 'cpu_probe=')),
    ('drop initial queries', main.replace('profile_frame||periodic_stats,sky', 'profile_frame,sky')),
    ('drop resized queries', main.replace('profile_frame || periodic_stats,sky', 'profile_frame,sky')),
    ('ungated progress', main.replace('periodic_stats && !profile_frame && (presented', '!profile_frame && (presented')),
    ('always sample', main.replace('profile_frame || cpu_probe', 'true')),
    ('include finish', main.replace('(driving_before||profiling_grid)&&!finished', '(driving_before||profiling_grid)')),
    ('always sample grid', main.replace('profiling_grid=grid_probe&&active_before', 'profiling_grid=active_before')),
]:
    assert changed != main
    try:
        check(changed, renderer)
    except AssertionError:
        continue
    raise AssertionError('regression not detected: '+name)
for name, changed in [
    ('sample frontend without scene', renderer.replace('(!frontend || scene_frame)', 'true')),
    ('sample split without timing', renderer.replace('profile_enabled&&timing;', 'profile_enabled;')),
]:
    assert changed != renderer
    try:
        check(main, changed)
    except AssertionError:
        continue
    raise AssertionError('regression not detected: '+name)
print('PASS GPU sample wiring including split and grid; hardware timings remain required')
