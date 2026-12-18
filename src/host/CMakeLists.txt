# The adapter from the simulation's records to the view contract (docs/behaviour/view.md 8): no SDL, so it is built whether or not the shell is,
# and the tests link it.
add_library(kamata_view_adapter STATIC view_adapter.cpp light_facts.cpp)
target_include_directories(kamata_view_adapter PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_view_adapter PUBLIC kamata_core kamata_sim kamata_view)
kamata_sim_target(kamata_view_adapter)
kamata_warnings(kamata_view_adapter)
kamata_sanitize(kamata_view_adapter)

# The frame log's file sink (standard C++ file output, no SDL): built whether or not the shell is, and the tests link it.
add_library(kamata_frame_log_sink STATIC frame_log_sink.cpp)
target_include_directories(kamata_frame_log_sink PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_frame_log_sink PUBLIC kamata_render_frame_log kamata_core)
kamata_warnings(kamata_frame_log_sink)
kamata_sanitize(kamata_frame_log_sink)

# A file read or written whole (host/file_bytes.h) and the lock file between starts (host/lock_file.h), on core alone: the replay's tools and the careers' store link it, and neither needs the other's dependencies.
add_library(kamata_host_files STATIC file_bytes.cpp path_text.cpp lock_file.cpp)
target_include_directories(kamata_host_files PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_files PUBLIC kamata_core)
kamata_warnings(kamata_host_files)
kamata_sanitize(kamata_host_files)

# The portable launch (docs/status/k8/portable-launch.md): the data root beside the exe and kamata.ini (parsed, its schema and defaults, the file made, read and set aside). On core alone, no SDL.
add_library(kamata_host_settings STATIC ini_document.cpp settings_schema.cpp settings_rows.cpp settings_file.cpp data_root.cpp)
target_include_directories(kamata_host_settings PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_settings PUBLIC kamata_host_files kamata_core)
kamata_warnings(kamata_host_settings)
kamata_sanitize(kamata_host_settings)

# The settings menu (docs/SETTINGS_PLAN.md S3, S4): its state machine, how a change reaches the running game, and the overlay that holds the run while it is open and writes kamata.ini when it closes. No SDL, no device: the live
# run lends it the window's presses and draws its page (host/live/overlay_pictures.h).
add_library(kamata_host_settings_menu STATIC settings_menu.cpp settings_apply.cpp settings_overlay.cpp)
target_include_directories(kamata_host_settings_menu PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_settings_menu PUBLIC kamata_host_settings kamata_ui_pc_settings kamata_core)
kamata_warnings(kamata_host_settings_menu)
kamata_sanitize(kamata_host_settings_menu)

# The disc a run reads and the first start that unpacks the player's CHD beside the exe (the dialogs behind an interface: host/live/launch_dialogs.h has the system's). No SDL.
add_library(kamata_host_disc_setup STATIC disc_extract.cpp disc_setup.cpp)
target_include_directories(kamata_host_disc_setup PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_disc_setup PUBLIC kamata_host_settings kamata_assets kamata_core)
kamata_warnings(kamata_host_disc_setup)
kamata_sanitize(kamata_host_disc_setup)

# How a replayed race starts and the replay's input of each tick (D69): the codec of the start block, the replay file opened and read, a file read whole. No SDL, no
# device: the test tools that make or follow a replay link it.
add_library(kamata_host_replay STATIC race_start.cpp replay_input.cpp replay_recorder.cpp)
target_include_directories(kamata_host_replay PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_replay PUBLIC kamata_host_files kamata_core kamata_sim kamata_load)
kamata_sim_target(kamata_host_replay)
kamata_warnings(kamata_host_replay)
kamata_sanitize(kamata_host_replay)

# The title as a screen of the flow (D497): the adapter between `flow::Screen` and `ui::TitleScreen`. No SDL, no device.
# Which of the attract's scenes is loaded, and when (docs/status/k8/memory.md P3, P4): the policy the title drives, over the demo and cinematic sources' interfaces.
add_library(kamata_host_attract STATIC attract_scenes.cpp)
target_include_directories(kamata_host_attract PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_attract PUBLIC kamata_host_demo_plan kamata_core)
kamata_sim_target(kamata_host_attract)
kamata_warnings(kamata_host_attract)
kamata_sanitize(kamata_host_attract)

add_library(kamata_host_title STATIC title_flow_screen.cpp)
target_include_directories(kamata_host_title PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_title PUBLIC kamata_host_attract kamata_flow kamata_ui_title kamata_view kamata_core)
kamata_sim_target(kamata_host_title)
kamata_warnings(kamata_host_title)
kamata_sanitize(kamata_host_title)

# The opening cinematic as a screen of the flow (D871): the plan made of the user's game (the one conversion the tool and the lockstep tests share) and the adapter between `flow::Screen` and `ui::CinematicScreen`. No SDL, no device.
add_library(kamata_host_cinematic STATIC cinematic_plan.cpp cinematic_flow_screen.cpp)
target_include_directories(kamata_host_cinematic PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_cinematic PUBLIC kamata_flow kamata_ui_cinematic kamata_view kamata_load kamata_assets kamata_core)
kamata_sim_target(kamata_host_cinematic)
kamata_warnings(kamata_host_cinematic)
kamata_sanitize(kamata_host_cinematic)
# The sound of a race and of the screens before it (K4 H, docs/behaviour/audio-host.md 1 to 9 and 10): the adapter from the simulation's sound events to the mixer's commands (the one file pair that includes both), the assets
# the mixer plays from, the engine that renders a tick, the ring to the device and the objects that join them (the race's sound, the flow's music). No SDL, no device: the tests link it, `--headless` runs it.
add_library(kamata_host_sound STATIC sound_adapter.cpp sound_streams.cpp sound_assets.cpp archive_stream_reader.cpp sound_wants.cpp audio_engine.cpp audio_ring.cpp race_sound.cpp flow_music.cpp)
target_include_directories(kamata_host_sound PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_sound PUBLIC kamata_audio kamata_sim kamata_assets kamata_core)
kamata_sim_target(kamata_host_sound)
kamata_warnings(kamata_host_sound)
kamata_sanitize(kamata_host_sound)

# The race's composition (K3 plan 3.9): the load from the disc, the simulation's session, the frontend's builder and `kamata --race`'s command and options, and the screens before the race (the Namco logo
# over `ui`, the flow's lead-in). No SDL and no device either: `--headless` is the whole race with neither, and the tests link it.
add_library(kamata_host_race STATIC controller_sample.cpp gamepad_mapping.cpp rumble.cpp rumble_sender.cpp tick_observers.cpp tail_worker.cpp race_stage.cpp race_swap.cpp player_stage.cpp race_load_hooks.cpp run_races.cpp race_recordings.cpp player_race_flow_screen.cpp race_modes.cpp replay_flow_screen.cpp default_race.cpp demo_race.cpp demo_flow_screen.cpp logo_flow_screen.cpp race_source.cpp view_presses.cpp race_load.cpp race_session.cpp frame_builder.cpp prepared_race.cpp tick_step.cpp pacing_choice.cpp display_change.cpp size_follow.cpp headless_run.cpp race_loop.cpp race_command.cpp options.cpp apply_settings.cpp launch_policy.cpp demo_stage.cpp cinematic_music.cpp
  menu_services.cpp menu_sound.cpp menu_tables.cpp menu_layers.cpp course_card_art.cpp menu_data.cpp menu_browser.cpp menu_flow_screen.cpp menu_setup.cpp menu_text_bank.cpp menu_race_start.cpp menu_live_pads.cpp menu_record_defaults.cpp menu_scene_facts.cpp turntable_pose.cpp turntable_lamps.cpp turntable_frames.cpp menu_car_set.cpp menu_floor.cpp menu_mode_band.cpp menu_figure.cpp game_pause.cpp game_results.cpp results_jump.cpp game_replay_overlay.cpp game_ending.cpp game_music_player.cpp music_player_preview.cpp ending_art.cpp ending_picture_fill.cpp menu_entry_flow_screen.cpp menu_loader.cpp overlay_art.cpp flow_track_file.cpp flow_track_session.cpp)   # from menu_services: the game's menus in the window (K8 H0; the entry: fast boot)
# `ViewAdapterSetup` has no defaults on purpose (a race input left out must not silently mean none): where the host fills it, clang refuses a designated initialiser that leaves a field out. MSVC has no such warning
# (its C4100-family and /W4 do not cover designated initialisers), so there the rule is the code's alone: the one production caller names every field, and the test helpers do too.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set_source_files_properties(race_session.cpp PROPERTIES COMPILE_OPTIONS "-Werror=missing-designated-field-initializers")
endif()
target_include_directories(kamata_host_race PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_race PUBLIC kamata_ui_pc_settings kamata_ui_menus kamata_render_menu kamata_career kamata_host_career kamata_host_replay kamata_host_title kamata_host_loading kamata_host_demo_plan kamata_host_cinematic kamata_host_sound kamata_flow kamata_ui kamata_view_adapter kamata_render_frontend kamata_render_texture_codec kamata_render_hud kamata_render_pacer kamata_render_frame_log kamata_view kamata_load kamata_assets kamata_host_settings kamata_host_disc_setup kamata_sim kamata_core kamata_render_present kamata_rhi)
target_link_libraries(kamata_host_race PRIVATE kamata_profile)
target_compile_definitions(kamata_host_race PRIVATE _CRT_SECURE_NO_WARNINGS)  # std::getenv for the disc path
kamata_sim_target(kamata_host_race)
kamata_warnings(kamata_host_race)
kamata_sanitize(kamata_host_race)

# The opening cinematic's 3D picture (D873): the city as a scene of the frontend and the cinematic's facts as the frontend's. No SDL, no device (the recorder that draws it is the live run's).
add_library(kamata_host_cinematic_scene STATIC cinematic_scene.cpp cinematic_character.cpp character_skin_data.cpp cinematic_cars.cpp cinematic_car_light.cpp cinematic_run.cpp)
target_include_directories(kamata_host_cinematic_scene PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_cinematic_scene PUBLIC kamata_host_race kamata_ui_cinematic kamata_render_frontend kamata_view kamata_assets kamata_sim kamata_core)
kamata_sim_target(kamata_host_cinematic_scene)
kamata_warnings(kamata_host_cinematic_scene)
kamata_sanitize(kamata_host_cinematic_scene)

# The windowed run's clock, with waits that wake when they should (Windows' high-resolution timer, the Mac's `nanosleep` and a short spin): its own small library so that its timing test links no SDL and no RHI.
if(KAMATA_PLATFORM_WINDOWS)
  add_library(kamata_host_precise_clock STATIC live/precise_clock.cpp)
else()
  add_library(kamata_host_precise_clock STATIC live/precise_clock_mac.cpp)
endif()
target_include_directories(kamata_host_precise_clock PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_precise_clock PUBLIC kamata_core)
kamata_warnings(kamata_host_precise_clock)
kamata_sanitize(kamata_host_precise_clock)

# The launch's check for a newer release and the updater (docs/status/update-check.md): the decisions with no network, window or file (version, tag, digest, whether to ask), the package's
# zip reader (miniz's inflate and CRC: libchdr's own copy, third_party/PROVENANCE.md) and the swap of the files. No SDL; the tests link each alone.
get_target_property(KAMATA_MINIZ_DIR miniz SOURCE_DIR)   # the copy libchdr builds (never a path of ours into local/deps)
add_library(kamata_host_update_check STATIC update_check.cpp)
target_include_directories(kamata_host_update_check PUBLIC ${CMAKE_SOURCE_DIR}/src)
kamata_warnings(kamata_host_update_check)
kamata_sanitize(kamata_host_update_check)

# The updater's package: the zip read from memory and the swap of the program's files beside the running one (host/update_zip.h, host/update_install.h). Files only, no network.
add_library(kamata_host_update_install STATIC update_zip.cpp update_install.cpp)
target_include_directories(kamata_host_update_install PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_include_directories(kamata_host_update_install PRIVATE ${KAMATA_MINIZ_DIR})
target_link_libraries(kamata_host_update_install PUBLIC kamata_host_update_check PRIVATE kamata_host_files miniz)
kamata_warnings(kamata_host_update_install)
kamata_sanitize(kamata_host_update_install)

# The addresses a download goes to (host/release_url.h): a URL cut into parts and the hosts GitHub's release downloads may use. Pure; the DLSS add-on and the updater share it.
add_library(kamata_host_release_url STATIC release_url.cpp)
target_include_directories(kamata_host_release_url PUBLIC ${CMAKE_SOURCE_DIR}/src)
kamata_warnings(kamata_host_release_url)
kamata_sanitize(kamata_host_release_url)

# The one HTTPS GET (with the redirects checked) and the SHA-256 of the program's two downloads, the DLSS add-on's and the updater's (host/live/https_get.h). WinHTTP and CNG on Windows; elsewhere it never answers.
add_library(kamata_host_https_get STATIC live/https_get.cpp)
target_include_directories(kamata_host_https_get PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_https_get PUBLIC kamata_host_release_url)
if(WIN32)
  target_link_libraries(kamata_host_https_get PRIVATE bcrypt winhttp)
endif()
kamata_warnings(kamata_host_https_get)
kamata_sanitize(kamata_host_https_get)

# The update check's two requests (the latest release's answer, the package): the tests link this and kamata_host_update_check, the real request only when KAMATA_UPDATE_NET_TEST=1.
add_library(kamata_host_update_fetch STATIC live/update_fetch.cpp)
target_include_directories(kamata_host_update_fetch PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_update_fetch PUBLIC kamata_host_update_check kamata_host_release_url kamata_host_https_get)
kamata_warnings(kamata_host_update_fetch)
kamata_sanitize(kamata_host_update_fetch)

# The DLSS add-on of the launcher (K9 AA2, host/live/dlss_addon.h): what asks for and fetches NVIDIA's DLSS files, with the checks that keep a wrong file out. WinTrust and DXGI, the shared HTTPS GET and SHA-256,
# and miniz's inflate. No SDL; its tests link it with a fake fetcher and no network.
if(WIN32)
  add_library(kamata_host_dlss_addon STATIC live/dlss_addon.cpp)
  target_include_directories(kamata_host_dlss_addon PUBLIC ${CMAKE_SOURCE_DIR}/src)
  target_include_directories(kamata_host_dlss_addon PRIVATE ${KAMATA_MINIZ_DIR})
  target_link_libraries(kamata_host_dlss_addon PUBLIC kamata_host_https_get)
  target_link_libraries(kamata_host_dlss_addon PRIVATE kamata_host_files miniz wintrust crypt32 dxgi)
  kamata_warnings(kamata_host_dlss_addon)
  kamata_sanitize(kamata_host_dlss_addon)
endif()

# The opening cinematic's pictures on the GPU (a recorder for the scene's ticks, the screen pass for the cards'): shared by the windowed run and `kamatatool cinematic-frame`.
add_library(kamata_host_cinematic_pictures STATIC live/cinematic_pictures.cpp live/character_skin_check.cpp)
target_include_directories(kamata_host_cinematic_pictures PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_cinematic_pictures PUBLIC kamata_host_cinematic_scene kamata_render_execute kamata_render_frame kamata_render_screen_pass kamata_render_frontend kamata_rhi kamata_core)
kamata_warnings(kamata_host_cinematic_pictures)
kamata_sanitize(kamata_host_cinematic_pictures)

if(KAMATA_BUILD_HOST)
  include(FetchContent)

  # SDL3 release-3.4.8, pinned by commit (third_party/PROVENANCE.md).
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
  # No SDL_gpu: the program draws through its own RHI (src/rhi) and calls nothing of SDL's GPU API. SDL's D3D12 GPU backend would otherwise sit in the exe as dead code that names
  # WinPixEventRuntime.dll and PIXBeginEventOnCommandList, which the release check (scripts/check_release_binary.py) forbids.
  set(SDL_GPU OFF CACHE BOOL "" FORCE)
  # SDL names its revision from `git describe` of the folder it sits in, so the same source built in a git checkout and in an exported source zip differ by that one string. The pinned commit names it instead.
  set(SDL_REVISION "SDL-3.4.8-d9d5536704d5" CACHE STRING "" FORCE)
  FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/archive/d9d5536704d585616d4db3c8ba3c4ff6fc2757e1.tar.gz
    URL_HASH SHA256=44b617821ea70cb6515a05f962d4133a5e32c1011c98a2f1daea01a187279a43
    # Sources are shared between build trees; binaries stay in each build tree.
    SOURCE_DIR ${CMAKE_SOURCE_DIR}/local/deps/sdl3-src
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(SDL3)

  # The windowed run (K3 G slice 2): the SDL window, the device, the swap chain and the loop the presenter paces. The only host code that sees SDL or the RHI (the layering
  # check: `src/host/live/` and `main.cpp`).
  # The files of both platforms. The platform's own are added below: Windows has the shell's dialogs, the console, DLSS and the update check (live/dll_search.cpp is in both: the DLL search itself does nothing off Windows); the Mac has SDL3's dialogs and the signal handlers (K13 phase 3).
  add_library(kamata_host_live STATIC live/window.cpp live/wine_detect.cpp live/device_support.cpp live/checking_sink.cpp live/screen_pictures.cpp live/mode_band_pictures.cpp live/sound_device.cpp live/user_data.cpp live/portable_launch.cpp live/crash_dump.cpp live/console_common.cpp live/dll_search.cpp live/failure_report.cpp live/problem_dialog.cpp live/relaunch.cpp live/live_run.cpp live/deterministic_run.cpp live/picture_file.cpp live/shot_range_sink.cpp live/flow_shot_pacer.cpp live/menu_shot_rig.cpp live/menus_shot.cpp live/results_shot.cpp live/turntable_shot.cpp live/menu_scene_painter.cpp live/pause_shot.cpp live/launch_splash.cpp live/cinematic_stage.cpp live/overlay_pictures.cpp)
  if(KAMATA_PLATFORM_WINDOWS)
    target_sources(kamata_host_live PRIVATE live/launch_dialogs.cpp live/dlss_launch.cpp live/progress_window.cpp live/console.cpp live/update_launch.cpp)
  else()
    target_sources(kamata_host_live PRIVATE live/launch_dialogs_mac.cpp live/console_mac.cpp live/crash_dump_mac.cpp live/update_launch_mac.cpp)
  endif()
  target_include_directories(kamata_host_live PUBLIC ${CMAKE_SOURCE_DIR}/src)
  target_link_libraries(kamata_host_live PUBLIC SDL3::SDL3-static kamata_host_precise_clock kamata_host_settings_menu kamata_ui_pc_settings kamata_host_race kamata_host_cinematic_pictures kamata_render_execute kamata_frame_log_sink kamata_render_frame kamata_render_logo_pass kamata_render_screen_pass kamata_render_hud kamata_render_present kamata_rhi kamata_host_disc_setup kamata_core)
  target_link_libraries(kamata_host_live PRIVATE kamata_profile)
  if(KAMATA_PLATFORM_WINDOWS)
    target_link_libraries(kamata_host_live PRIVATE kamata_host_dlss_addon kamata_host_update_check kamata_host_update_install kamata_host_update_fetch kamata_host_https_get kamata_host_files)
  endif()
  if(WIN32)
    target_link_libraries(kamata_host_live PRIVATE shell32 ole32 uuid comctl32 gdi32 dbghelp)   # the launch's dialogs and the known folders (host/live/launch_dialogs.h, user_data.h); the crash dump (host/live/crash_dump.h)
  endif()
  kamata_warnings(kamata_host_live)
  kamata_sanitize(kamata_host_live)

  if(KAMATA_PLATFORM_WINDOWS)
    # `kamata` is a windowed program: no terminal of its own (host/live/console.h). `kamata-console` is the same program built as a console one, for a prompt that must wait for it and read its exit code.
    # The manifest: the UTF-8 code page (live/kamata.manifest). The resources: the app icon (live/kamata.rc), which the launch window (live/launch_splash.h) also draws.
    # live/gpu_preference.cpp is in the executables themselves, not in a library: the drivers look for its exports in the exe's table, and a linker may drop an unreferenced object of a static library.
    add_executable(kamata WIN32 main.cpp live/delay_load_hook.cpp live/gpu_preference.cpp live/kamata.manifest live/kamata.rc)
    add_executable(kamata-console main.cpp live/delay_load_hook.cpp live/gpu_preference.cpp live/kamata.manifest live/kamata.rc)
    # The resource compiler's includes are not scanned by Ninja: without this a new version number left the exe's version resource at the old one (the 1.0.1 package refused it).
    set_source_files_properties(live/kamata.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/kamata_version.h)
    set(_kamata_exes kamata kamata-console)
  else()
    # The Mac has one program, a plain executable for now (the .app bundle is slice 13): a terminal program has a console already, so there is no `kamata-console`.
    add_executable(kamata main.cpp)
    set(_kamata_exes kamata)
  endif()
  foreach(_kamata_exe ${_kamata_exes})
    target_link_libraries(${_kamata_exe} PRIVATE SDL3::SDL3-static kamata_host_live kamata_host_race)
    kamata_warnings(${_kamata_exe})
    if(KAMATA_PLATFORM_WINDOWS)
      kamata_delay_load_nonknown(${_kamata_exe})   # the DLL search (K10 review N3, host/live/dll_search.h)
    endif()
    # The race loop builds frames whose facts and streams are some 190 KB each, a split frame (K6 H1a) one more level deep: a sanitised build's larger frames overflow the default 1 MB (msvc-asan, 2026-11-13).
    kamata_large_stack(${_kamata_exe})
    # The release program makes a PDB that is kept for reading crash dumps and never shipped (scripts/package_release.py copies it to local/release/symbols): /DEBUG with /OPT:REF /OPT:ICF so that the exe stays the size it was.
    if(MSVC)
      target_link_options(${_kamata_exe} PRIVATE "$<$<CONFIG:Release>:/DEBUG>" "$<$<CONFIG:Release>:/OPT:REF>" "$<$<CONFIG:Release>:/OPT:ICF>")
    endif()
    kamata_sanitize(${_kamata_exe})
  endforeach()
  # The test `host_console_log_file`'s launcher: starts `kamata` as a shortcut does (no handles, no terminal). Here, not in tests/: it needs the Windows headers (the layering rule).
  if(WIN32)
    add_executable(kamata_console_launch_check live/console_launch_check.cpp)
    kamata_warnings(kamata_console_launch_check)
    kamata_sanitize(kamata_console_launch_check)
    # The test `host_crash_dump`'s program (K10 H1): crashes twice on purpose with the program's crash handlers installed and looks for the minidump beside the log.
    add_executable(kamata_crash_dump_check live/crash_dump_check.cpp)
    target_link_libraries(kamata_crash_dump_check PRIVATE kamata_host_live)
    kamata_delay_load_nonknown(kamata_crash_dump_check)   # its crash reaches DbgHelp as the shipped program's does
    kamata_warnings(kamata_crash_dump_check)
    kamata_sanitize(kamata_crash_dump_check)
  endif()
endif()

# The "Now Loading" screen as a screen of the flow (D804): the adapter between `flow::Screen` and `ui::LoadingScreen`. No SDL, no device.
add_library(kamata_host_loading STATIC loading_flow_screen.cpp)
target_include_directories(kamata_host_loading PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_loading PUBLIC kamata_flow kamata_ui_loading kamata_host_demo_plan kamata_view kamata_core)
kamata_sim_target(kamata_host_loading)
kamata_warnings(kamata_host_loading)
kamata_sanitize(kamata_host_loading)

# What one demo of the attract loop is (D810): the selector's pick and the rules that make its start words and its wait. No SDL, no device.
add_library(kamata_host_demo_plan STATIC demo_plan.cpp)
target_include_directories(kamata_host_demo_plan PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_demo_plan PUBLIC kamata_sim kamata_ui_loading kamata_core)
kamata_sim_target(kamata_host_demo_plan)
kamata_warnings(kamata_host_demo_plan)
kamata_sanitize(kamata_host_demo_plan)

# The careers' file, its store and the game-file import and export (K8 C1b, docs/K8_PLAN.md 3.3 decisions 6 to 8): standard file output through host/file_bytes, no SDL, no device.
add_library(kamata_host_career STATIC career_file.cpp file_save_store.cpp card_export.cpp career_presets.cpp)
target_include_directories(kamata_host_career PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_host_career PUBLIC kamata_career kamata_host_files kamata_core)
kamata_sim_target(kamata_host_career)
kamata_warnings(kamata_host_career)
kamata_sanitize(kamata_host_career)
