# Disc-free tests. Each is one kamata_add_test() (cmake/KamataCompilerRules.cmake): an executable under the
# simulation's rules (plan, section 6.1) with the project's warnings and sanitiser, run by ctest with no arguments.

# ctest runs in parallel (scripts\build.cmd sets CTEST_PARALLEL_LEVEL). What may not overlap another test is declared by label, for this directory's tests and, deferred,
# for every test added later in it: `timing` runs alone (RUN_SERIAL: a load on the PC would spoil the figure), `gpu` shares the one device (RESOURCE_LOCK gpu).
function(kamata_declare_parallel_rules)
  get_property(_tests DIRECTORY PROPERTY TESTS)
  foreach(_t IN LISTS _tests)
    get_test_property(${_t} LABELS _labels)
    if("timing" IN_LIST _labels)
      set_tests_properties(${_t} PROPERTIES RUN_SERIAL TRUE)
    endif()
    if("gpu" IN_LIST _labels)
      set_tests_properties(${_t} PROPERTIES RESOURCE_LOCK gpu)
    endif()
    # The host's race tests ask for eight cores because they load on eight threads. Under ASan they are 5 to 10 times slower and wait on their own loads, so four cores are reserved
    # for each (four run at once on 16 cores instead of two). The load threads stay eight: no test asserts the thread count, only the reservation changes.
    if(KAMATA_SANITIZE AND _t MATCHES "^host_")
      get_test_property(${_t} PROCESSORS _processors)
      if(_processors EQUAL 8)
        set_tests_properties(${_t} PROPERTIES PROCESSORS 4)
      endif()
    endif()
  endforeach()
endfunction()
cmake_language(DEFER CALL kamata_declare_parallel_rules)
# Tier and area labels for every test of every directory (tests/TestTiers.cmake; selected by scripts/select_tests.py).
include(${CMAKE_CURRENT_SOURCE_DIR}/TestTiers.cmake)
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL kamata_declare_test_tiers)
# The disc scripts run fewer passes under ASan (one source, one thread count): the release presets cover the equality, ASan looks for memory errors.
set(_sanitized_flag -DSANITIZED=$<BOOL:${KAMATA_SANITIZE}>)

# The core and RHI checks of test_main.cpp (hash, free list, layout, error) and the contraction probe. The default x64 target has no
# fused multiply-add, so the probe built there would pass whatever the rule flags say: the probe is built for AVX2 (which has FMA),
# test-only, so a missing contraction rule fails here. (The plain-x64 copy, `unit`, ran the same checks and could not fail on the
# probe: removed by the test review of 2026-11-24.)
add_library(kamata_sim_avx2 STATIC ${CMAKE_CURRENT_SOURCE_DIR}/fp_probe.cpp)
target_include_directories(kamata_sim_avx2 PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_options(kamata_sim_avx2 PRIVATE ${KAMATA_FMA_PROBE_FLAGS})
kamata_sim_target(kamata_sim_avx2)
kamata_warnings(kamata_sim_avx2)
kamata_sanitize(kamata_sim_avx2)
kamata_add_test(unit_avx2_fma kamata_tests_avx2 SOURCES test_main.cpp LIBS kamata_core kamata_sim_avx2 kamata_rhi)

# The replay file: layout, refusals and compatibility (docs/formats/REPLAY.md).
kamata_add_test(replay_unit kamata_replay_tests SOURCES replay_test.cpp LIBS kamata_core)
kamata_add_test(core_lookup_hash_unit kamata_core_lookup_hash_tests SOURCES core_lookup_hash_test.cpp LIBS kamata_core)

# The PC settings menu's drawing layer (S0, docs/status/settings/s0.md): the calls it appends over made-up fonts, and, over the user's disc, which characters the game's fonts draw and the pixel hash of a mock page drawn
# through the menus' picture path (skipped, exit 77, without the disc or an adapter). Named menu_* for the menus' test area.
kamata_add_test(ui_pc_settings_unit kamata_ui_pc_settings_tests SOURCES ui_pc_settings_test.cpp LIBS kamata_core kamata_view kamata_ui_pc_settings)
add_test(NAME menu_settings_check_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/menu_settings_check_disc_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/settings_check_disc.cmake)
set_tests_properties(menu_settings_check_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "disc;gpu")
# The kamatatool command line over replay files written by the unit test, and over the oracle importer's inputs.
add_test(NAME kamatatool_cli
  COMMAND ${CMAKE_COMMAND}
          -DREPLAY_TESTS=$<TARGET_FILE:kamata_replay_tests> -DTOOL=$<TARGET_FILE:kamatatool>
          -DORACLE_TESTS=$<TARGET_FILE:kamata_oracle_import_tests>
          -DWORK=${CMAKE_CURRENT_BINARY_DIR}/kamatatool_cli_tmp
          -P ${CMAKE_CURRENT_SOURCE_DIR}/kamatatool_cli.cmake)

kamata_add_test(byte_io_unit kamata_byte_io_tests SOURCES byte_io_test.cpp LIBS kamata_core)

# The assets layer: the compression and the table of R5.ALL, the release table, paths and the split by fixed index; then the file systems
# (ISO 9660, folders, layers of mods), the archive and the refusals of the CHD reader, all over data made by the tests.
kamata_add_test(assets_formats_unit kamata_assets_formats_tests SOURCES assets_formats_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_files_unit kamata_assets_files_tests SOURCES assets_files_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_geometry_unit kamata_assets_geometry_tests SOURCES assets_geometry_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_course_unit kamata_assets_course_tests SOURCES assets_course_test.cpp LIBS kamata_core kamata_assets)
# The course side of the renderer's assets over data made here: the texture chain's DMA wrapper, the textures and mip levels read from the memory it composes, the visibility lists, the props file, the redraw texture, the texels draws sample (K3 R2a).
kamata_add_test(assets_course_assets_unit kamata_assets_course_assets_tests SOURCES assets_course_assets_test.cpp LIBS kamata_core kamata_assets)

# The loader: the executable's image (an ELF file made here, with its refusals) and the tables read from it, each word at its own address (src/load, docs/formats/EXECUTABLE.md).
kamata_add_test(load_unit kamata_load_tests SOURCES load_test.cpp LIBS kamata_core kamata_assets kamata_load)
# The course loader over a pack and an executable made here: the direction choice, the ring, group 2's shift and the refusals (src/load/course_load.h).
kamata_add_test(load_course_unit kamata_load_course_tests SOURCES load_course_test.cpp LIBS kamata_core kamata_assets kamata_load)
# The loader over the user's disc: every course group in both directions, and the tables of the modes the recordings do not run (KAMATA_DISC_FOLDER or
# KAMATA_DISC_CHD; skipped, never passed, without one).
add_executable(kamata_load_disc_tests load_disc_test.cpp)
target_link_libraries(kamata_load_disc_tests PRIVATE kamata_core kamata_assets kamata_load)
target_include_directories(kamata_load_disc_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
target_compile_definitions(kamata_load_disc_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
kamata_sim_target(kamata_load_disc_tests)
kamata_warnings(kamata_load_disc_tests)
kamata_sanitize(kamata_load_disc_tests)
add_test(NAME load_disc COMMAND kamata_load_disc_tests)
set_tests_properties(load_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
# The scenery objects' data over the user's disc (docs/behaviour/scenery-objects.md): the 28 tables of events, and every course in both directions loading its events, skeletons and animations.
add_executable(kamata_scenery_disc_tests scenery_disc_test.cpp)
target_link_libraries(kamata_scenery_disc_tests PRIVATE kamata_core kamata_assets kamata_load)
target_include_directories(kamata_scenery_disc_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
target_compile_definitions(kamata_scenery_disc_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
kamata_sim_target(kamata_scenery_disc_tests)
kamata_warnings(kamata_scenery_disc_tests)
kamata_sanitize(kamata_scenery_disc_tests)
add_test(NAME scenery_disc COMMAND kamata_scenery_disc_tests)
set_tests_properties(scenery_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
# The race-start flyover of every course in both directions over the user's disc: the camera stage through every counter of every camera path, the shake's shots included (playtest 5: F6).
add_executable(kamata_flyover_courses_disc_tests flyover_courses_disc_test.cpp)
target_link_libraries(kamata_flyover_courses_disc_tests PRIVATE kamata_core kamata_assets kamata_load kamata_sim)
target_include_directories(kamata_flyover_courses_disc_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
target_compile_definitions(kamata_flyover_courses_disc_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
kamata_sim_target(kamata_flyover_courses_disc_tests)
kamata_warnings(kamata_flyover_courses_disc_tests)
kamata_sanitize(kamata_flyover_courses_disc_tests)
add_test(NAME flyover_courses_disc COMMAND kamata_flyover_courses_disc_tests)
set_tests_properties(flyover_courses_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)

# The disc tests run kamatatool over the user's own disc (KAMATA_DISC_FOLDER and KAMATA_DISC_CHD, set in the environment): the
# survey counts of R5.ALL, and the folder and the CHD holding the same bytes. Skipped, never passed, when neither is set.
add_test(NAME assets_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DPASSES=main -P ${CMAKE_CURRENT_SOURCE_DIR}/disc_tests.cmake)
set_tests_properties(assets_disc PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 600 LABELS disc PROCESSORS 4)  # PROCESSORS: the threads of the heaviest pass, so that ctest leaves them room
# The passes assets_disc leaves out (the other thread count, the CHD, folder against CHD): gate only, by the name's _equality; not under ASan (ASan looks for memory errors, the main pass reaches the same code).
if(NOT KAMATA_SANITIZE)
  add_test(NAME assets_disc_equality COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DPASSES=equality -P ${CMAKE_CURRENT_SOURCE_DIR}/disc_tests.cmake)
  set_tests_properties(assets_disc_equality PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 600 LABELS disc PROCESSORS 4)
endif()

# The texture path of the assets layer against the owner's stored oracle table: every (context, TEX0) pair decoded from its chains
# equals the stored hashes. Needs KAMATA_K2_ORACLE in the environment (game-derived files under local/); skipped, never passed, without it.
kamata_add_test(assets_texture_unit kamata_assets_texture_tests SOURCES assets_texture_test.cpp LIBS kamata_core kamata_assets)
# The image memory's bulk reads, row writes and rectangle fills against the per-pixel reference, in all six modes (K8 load speed).
kamata_add_test(assets_gs_bulk_unit kamata_assets_gs_bulk_tests SOURCES assets_gs_bulk_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_reflection_unit kamata_assets_reflection_tests SOURCES assets_reflection_test.cpp LIBS kamata_core kamata_assets)
target_include_directories(kamata_assets_reflection_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
kamata_add_test(start_signal_unit kamata_start_signal_tests SOURCES start_signal_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(animated_props_unit kamata_animated_props_tests SOURCES animated_props_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(pause_choice_unit kamata_pause_choice_tests SOURCES pause_choice_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(load_intro_path_unit kamata_load_intro_path_tests SOURCES load_intro_path_test.cpp LIBS kamata_core kamata_sim kamata_assets kamata_load)
kamata_add_test(intro_camera_unit kamata_intro_camera_tests SOURCES intro_camera_test.cpp LIBS kamata_core kamata_sim)

# The demo camera's pieces and stage on hand-worked values (src/sim/demo_camera*).
kamata_add_test(demo_camera_unit kamata_demo_camera_tests SOURCES demo_camera_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(demo_clock_unit kamata_demo_clock_tests SOURCES demo_clock_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(demo_selector_unit kamata_demo_selector_tests SOURCES demo_selector_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(intro_clock_unit kamata_intro_clock_tests SOURCES intro_clock_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(assets_effect_words_unit kamata_assets_effect_words_tests SOURCES assets_effect_words_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_prop_placements_unit kamata_assets_prop_placements_tests SOURCES assets_prop_placements_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_sound_sample_unit kamata_assets_sound_sample_tests SOURCES assets_sound_sample_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_sound_bank_unit kamata_assets_sound_bank_tests SOURCES assets_sound_bank_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_sound_stream_unit kamata_assets_sound_stream_tests SOURCES assets_sound_stream_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_dj_package_unit kamata_assets_dj_package_tests SOURCES assets_dj_package_test.cpp LIBS kamata_core kamata_assets)   # the music player's DJ package head
# The sound driver's reverb tables (RSPU2DRV.IRX): over made-up bytes, and over the disc (modes 2 and 3 as the game sets them; skipped, exit 77, without KAMATA_DISC_FOLDER).
kamata_add_test(assets_reverb_modes_unit kamata_assets_reverb_modes_tests SOURCES assets_reverb_modes_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(host_sound_reverb_modes_disc kamata_host_sound_reverb_modes_disc_tests SOURCES host_sound_reverb_modes_disc_test.cpp LIBS kamata_core kamata_assets kamata_host_sound)
set_tests_properties(host_sound_reverb_modes_disc PROPERTIES SKIP_RETURN_CODE 77 LABELS disc)
kamata_add_test(assets_sound_engine_table_unit kamata_assets_sound_engine_table_tests SOURCES assets_sound_engine_table_test.cpp LIBS kamata_core kamata_assets)
# The mixer (src/audio): pitch, loop, one-shot end, envelope lengths, levels, the voice read-back and the output hash, over made-up samples (K4 M1).
kamata_add_test(audio_mixer_unit kamata_audio_mixer_tests SOURCES audio_mixer_test.cpp LIBS kamata_core kamata_assets kamata_audio)
# The reverb and the stream player of the mixer (K4 M2): the impulse response, the rooms, the sends and depths per half; a stream pulled block by block, its pitch, pair, end and read-back.
kamata_add_test(audio_reverb_unit kamata_audio_reverb_tests SOURCES audio_reverb_test.cpp LIBS kamata_core kamata_assets kamata_audio)
kamata_add_test(audio_stream_unit kamata_audio_stream_tests SOURCES audio_stream_test.cpp LIBS kamata_core kamata_assets kamata_audio)
# The host's sound (K4 H): the adapter from the simulation's sound events to the mixer's commands, and the sound of a race (the script's hash, the report, the ring to the device).
kamata_add_test(host_sound_adapter_unit kamata_host_sound_adapter_tests SOURCES host_sound_adapter_test.cpp LIBS kamata_host_sound)
# The streams' half of the adapter alone: the stream voices, the slots, the music's go, pair, loop and stop, the report and the pages.
kamata_add_test(host_sound_streams_unit kamata_host_sound_streams_tests SOURCES host_sound_streams_test.cpp LIBS kamata_host_sound)
kamata_add_test(host_race_sound_unit kamata_host_race_sound_tests SOURCES host_race_sound_test.cpp LIBS kamata_host_sound)
# The sound of the screens before the race (D886): the cinematic's three stream events in their ticks, the music's start and stop in the mixer, the blocks into a lent ring, the levels.
kamata_add_test(host_flow_sound_unit kamata_host_flow_sound_tests SOURCES host_flow_sound_test.cpp LIBS kamata_core kamata_flow kamata_ui_cinematic kamata_view kamata_host_cinematic kamata_host_race kamata_host_sound)
kamata_add_test(host_audio_ring_unit kamata_host_audio_ring_tests SOURCES host_audio_ring_test.cpp LIBS kamata_host_sound)
# The sound assets: the cache, and over the disc (KAMATA_DISC_FOLDER; skipped, never passed, without it) the bank, the entry with no samples and the entry that is not there.
kamata_add_test(host_sound_assets_unit kamata_host_sound_assets_tests SOURCES host_sound_assets_test.cpp LIBS kamata_host_sound)
set_tests_properties(host_sound_assets_unit PROPERTIES SKIP_RETURN_CODE 77 LABELS disc)
# The text script of kamatatool sound-render: a valid script, the defaults and every refusal (tools/kamatatool/commands/sound_script.cpp).
kamata_add_test(tool_sound_script_unit kamata_tool_sound_script_tests SOURCES tool_sound_script_test.cpp ${CMAKE_SOURCE_DIR}/tools/kamatatool/commands/sound_script.cpp LIBS kamata_core kamata_assets kamata_audio INCLUDES ${CMAKE_SOURCE_DIR}/tools/kamatatool)
# PresentMon's capture merged into a frame log (tools/kamatatool/commands/presentmon_merge.cpp; D157): made-up captures, no PresentMon and no display.
kamata_add_test(tool_presentmon_merge_unit kamata_tool_presentmon_merge_tests SOURCES tool_presentmon_merge_test.cpp ${CMAKE_SOURCE_DIR}/tools/kamatatool/commands/presentmon_merge.cpp LIBS kamata_render_frame_log kamata_core INCLUDES ${CMAKE_SOURCE_DIR}/tools/kamatatool)
# The V6 measure (tools/kamatatool/commands/audio_compare.cpp) and the WAV reader, over made-up signals: a known lag, a known step in level, a band-limited tone, the tick maps.
kamata_add_test(tool_audio_compare_unit kamata_tool_audio_compare_tests SOURCES tool_audio_compare_test.cpp ${CMAKE_SOURCE_DIR}/tools/kamatatool/commands/audio_compare.cpp LIBS kamata_core INCLUDES ${CMAKE_SOURCE_DIR}/tools/kamatatool)
kamata_add_test(assets_camera_path_unit kamata_assets_camera_path_tests SOURCES assets_camera_path_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(ui_logo_unit kamata_ui_logo_tests SOURCES ui_logo_test.cpp LIBS kamata_core kamata_view kamata_ui)
kamata_add_test(ui_title_unit kamata_ui_title_tests SOURCES ui_title_test.cpp LIBS kamata_core kamata_view kamata_ui_title)
# K8 contract K2: the menus' frame of primitive calls as plain data (equality, hash, order).
kamata_add_test(view_menu_calls_unit kamata_view_menu_calls_tests SOURCES view_menu_calls_test.cpp LIBS kamata_core kamata_view)
kamata_add_test(host_race_load_hooks_unit kamata_host_race_load_hooks_tests SOURCES host_race_load_hooks_test.cpp LIBS kamata_host_race)
kamata_add_test(host_menu_scene_facts_unit kamata_host_menu_scene_facts_tests SOURCES host_menu_scene_facts_test.cpp LIBS kamata_host_race)
# K8 menus V5: the options menu's deferred picture files count as resident only while a sending page runs (host/menu_layers.h residentFiles, sendsDeferred).
kamata_add_test(host_menu_residency_unit kamata_host_menu_residency_tests SOURCES host_menu_residency_test.cpp LIBS kamata_host_race)
# K8 G2: the garage's car loads wait for the scene's car set (host/menu_car_gate.h): the services' answer with no gate, a waiting, ready and unavailable gate, and another site.
kamata_add_test(host_menu_car_gate_unit kamata_host_menu_car_gate_tests SOURCES host_menu_car_gate_test.cpp LIBS kamata_host_race)
# K8, the ending (docs/status/k8/ending.md 5): the late picture fill (host/ending_picture_fill.h) over a made-up pack: a slot's sheet is written when its section changes and not when it stays.
kamata_add_test(host_ending_picture_fill_unit kamata_host_ending_picture_fill_tests SOURCES host_ending_picture_fill_test.cpp LIBS kamata_host_race)
# The host's environment variables (KAMATA_CHARACTER_SKIN, KAMATA_DEBUG_CAMERA_CYCLE: parsed once, a bad value refused) and the room bound of the menus' floor (D2000, B-1).
kamata_add_test(host_environment_unit kamata_host_environment_tests SOURCES host_environment_test.cpp LIBS kamata_host_race)
kamata_add_test(ui_loading_unit kamata_ui_loading_tests SOURCES ui_loading_test.cpp LIBS kamata_core kamata_view kamata_ui_loading)
kamata_add_test(assets_logo_words_unit kamata_assets_logo_words_tests SOURCES assets_logo_words_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_title_words_unit kamata_assets_title_words_tests SOURCES assets_title_words_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_title_art_unit kamata_assets_title_art_tests SOURCES assets_title_art_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_loading_art_unit kamata_assets_loading_art_tests SOURCES assets_loading_art_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_logo_file_unit kamata_assets_logo_file_tests SOURCES assets_logo_file_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_camera_path_selector_unit kamata_assets_camera_path_selector_tests SOURCES assets_camera_path_selector_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_render_assets_unit kamata_assets_render_assets_tests SOURCES assets_render_assets_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_car_paint_unit kamata_assets_car_paint_tests SOURCES assets_car_paint_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_record_initialiser_unit kamata_assets_record_initialiser_tests SOURCES assets_record_initialiser_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_car_extra_hinges_unit kamata_assets_car_extra_hinges_tests SOURCES assets_car_extra_hinges_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_vs_camera_rows_unit kamata_assets_vs_camera_rows_tests SOURCES assets_vs_camera_rows_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_car_lod_chains_unit kamata_assets_car_lod_chains_tests SOURCES assets_car_lod_chains_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_hud_unit kamata_assets_hud_tests SOURCES assets_hud_test.cpp LIBS kamata_core kamata_assets)
# The menus' readers over made-up data (docs/formats/MENU_ART.md).
kamata_add_test(assets_menu_unit kamata_assets_menu_tests SOURCES assets_menu_test.cpp LIBS kamata_core kamata_assets)
# What the menus keep as data over the user's disc: skipped, never passed, without the disc; with KAMATA_MENU_TRACES it checks the colour table against walk W1's trace.
add_test(NAME assets_menu_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -P ${CMAKE_CURRENT_SOURCE_DIR}/menu_art_disc_tests.cmake)
set_tests_properties(assets_menu_disc PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 300 LABELS disc)   # two menu-art passes with the traces set: 152 s measured 2026-11-19 (120 s timed out)
# K8 U6: the product's inline label reader against the menus' test module's interpreter, over every function a screen names a label of (outside tests/menu: the test module may not use the product's readers).
add_executable(kamata_menu_labels_crosscheck menu_labels_crosscheck_test.cpp menu/exe_image.cpp)
target_include_directories(kamata_menu_labels_crosscheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(kamata_menu_labels_crosscheck PRIVATE kamata_core kamata_view kamata_ui_menus kamata_assets)
target_compile_definitions(kamata_menu_labels_crosscheck PRIVATE _CRT_SECURE_NO_WARNINGS)
kamata_warnings(kamata_menu_labels_crosscheck)
kamata_sanitize(kamata_menu_labels_crosscheck)
add_test(NAME assets_menu_labels_disc COMMAND kamata_menu_labels_crosscheck)
set_tests_properties(assets_menu_labels_disc PROPERTIES SKIP_RETURN_CODE 77 LABELS disc)
# The menus' 3D letters (docs/formats/MENU_LETTERS.md): the reader over made-up packs, and over the user's disc the three glyph packs, the advance tables and the name entry's title laid out
# against the stock frame's extent (skipped, 77, without KAMATA_DISC_FOLDER or KAMATA_DISC_CHD).
kamata_add_test(assets_menu_letters_unit kamata_assets_menu_letters_tests SOURCES assets_menu_letters_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_menu_letters_disc kamata_assets_menu_letters_disc_tests SOURCES assets_menu_letters_disc_test.cpp LIBS kamata_core kamata_assets)
set_tests_properties(assets_menu_letters_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS disc)
# The opening's pictures (docs/formats/MENU_INTRO.md): the expander over made-up bytes, and the pack over the user's disc (skipped, 77, without it).
kamata_add_test(assets_menu_intro_unit kamata_assets_menu_intro_tests SOURCES assets_menu_intro_test.cpp LIBS kamata_core kamata_assets)
# The ending's picture readers over made-up data (K8, docs/status/k8/ending.md): a chain without the expansion, packed, each rectangle on its own sheet, a font's grid cut from a texture.
kamata_add_test(assets_ending_pictures_unit kamata_assets_ending_pictures_tests SOURCES assets_ending_pictures_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_menu_intro_disc kamata_assets_menu_intro_disc_tests SOURCES assets_menu_intro_disc_test.cpp LIBS kamata_core kamata_assets)
set_tests_properties(assets_menu_intro_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS disc)
# The car select's engines (K8 R1 part 4, docs/formats/MENU_ENGINE.md): the lift's header refusals over made-up bytes, and over the disc the four engines' parts, ranges and pictures (skipped, 77, without the disc).
kamata_add_test(assets_menu_engine_unit kamata_assets_menu_engine_tests SOURCES assets_menu_engine_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_menu_engine_disc kamata_assets_menu_engine_disc_tests SOURCES assets_menu_engine_disc_test.cpp LIBS kamata_core kamata_assets)
set_tests_properties(assets_menu_engine_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
kamata_add_test(assets_car_wheel_type_disc kamata_assets_car_wheel_type_disc_tests SOURCES assets_car_wheel_type_disc_test.cpp LIBS kamata_core kamata_assets)   # issue #29: the wheel type's bundle
set_tests_properties(assets_car_wheel_type_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
kamata_add_test(assets_course_sun_disc kamata_assets_course_sun_disc_tests SOURCES assets_course_sun_disc_test.cpp LIBS kamata_core kamata_assets)
set_tests_properties(assets_course_sun_disc PROPERTIES SKIP_RETURN_CODE 77 LABELS disc)
kamata_add_test(assets_turntable_path_unit kamata_assets_turntable_path_tests SOURCES assets_turntable_path_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_turntable_path_disc kamata_assets_turntable_path_disc_tests SOURCES assets_turntable_path_disc_test.cpp LIBS kamata_core kamata_assets)
set_tests_properties(assets_turntable_path_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS disc)
# The HUD's files and sprites over the user's disc (docs/formats/HUD.md): skipped, never passed, without the disc.
add_test(NAME assets_hud_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -P ${CMAKE_CURRENT_SOURCE_DIR}/hud_disc_tests.cmake)
set_tests_properties(assets_hud_disc PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 300 LABELS disc)   # its CHD pass is part of assets_disc_equality
add_executable(kamata_assets_texture_oracle_tests assets_texture_oracle_test.cpp)
target_link_libraries(kamata_assets_texture_oracle_tests PRIVATE kamata_core kamata_assets)
target_include_directories(kamata_assets_texture_oracle_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
kamata_sim_target(kamata_assets_texture_oracle_tests)
kamata_warnings(kamata_assets_texture_oracle_tests)
kamata_sanitize(kamata_assets_texture_oracle_tests)
add_test(NAME assets_texture_oracle COMMAND ${CMAKE_COMMAND} -DTEST=$<TARGET_FILE:kamata_assets_texture_oracle_tests> -P ${CMAKE_CURRENT_SOURCE_DIR}/texture_oracle.cmake)
set_tests_properties(assets_texture_oracle PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 600 LABELS disc)   # one process: the repeated decodes on one, two and three threads too

# The geometry tests run kamatatool over the user's disc (KAMATA_DISC_FOLDER and/or KAMATA_DISC_CHD): every course and car model lifted,
# counted and hashed, the same on one thread and on eight, from the folder and from the CHD; and, with KAMATA_ORACLE_LOADS set to the
# folder of the oracle's post-load images, the images lifted as the loader left them and compared with the disc. Skipped when no disc is set.
add_test(NAME assets_geometry_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DPASSES=main -P ${CMAKE_CURRENT_SOURCE_DIR}/geometry_tests.cmake)
set_tests_properties(assets_geometry_disc PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 600 LABELS disc PROCESSORS 8)
if(NOT KAMATA_SANITIZE)  # the one-thread and CHD surveys: gate only, not under ASan
  add_test(NAME assets_geometry_disc_equality COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DPASSES=equality -P ${CMAKE_CURRENT_SOURCE_DIR}/geometry_tests.cmake)
  set_tests_properties(assets_geometry_disc_equality PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 600 LABELS disc PROCESSORS 8)
endif()

# The course side of the renderer's assets over the user's own disc (K3 R2a): textures, visibility lists, props, with the digests of BASELINES.md.
add_test(NAME assets_course_assets_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DPASSES=main -P ${CMAKE_CURRENT_SOURCE_DIR}/course_assets_tests.cmake)
set_tests_properties(assets_course_assets_disc PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 900 LABELS disc PROCESSORS 8)
if(NOT KAMATA_SANITIZE)  # the one-thread and CHD passes: gate only, not under ASan
  add_test(NAME assets_course_assets_disc_equality COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DPASSES=equality -P ${CMAKE_CURRENT_SOURCE_DIR}/course_assets_tests.cmake)
  set_tests_properties(assets_course_assets_disc_equality PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 900 LABELS disc PROCESSORS 8)
endif()

# The game's maths as plain functions, one executable (vec4_unit; the test review of 2026-11-24 merged seven processes, each file is a suite, tests/suite_runner.h):
#  - the vector and angle helpers (src/core/vec4.h, angle.h);
#  - the C library arctangent in single precision: atanf, atan2f and its core (src/core/atan.h);
#  - the saturating truncation and the table arctangent (src/core/convert.h, atan_table.h);
#  - the game's own sine, cosine, reduction and rotation matrices (src/core/trig.h, rotation.h);
#  - the sign copy, power-of-two scaling and round down, and the long reduction by pi/2 (src/core/math_library.h, long_reduction.h);
#  - the square root and the library's error convention (src/core/square_root.h);
#  - the small physics and control kernels of src/sim/kernels.h.
kamata_add_test(vec4_unit kamata_core_maths_tests SOURCES core_maths_units_main.cpp vec4_test.cpp atan_test.cpp atan_table_test.cpp trig_test.cpp long_reduction_test.cpp
  square_root_test.cpp kernels_test.cpp LIBS kamata_core kamata_sim)

# The small functions of the race set-up: the seed of the second stream, the start of the world record and of the demo, the race clock, the clutches (src/sim/race_setup.h).
kamata_add_test(race_setup_unit kamata_race_setup_tests SOURCES race_setup_test.cpp LIBS kamata_core kamata_sim)

# The car build: the geometry, the physics, the specification refs, the SimData records (src/sim/car_build.h, car_physics.h, sim_data.h).
kamata_add_test(car_build_unit kamata_car_build_tests SOURCES car_build_test.cpp LIBS kamata_core kamata_sim)

# The cars' colour table of the lamp blocks and the wheels' camber and aim (src/sim/lamp_table.h, wheel_aim.h).
kamata_add_test(lamp_aim_unit kamata_lamp_aim_tests SOURCES lamp_aim_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(shadow_frame_unit kamata_shadow_frame_tests SOURCES shadow_frame_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(mirror_view_unit kamata_mirror_view_tests SOURCES mirror_view_test.cpp LIBS kamata_core kamata_sim)

# The placement of the cars on the grid and the line-up (src/sim/car_placement.h, line_up.h).
kamata_add_test(car_placement_unit kamata_car_placement_tests SOURCES car_placement_test.cpp LIBS kamata_core kamata_sim)

# The set-up: the plan of the computer-driven cars, the time limit, the creation of a player's and of a computer-driven car, the refusals (src/sim/computer_plan.h, car_creation.h, setup.h).
kamata_add_test(setup_unit kamata_setup_tests SOURCES setup_test.cpp LIBS kamata_core kamata_sim)
# The race's rules (K3 S2): the lap and section, the lap times, the flow and the recording's mode (src/sim/checkpoint_stage.h, lap_times_stage.h, race_flow_stage.h).
kamata_add_test(rules_unit kamata_rules_tests SOURCES rules_test.cpp LIBS kamata_core kamata_sim)
# The game's replay (K6 M3a): the tape, the restore, the playback's pad words and the handler's phase (src/sim/replay_tape.h, replay_flow_stage.h, replay_step.h).
kamata_add_test(replay_step_unit kamata_replay_step_tests SOURCES replay_step_test.cpp LIBS kamata_core kamata_sim)
# The pause's counter table is the oracle's trace (docs/research, not in the public source export): without it the pause tests are not registered.
if(EXISTS "${CMAKE_SOURCE_DIR}/docs/research/k5-pause-trace.tsv")
  kamata_add_test(race_pause_unit kamata_race_pause_tests SOURCES race_pause_test.cpp LIBS kamata_core kamata_sim)
  target_compile_definitions(kamata_race_pause_tests PRIVATE KAMATA_K5_PAUSE_TABLE="${CMAKE_SOURCE_DIR}/docs/research/k5-pause-trace.tsv")
endif()

# The HUD driver (K3 R5): the numbers and signs of the race frame, as calls (src/sim/hud_driver.h).
kamata_add_test(hud_driver_unit kamata_hud_driver_tests SOURCES hud_driver_test.cpp LIBS kamata_core kamata_sim)

# The start countdown's sounds (K4 Q6): the clock and the four requests (src/sim/start_countdown_sound.h).
kamata_add_test(start_countdown_sound_unit kamata_start_countdown_sound_tests SOURCES start_countdown_sound_test.cpp LIBS kamata_core kamata_sim)

# The bound update tree and the course data it reads (src/sim/bound_tree.h, course_data.h).
kamata_add_test(bound_tree_unit kamata_bound_tree_tests SOURCES bound_tree_test.cpp LIBS kamata_core kamata_sim)

# The per-car kernels: steering, over-rev countdown, pad feedback and source, engine, gearbox, course point (src/sim).
kamata_add_test(car_unit kamata_car_tests SOURCES car_test.cpp LIBS kamata_core kamata_sim)
# The forces on a car's body: slipstream and catch-up, drag and rolling resistance, the landing state, the torque (src/sim).
kamata_add_test(car_forces_unit kamata_car_forces_tests SOURCES car_forces_test.cpp LIBS kamata_core kamata_sim)
# The particles a car throws off and what asks for them: wheel and body particles, the dump timer, the excursion, the pulse target (src/sim).
kamata_add_test(particle_unit kamata_particle_tests SOURCES particle_test.cpp LIBS kamata_core kamata_sim)
# The race's bookkeeping: the order of the cars, pad channel requests, ring helpers, the integer to float conversion (src/sim, src/core).
kamata_add_test(order_unit kamata_order_tests SOURCES order_test.cpp LIBS kamata_core kamata_sim)
# The aggregate of the tree's state: a copy is the same bytes, a change is seen by the comparison and the hash (src/sim/sim_state.h).
kamata_add_test(sim_state_unit kamata_sim_state_tests SOURCES sim_state_test.cpp LIBS kamata_core kamata_sim)
# The root of the update: the order of the calls, the cars they get, the mode that stops the player step, the record read again after each call (src/sim/update_stage.h).
kamata_add_test(update_stage_unit kamata_update_stage_tests SOURCES update_stage_test.cpp LIBS kamata_core kamata_sim)
# The segment kernels (src/sim), one executable (segment_frame_unit), three suites: the ring step, the marked corners and the frame of the quad; the place along and across a segment
# (0x20DFE8); the nearest segment's coarse samples, halving and walk.
kamata_add_test(segment_frame_unit kamata_segment_tests SOURCES segment_units_main.cpp segment_frame_test.cpp segment_place_test.cpp segment_locate_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(city_car_light_unit kamata_city_car_light_tests SOURCES city_car_light_test.cpp LIBS kamata_core kamata_sim)
# The contact kernels: when the wheel points are tested, which side they went through, the car's response (src/sim).
kamata_add_test(boundary_contact_unit kamata_boundary_contact_tests SOURCES boundary_contact_test.cpp LIBS kamata_core kamata_sim)
# The footprint overlap kernel: corners inside, edges crossing (src/sim).
kamata_add_test(quad_overlap_unit kamata_quad_overlap_tests SOURCES quad_overlap_test.cpp LIBS kamata_core kamata_sim)
# The road lane kernels: the lane search, the quad's normal and blend, the plane's height (src/sim).
kamata_add_test(road_lane_unit kamata_road_lane_tests SOURCES road_lane_test.cpp LIBS kamata_core kamata_sim)
# The car contact kernel: the folded gap, the pair screening, the heights, a contact of two squares (src/sim).
kamata_add_test(car_contact_unit kamata_car_contact_tests SOURCES car_contact_test.cpp LIBS kamata_core kamata_sim)
# The pad kernels (src/sim), one executable (pad_driver_unit), three suites:
#  - the pad driver (the history, the wheel, the vibration's envelope, the pad word and the throttle flags over the state), the sample and setup records, and the run with no sound (K3 S2);
#  - the reading kernels: which reading an input names, the axis rescale, the pad steering;
#  - the head kernel: the schemes of a player's setup, the pad word, the held pads, the throttle flags.
kamata_add_test(pad_driver_unit kamata_pad_tests SOURCES pad_units_main.cpp pad_driver_test.cpp pad_input_test.cpp pad_controls_test.cpp LIBS kamata_core kamata_sim)
# The pad record's menu words (release, repeat, decision, cancel: D67, K8 U0c part 2), hand-worked, and the proof that the race's pad record did not grow.
kamata_add_test(pad_menu_words_unit kamata_pad_menu_words_tests SOURCES pad_menu_words_test.cpp LIBS kamata_core kamata_sim)
# The block of a replay that says how a race started, and the replay opened (src/host/race_start.h, D69).
kamata_add_test(race_start_unit kamata_race_start_tests SOURCES race_start_test.cpp LIBS kamata_core kamata_sim kamata_load kamata_host_replay)
# The best lap's start value (src/sim/record_defaults.h, D1100).
kamata_add_test(record_defaults_unit kamata_record_defaults_tests SOURCES record_defaults_test.cpp LIBS kamata_core kamata_sim kamata_host_race)
# The race mode as one value, its rules, the designed flush and the duel's opponent range, with no disc (K6 M1, D144).
kamata_add_test(race_mode_unit kamata_race_mode_tests SOURCES race_mode_test.cpp LIBS kamata_core kamata_sim kamata_load)
# The host's race composition with no disc (src/host: the command line, the designed default race, the replay read by tick), and `kamata --race`'s refusals as a user sees
# them (a message that names the cause and an exit code of 2). The run over a disc is `v1_race_replay` (the V0 presets).
kamata_add_test(host_race_unit kamata_host_race_tests SOURCES host_race_test.cpp LIBS kamata_core kamata_sim kamata_load kamata_assets kamata_view kamata_render_frontend kamata_host_replay kamata_host_race)
# A ViewFacts is 38 KB with the particles and the test passes several by value: ASan's larger frames overflow the default 1 MB (found 2026-11-09, msvc-asan).
kamata_large_stack(kamata_host_race_tests)
# The frame rate choices (K10 F1): 60 ticks a second to the tick at 60/90/120/144/165/240 Hz, with --rate, with --vrr and uncapped, over a simulated minute (no window, no device).
kamata_add_test(host_pacing_choice_unit kamata_host_pacing_choice_tests SOURCES host_pacing_choice_test.cpp LIBS kamata_core kamata_host_race)
# The controller's motors off the tick (K10 deck pacing): only a change is sent, the newest pair wins, a zero pair stops them; a fake device, no SDL.
kamata_add_test(host_rumble_sender_unit kamata_host_rumble_sender_tests SOURCES host_rumble_sender_test.cpp LIBS kamata_core kamata_host_race)
# The tick's tail off the tick (K10 deck pacing): the worker thread's join and exception rules, and a race stepped through the stage (tail on the worker) against one stepped whole (replay and audio hashes equal; needs the disc).
kamata_add_test(host_tail_worker_unit kamata_host_tail_worker_tests SOURCES host_tail_worker_test.cpp LIBS kamata_core kamata_host_race)
kamata_add_test(host_race_stage_tail kamata_host_race_stage_tail_tests SOURCES host_race_stage_tail_test.cpp LIBS kamata_host_race)
set_tests_properties(host_race_stage_tail PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
# The output policies (K10 B6; D2001, D80): the display-change watch and the presenter set-up a new display gets, the window-size policy and the scheduled resize; no window, no device.
# The one atomic write of every file the game writes (K10 S1, D1244): flushed before the rename, and a write killed at any step leaves the old file or the new one whole.
kamata_add_test(host_file_bytes_unit kamata_host_file_bytes_tests SOURCES host_file_bytes_test.cpp LIBS kamata_host_files kamata_core)
kamata_add_test(host_lock_file_unit kamata_host_lock_file_tests SOURCES host_lock_file_test.cpp LIBS kamata_host_files kamata_core)
kamata_add_test(host_output_unit kamata_host_output_tests SOURCES host_output_test.cpp LIBS kamata_core kamata_host_race)
# The portable launch with no disc (docs/status/k8/portable-launch.md): kamata.ini (parsed, its schema, the file made, left alone or set aside), the command line over it, the data root and the career
# copied in once, the dropped CHD; and the first start's disc: a made-up disc unpacked and checked, and every decision over a fake UI.
kamata_add_test(host_settings_unit kamata_host_settings_tests SOURCES host_settings_test.cpp LIBS kamata_host_settings kamata_host_disc_setup kamata_host_race)
# The in-game settings menu with no window, device or disc (settings plan S3, S4): its state machine, how a change reaches the run or waits for a restart, the overlay's hold and the one write of kamata.ini when it closes,
# the buttons a closing press must not leave to the game, the developer's script, the page's calls.
kamata_add_test(host_settings_menu_unit kamata_host_settings_menu_tests SOURCES host_settings_menu_test.cpp LIBS kamata_host_settings_menu kamata_host_files kamata_view kamata_core)
if(WIN32)
  # The DLSS add-on's install step with a fake fetcher (K9 AA2): no network, no NVIDIA file.
  kamata_add_test(host_dlss_addon_unit kamata_host_dlss_addon_tests SOURCES host_dlss_addon_test.cpp LIBS kamata_host_dlss_addon)
  # The update check's real request (KAMATA_UPDATE_NET_TEST=1, by hand): skipped (77) otherwise, so no run touches the network.
  kamata_add_test(host_update_net kamata_host_update_net_tests SOURCES host_update_net_test.cpp LIBS kamata_host_update_fetch kamata_host_update_check kamata_host_update_install)
  set_tests_properties(host_update_net PROPERTIES SKIP_RETURN_CODE 77)
endif()
# The launch's update check with no network: the release number read, the tag found in GitHub's answer, the comparison and the decision whether to ask.
kamata_add_test(host_update_check_unit kamata_host_update_check_tests SOURCES host_update_check_test.cpp LIBS kamata_host_update_check)
# The updater with no network: the URLs and the hosts a download may go to, the package's zip read from memory and the swap of the program's files in a temporary folder.
kamata_add_test(host_update_install_unit kamata_host_update_install_tests SOURCES host_update_install_test.cpp LIBS kamata_host_update_install kamata_host_update_check kamata_host_release_url kamata_host_files)
kamata_add_test(host_disc_setup_unit kamata_host_disc_setup_tests SOURCES host_disc_setup_test.cpp LIBS kamata_host_disc_setup)
# The host's input layer with no disc: the controls as the game's pad sample (digital and analog), decoded by the game's own head over its own setup record, the motors a pad record asks for, and
# the setup record's two directions (K5-B).
kamata_add_test(host_controls_unit kamata_host_controls_tests SOURCES host_controls_test.cpp LIBS kamata_core kamata_sim kamata_host_replay kamata_host_race)
# The flow's recorded controls (--record-flow, --play-flow): the changes-only writer, the lookup by tick and the file's round trip and refusals.
kamata_add_test(host_flow_track_unit kamata_host_flow_track_tests SOURCES host_flow_track_test.cpp LIBS kamata_core kamata_host_race)
# The mode machine (D489) over fake screens, and the stand-in screens: no disc, no window.
kamata_add_test(flow_unit kamata_flow_tests SOURCES flow_test.cpp LIBS kamata_core kamata_flow)
kamata_add_test(host_title_flow kamata_host_title_flow_tests SOURCES host_title_flow_test.cpp LIBS kamata_core kamata_flow kamata_ui_title kamata_view kamata_host_title)
# docs/status/k8/memory.md P3, P4: the title moves the attract's scenes (`AttractScenes`): each entry drops one and loads its turn's, Start drops both. Over fakes: no disc, no device.
kamata_add_test(host_attract_scenes kamata_host_attract_scenes_tests SOURCES host_attract_scenes_test.cpp LIBS kamata_core kamata_flow kamata_ui_title kamata_view kamata_host_title)
kamata_add_test(host_demo_plan kamata_host_demo_plan_tests SOURCES host_demo_plan_test.cpp LIBS kamata_core kamata_host_demo_plan)
kamata_add_test(host_cinematic_flow kamata_host_cinematic_flow_tests SOURCES host_cinematic_flow_test.cpp LIBS kamata_core kamata_flow kamata_ui_title kamata_ui_cinematic kamata_view kamata_host_title kamata_host_cinematic)
kamata_add_test(host_cinematic_character_order kamata_host_cinematic_character_order_tests SOURCES host_cinematic_character_order_test.cpp LIBS kamata_core kamata_assets kamata_view kamata_ui_cinematic kamata_host_cinematic_scene)
# The character skinned on the GPU equals the CPU's bit for bit (D875 reversed): on every adapter, debug layer on; exit 77 without an adapter.
kamata_add_test(host_character_skin_gpu kamata_host_character_skin_gpu_tests SOURCES host_character_skin_gpu_test.cpp LIBS kamata_core kamata_assets kamata_view kamata_ui_cinematic kamata_host_cinematic_scene kamata_host_cinematic_pictures kamata_render_execute kamata_render_frontend kamata_rhi)
set_tests_properties(host_character_skin_gpu PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 LABELS gpu)
kamata_add_test(host_cinematic_skip_sweep kamata_host_cinematic_skip_sweep_tests SOURCES host_cinematic_skip_sweep_test.cpp LIBS kamata_core kamata_flow kamata_ui_title kamata_ui_cinematic kamata_view kamata_host_title kamata_host_cinematic)
kamata_add_test(host_cinematic_skip_sweep_disc kamata_host_cinematic_skip_sweep_disc_tests SOURCES host_cinematic_skip_sweep_disc_test.cpp LIBS kamata_core kamata_flow kamata_ui_title kamata_ui_cinematic kamata_view kamata_assets kamata_host_title kamata_host_cinematic)
set_tests_properties(host_cinematic_skip_sweep_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 LABELS disc)
kamata_add_test(host_cinematic_scene_mip_disc kamata_host_cinematic_scene_mip_disc_tests SOURCES host_cinematic_scene_mip_disc_test.cpp LIBS kamata_core kamata_assets kamata_render_frontend kamata_host_cinematic_scene)
set_tests_properties(host_cinematic_scene_mip_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
# The V5 per-field gate over the cinematic: 3,150 pictures rendered and compared with the oracle's, about 2 minutes (tests/cinematic_gate.cmake); skipped unless KAMATA_CINE_FIELDS names the oracle's frames.
add_test(NAME cinematic_gate COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DSOURCE=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cinematic_gate.cmake)
set_tests_properties(cinematic_gate PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 900 LABELS "disc;gpu;slow" RESOURCE_LOCK gpu)
kamata_add_test(host_loading_flow kamata_host_loading_flow_tests SOURCES host_loading_flow_test.cpp LIBS kamata_core kamata_flow kamata_ui_title kamata_ui_loading kamata_view kamata_assets kamata_host_title kamata_host_loading kamata_host_demo_plan)
# Fast boot C: the menus' entry from the title (the game's 0x24D1D8 behind "Now Loading") over a fake arrival: its 94 ticks, the reseed, the hold of a late load, a failed setup (no disc).
kamata_add_test(host_menu_entry kamata_host_menu_entry_tests SOURCES host_menu_entry_test.cpp LIBS kamata_host_race)

# The Namco logo as the flow's screen over made-up data (no disc, no device).
kamata_add_test(host_logo_flow_unit kamata_host_logo_flow_tests SOURCES host_logo_flow_test.cpp LIBS kamata_host_race)

# The race loop over fakes (window, presenter, sink, log): needs the disc for the race itself (skipped without one), no device.
kamata_add_test(host_race_loop kamata_host_race_loop_tests SOURCES host_race_loop_test.cpp LIBS kamata_host_race)
set_tests_properties(host_race_loop PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)  # 102 s under ASan beside other tests (2026-11-12): 120 s timed out once
# The recorder of a race played by hand over fakes (a scripted player, a fake motor sink): the file it writes, run headless, has the live run's replay hash (V3); needs the disc.
kamata_add_test(host_replay_record kamata_host_replay_record_tests SOURCES host_replay_record_test.cpp LIBS kamata_host_race)
set_tests_properties(host_replay_record PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
# The pause and the end of a race as the host steps them (K5-B): a Start press pauses, the paused ticks keep the scene still, Resume and Quit, `TickKind::Ended`; needs the disc.
kamata_add_test(host_race_pause kamata_host_race_pause_tests SOURCES host_race_pause_test.cpp LIBS kamata_host_race)
set_tests_properties(host_race_pause PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
# The pause menu's music: the sound page stops it, the resume that follows copies the menu's word into the track and restarts the stream; the pause byte's coding.
kamata_add_test(host_race_pause_music kamata_host_race_pause_music_tests SOURCES host_race_pause_music_test.cpp LIBS kamata_host_race)
set_tests_properties(host_race_pause_music PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
# The debug cycle of the camera button (RaceOptions::debugCameraCycle, from KAMATA_DEBUG_CAMERA_CYCLE): four presses take the race camera through modes 1, 2, 3 and 0, and through the game's toggle 1, 0, 1, 0 without the option, a race run from a replay file takes no cycle,
# --record with the option is refused; needs the disc and KAMATA_R4_REPLAY (the replay-file part).
kamata_add_test(host_camera_cycle kamata_host_camera_cycle_tests SOURCES host_camera_cycle_test.cpp LIBS kamata_host_race)
set_tests_properties(host_camera_cycle PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "disc;needs_r4_replay" PROCESSORS 8)
# The Start mask that lets go of the press that entered a screen (src/host/start_mask.h), no disc.
kamata_add_test(host_start_mask_unit kamata_host_start_mask_tests SOURCES host_start_mask_test.cpp LIBS kamata_host_race)
# The races the host starts from its table (K6 H1b): every mode's start words equal the oracle's recording's, and each runs 60 ticks in the simulation; the disc is needed for the runs.
kamata_add_test(host_race_modes kamata_host_race_modes_tests SOURCES host_race_modes_test.cpp LIBS kamata_host_race)
set_tests_properties(host_race_modes PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 LABELS disc PROCESSORS 8)
# The player's races one after the other: a choice equal to the first loads nothing, a restart is a fresh load with a fresh hash, the recordings of each race (K5-B); needs the disc.
kamata_add_test(host_player_stage kamata_host_player_stage_tests SOURCES host_player_stage_test.cpp LIBS kamata_host_race)
set_tests_properties(host_player_stage PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
# The options' volume steps in a race and its recording (version 4 of the replay file): a race at other volumes, changed in a tick, replays to its own hash; needs the disc.
kamata_add_test(host_race_volumes kamata_host_race_volumes_tests SOURCES host_race_volumes_test.cpp LIBS kamata_host_race)
kamata_large_stack(kamata_host_race_volumes_tests)
set_tests_properties(host_race_volumes PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
# The pause at the oracle's own ticks through the host: r4's pad stream with Start at ticks 3600 and 3760 (K5-B); needs the disc and KAMATA_R4_REPLAY (the oracle's r4 recording).
if(EXISTS "${CMAKE_SOURCE_DIR}/docs/research/k5-pause-trace.tsv" AND EXISTS "${CMAKE_SOURCE_DIR}/docs/research/k5-pause-counter.tsv")
kamata_add_test(host_race_pause_oracle kamata_host_race_pause_oracle_tests SOURCES host_race_pause_oracle_test.cpp LIBS kamata_host_race)
target_compile_definitions(kamata_host_race_pause_oracle_tests PRIVATE KAMATA_K5_PAUSE_TABLE="${CMAKE_SOURCE_DIR}/docs/research/k5-pause-trace.tsv" KAMATA_K5_PAUSE_COUNTER="${CMAKE_SOURCE_DIR}/docs/research/k5-pause-counter.tsv")
set_tests_properties(host_race_pause_oracle PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "disc;needs_r4_replay" PROCESSORS 8)
endif()
# The owner's own drive of 2026-11-13 (a whole race of three laps by hand), run twice: with the best lap's start value it holds (0) through the race screen to Finished and the results (place, three laps,
# their times: the K5 gate; until the test review of 2026-11-24 the test host_owner_k5_finish), and with the executable's default record (the HUD's best-lap row); needs the disc and KAMATA_OWNER_K5_REPLAY.
set(KAMATA_OWNER_K5_REPLAY "$ENV{KAMATA_RP_DIR}/owner-k5-3laps.krpl" CACHE FILEPATH "The owner's recording of a race of three laps driven by hand to the finish (replay hash 24d0241d8a556f44 since D1090; the game's own log had 0942e4615be7663a); the test is skipped when it is not there")
kamata_add_test(host_owner_best_lap kamata_host_owner_best_lap_tests SOURCES host_owner_best_lap_test.cpp LIBS kamata_host_race)
set_tests_properties(host_owner_best_lap PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8 ENVIRONMENT "KAMATA_OWNER_K5_REPLAY=${KAMATA_OWNER_K5_REPLAY}")
kamata_add_test(host_demo_race kamata_host_demo_race_tests SOURCES host_demo_race_test.cpp LIBS kamata_host_race)
set_tests_properties(host_demo_race PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
kamata_add_test(host_demo_cycle kamata_host_demo_cycle_tests SOURCES host_demo_cycle_test.cpp LIBS kamata_host_race)
set_tests_properties(host_demo_cycle PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc PROCESSORS 8)
kamata_add_test(host_attract_timeline kamata_host_attract_timeline_tests SOURCES host_attract_timeline_test.cpp LIBS kamata_host_race)
set_tests_properties(host_attract_timeline PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
# Where the windowed program is not built (macOS until K13 phase 3), the headless hash tests run on a test-only driver of the same command (tests/headless_race_main.cpp): the
# two-player split's replay, facts and stream hashes recorded on Windows (K6 H1a) are then checked on this platform too. The `kamata` block below registers the same test on it.
if(NOT TARGET kamata)
  add_executable(kamata_headless_race headless_race_main.cpp)
  target_link_libraries(kamata_headless_race PRIVATE kamata_host_race)
  kamata_large_stack(kamata_headless_race)
  kamata_sim_target(kamata_headless_race)
  kamata_warnings(kamata_headless_race)
  kamata_sanitize(kamata_headless_race)
  add_test(NAME host_split_hash COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata_headless_race> -DREPLAY=2f5a47530fcdeb82 -DFACTS=bd153c50cfcc710c -DSTREAM=adbc02d7ba85daad -P ${CMAKE_CURRENT_SOURCE_DIR}/host_split_hash.cmake)
  set_tests_properties(host_split_hash PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS disc PROCESSORS 8)
endif()
if(TARGET kamata)
  # `kamata --race`'s five refusals (no disc, no replay file, a file that is not a replay, a disc not found, an unknown option), one process of the tool each, in one test (tests/host_race_refusals.cmake).
  add_test(NAME host_race_no_disc COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DNOT_A_REPLAY=${CMAKE_SOURCE_DIR}/CMakeLists.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/host_race_refusals.cmake)
  # `kamata` started as a shortcut starts it, with no handles and no terminal: both streams reach the log file, with the exit code; an error file alone gets the error (host/live/console.h).
  if(WIN32)
    add_test(NAME host_console_log_file COMMAND kamata_console_launch_check $<TARGET_FILE:kamata> ${CMAKE_CURRENT_BINARY_DIR}/host_console_tmp)
    set_tests_properties(host_console_log_file PROPERTIES TIMEOUT 240)
  endif()
  # K10 H1, the real-machine cases: the memory refused in a race's load, a removed device, on the device with no disc and no window (the loading wait's side is in host_loading_flow).
  if(TARGET kamata_host_dlss_addon)   # Windows only: the test links the DLSS add-on (not built on the Mac) and uses the D3D12 hooks (a removed device, a refused allocation), which the Metal hooks do not have
    kamata_add_test(host_real_machine kamata_host_real_machine_tests SOURCES host_real_machine_test.cpp LIBS kamata_host_live kamata_host_dlss_addon kamata_rhi_test_hooks)
    set_tests_properties(host_real_machine PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS gpu)
  endif()
  kamata_add_test(host_relaunch_unit kamata_host_relaunch_tests SOURCES host_relaunch_unit_test.cpp LIBS kamata_host_live)
  kamata_add_test(host_crash_dump_files_unit kamata_host_crash_dump_files_tests SOURCES host_crash_dump_files_test.cpp LIBS kamata_host_live)   # K10 review N4: the dump's name and the pruning, on a folder
  # K10 H1: a crash writes a minidump beside the log. The program crashes on purpose (an access violation, an exception nothing caught); in the plain build only, where the crash is the program's own and not the sanitiser's.
  if(WIN32 AND KAMATA_PLAIN_BUILD)
    add_test(NAME host_crash_dump COMMAND kamata_crash_dump_check ${CMAKE_CURRENT_BINARY_DIR}/host_crash_dump_tmp)
    set_tests_properties(host_crash_dump PROPERTIES TIMEOUT 240)
  endif()
  # Playtest 2 A: the player's recorder swaps the HUD's sheets with a race whose differ (`live::RecorderSceneGpu`), on the device (no disc: the scenes are of nothing).
  if(TARGET kamata_host_dlss_addon)   # Windows only: it links the DLSS add-on (not built on the Mac) and checks that no NVIDIA DLL was loaded (`dlss::streamlineLoaded`)
    kamata_add_test(host_recorder_hud_swap kamata_host_recorder_hud_swap_tests SOURCES host_recorder_hud_swap_test.cpp LIBS kamata_host_live kamata_host_dlss_addon kamata_rhi_test_hooks)
    set_tests_properties(host_recorder_hud_swap PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS gpu)
  endif()
  # docs/status/k8/memory.md P4: the cinematic's city dropped and loaded again (`live::CinematicStage`) on the device, the loads gated by the test: place, release, release during a load, finish after a join.
  kamata_add_test(host_cinematic_stage kamata_host_cinematic_stage_tests SOURCES host_cinematic_stage_test.cpp LIBS kamata_host_live)
  set_tests_properties(host_cinematic_stage PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "gpu;disc")
  # Playtest 3: every course a Grand Prix loads (every class and round of the runner's tables, row 6 too), one after another through the real `PlayerStage` and the player's recorder on the device, each stepped and drawn.
  # Playtest 4 (O1): the painter's dissolve between two car shots on the device, over made-up turntable requests (host/live/menu_scene_painter.h).
  kamata_add_test(host_turntable_dissolve kamata_host_turntable_dissolve_tests SOURCES host_turntable_dissolve_test.cpp LIBS kamata_host_live)
  target_compile_definitions(kamata_host_turntable_dissolve_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_turntable_dissolve PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "gpu;disc")
kamata_add_test(host_menu_park kamata_host_menu_park_tests SOURCES host_menu_park_test.cpp LIBS kamata_host_live)
target_compile_definitions(kamata_host_menu_park_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
set_tests_properties(host_menu_park PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "gpu;disc")
  # Plain build only (KAMATA_PLAIN_BUILD): a 91-race sweep whose checks are of the process; tier-gate (tests/TestTiers.cmake).
  if(KAMATA_PLAIN_BUILD)
    kamata_add_test(host_gp_round_loads kamata_host_gp_round_loads_tests SOURCES host_gp_round_loads_test.cpp LIBS kamata_host_live)
    set_tests_properties(host_gp_round_loads PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200 LABELS "gpu;disc" PROCESSORS 8)
  endif()
  # The windowed run on a hidden window (a real adapter, the debug layer on, no flip on a display): the same ticks as the headless run, the pictures the pacer decided, a frame log
  # with the GPU's times. The second adapter is a run by hand with -DADAPTER=<name> (docs/BASELINES.md).
  # The flow's walk through the game's menus into a race (fast boot C, tests/menus_flow_presses.cmake): the replay hash of its race and the flow's ticks (the menus' entry included), on eight threads in the
  # smoke test and on one in the determinism test. Both in the plain build only (KAMATA_PLAIN_BUILD): their checks are of the process, and the native code they reach is sanitised and
  # second-compiled by smaller tests; the determinism test is tier-gate (tests/TestTiers.cmake).
  set(_menus_flow_hash ce26ac1cb0860463)   # was f5721a97cdad802b: Race grew by musicPause (K3b B4); the old value is reproduced with the state hash over the old layout
  set(_menus_flow_ticks 2889)
  if(KAMATA_PLAIN_BUILD)
    add_test(NAME host_live_smoke
      COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DTOOL=$<TARGET_FILE:kamatatool> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_live_tmp -DFLOW_HASH=${_menus_flow_hash} -DFLOW_TICKS=${_menus_flow_ticks} -P ${CMAKE_CURRENT_SOURCE_DIR}/host_live_smoke.cmake)
    set_tests_properties(host_live_smoke PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 480 LABELS "disc;gpu")
    if(KAMATA_RHI_BACKEND STREQUAL "D3D12")   # the Metal device cannot be removed on purpose (`removeDevice()` is false there: no test hook yet)
      add_test(NAME host_live_device_loss COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_live_device_loss_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_live_device_loss.cmake)
      set_tests_properties(host_live_device_loss PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS "disc;gpu")
    endif()
    add_test(NAME host_fast_boot_determinism COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DFLOW_HASH=${_menus_flow_hash} -DFLOW_TICKS=${_menus_flow_ticks} -P ${CMAKE_CURRENT_SOURCE_DIR}/host_fast_boot_determinism.cmake)
    set_tests_properties(host_fast_boot_determinism PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 480 LABELS "disc;gpu")
    # --record-flow and --play-flow: a hidden flow walked by --press, recorded and played again from the recording, gives the same flow ticks, race replay hash and window pictures (tests/host_flow_record_replay.cmake). Data tier (a windowed run).
    add_test(NAME host_flow_record_replay COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_flow_record_replay_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_flow_record_replay.cmake)
    set_tests_properties(host_flow_record_replay PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 480 LABELS "disc;gpu")
    # The settings plan's hold (S1, src/host/run_hold.h): a race held for 600 pictures gives the replay hash and audio hash of the race with no hold, at 240 and 60 a second; and the live rate change (S1b). Tier-gate (a windowed run, tests/TestTiers.cmake).
    add_test(NAME host_settings_hold COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -P ${CMAKE_CURRENT_SOURCE_DIR}/host_settings_hold.cmake)
    set_tests_properties(host_settings_hold PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS "disc;gpu")
    # The same hold in the menus' race of the flow (the stored replay hash, the flow's ticks and the race's audio hash FLOW_AUDIO, measured unheld): over a minute, so tier-gate (tests/TestTiers.cmake).
    add_test(NAME host_settings_hold_flow COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DFLOW_HASH=${_menus_flow_hash} -DFLOW_TICKS=${_menus_flow_ticks} -DFLOW_AUDIO=5956401d471352ea -P ${CMAKE_CURRENT_SOURCE_DIR}/host_settings_hold_flow.cmake)
    set_tests_properties(host_settings_hold_flow PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 480 LABELS "disc;gpu")
    # The settings menu over a race (settings plan S3): its page's pixel hashes, and the replay and audio hashes unchanged by opening and closing it, on the deterministic run (the windowed run's is in host_settings_hold, tier-gate). Data tier.
    add_test(NAME host_settings_menu_shot COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_settings_menu_shot_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_settings_menu_shot.cmake)
    set_tests_properties(host_settings_menu_shot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS "disc;gpu")
    # The same flow with DLAA chosen (K9 gate fix): every picture of a scene resolves with DLAA, none with the own TAA, no recorder says it fell back. Skips without KAMATA_DLSS_FOLDER or an adapter that runs DLSS.
    add_test(NAME host_flow_dlaa COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_flow_dlaa_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_flow_dlaa.cmake)
    set_tests_properties(host_flow_dlaa PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 480 LABELS "disc;gpu")
    # The cinematic's character on the disc, GPU against CPU (D2000), through kamatatool: every float of the skin pass's table over every tick that shows her equals the CPU's on every adapter (a stride of the ticks), and the
    # four cinematic-frame pixel hashes and the de-indexed triangle hash are the stored ones on both paths (the GPU's and KAMATA_CHARACTER_SKIN=cpu).
    add_test(NAME character_skin_gpu_bits COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DSTRIDE=20 -P ${CMAKE_CURRENT_SOURCE_DIR}/character_skin_gpu_bits.cmake)
    set_tests_properties(character_skin_gpu_bits PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 480 LABELS "disc;gpu")
    add_test(NAME character_skin_pins COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -P ${CMAKE_CURRENT_SOURCE_DIR}/character_skin_pins.cmake)
    set_tests_properties(character_skin_pins PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 LABELS "disc;gpu")
  endif()
  # The whole load from the disc is at most 4.0 s (K3 gate, carried from K2), timed in Release only; label disc: up to three full loads.
  add_test(NAME host_load_time COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DCONFIG=$<CONFIG> ${_sanitized_flag} -P ${CMAKE_CURRENT_SOURCE_DIR}/host_load_time.cmake)
  set_tests_properties(host_load_time PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS "disc;timing")
  # The two-player race as a split screen, headless: the replay, facts and stream hashes (K6 H1a; two compilers and 1 and 8 threads, BASELINES). Needs the disc.
  add_test(NAME host_split_hash COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DREPLAY=2f5a47530fcdeb82 -DFACTS=bd153c50cfcc710c -DSTREAM=adbc02d7ba85daad -P ${CMAKE_CURRENT_SOURCE_DIR}/host_split_hash.cmake)
  set_tests_properties(host_split_hash PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS disc PROCESSORS 8)
  # The inputs of the temporal resolve hold on every picture of a run (K3 gate: first-frame TAA inputs).
  add_test(NAME host_check_inputs COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -P ${CMAKE_CURRENT_SOURCE_DIR}/host_check_inputs.cmake)
  set_tests_properties(host_check_inputs PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 LABELS "disc;gpu")
  # `--shot` twice on the same adapter gives the same picture and the same PNG; a different tick gives a different one (K3 gate: `--shot`).
  add_test(NAME host_shot_smoke COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_shot_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_shot_smoke.cmake)
  set_tests_properties(host_shot_smoke PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 LABELS "disc;gpu")
  # The reflections' mip levels reach the GPU, outside the flow's own order too (K9 RT3 review B1).
  add_test(NAME host_rt_mips_shot COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_rt_mips_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_rt_mips_shot.cmake)
  set_tests_properties(host_rt_mips_shot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 LABELS "disc;gpu")
  # The ray-traced look (lighting = rt) on a real race: the bake, the lit materials, the sun check and a picture other than the game's lighting (1.1.0 release prep).
  add_test(NAME host_rt_lighting_shot COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_rt_lighting_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_rt_lighting_shot.cmake)
  set_tests_properties(host_rt_lighting_shot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS "disc;gpu")
  # The car select's sheen against the game's frame, by region means (K8 playtest 3, docs/status/k8/playtest-3-sheen.md).
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME host_menu_sheen_shot COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DPYTHON=${Python3_EXECUTABLE} -DPROBE=${CMAKE_CURRENT_SOURCE_DIR}/host_menu_sheen_probe.py
                                               -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_menu_sheen_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_menu_sheen_shot.cmake)
    set_tests_properties(host_menu_sheen_shot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "disc;gpu")
  endif()
  # The menus' pictures as stored pixel hashes, held on the adapter they were taken on (K9 gate item 9, docs/BASELINES.md "K9 off-path baselines").
  add_test(NAME host_menu_pixel_pins COMMAND ${CMAKE_COMMAND} -DKAMATA=$<TARGET_FILE:kamata> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/host_menu_pixel_pins_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/host_menu_pixel_pins.cmake)
  set_tests_properties(host_menu_pixel_pins PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "disc;gpu")
endif()
if(TARGET kamata_host_precise_clock)
  # The windowed run's clock wakes when it should (a timing test, Release only; no SDL, no device). On both platforms: the Mac's is a `nanosleep` and a short spin (host/live/precise_clock_mac.cpp).
  add_executable(kamata_host_precise_clock_tests host_precise_clock_test.cpp)
  target_link_libraries(kamata_host_precise_clock_tests PRIVATE kamata_host_precise_clock kamata_core)
  target_include_directories(kamata_host_precise_clock_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  kamata_warnings(kamata_host_precise_clock_tests)
  kamata_sanitize(kamata_host_precise_clock_tests)
  add_test(NAME host_precise_clock COMMAND kamata_host_precise_clock_tests $<IF:$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>,--release,--debug>)
  set_tests_properties(host_precise_clock PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60 LABELS timing)
endif()
# The steering rate kernels the steering response hands on to: the follow of mode 0, the pull, load, snap and aim of mode 1 (src/sim).
kamata_add_test(steering_rate_unit kamata_steering_rate_tests SOURCES steering_rate_test.cpp LIBS kamata_core kamata_sim)
# The per-car and per-player state of the race: ranking, neighbours, wheel particle requests, player flags, quad frame, voice fade (src/sim).
kamata_add_test(race_state_unit kamata_race_state_tests SOURCES race_state_test.cpp LIBS kamata_core kamata_sim)
# The stages over the race's list of cars (src/sim/car_order_stage.h), on a SimState.
kamata_add_test(car_order_stage_unit kamata_car_order_stage_tests SOURCES car_order_stage_test.cpp LIBS kamata_core kamata_sim)
# The attitude, snapshot and node-flag kernels (src/sim).
kamata_add_test(attitude_unit kamata_attitude_tests SOURCES attitude_test.cpp LIBS kamata_core kamata_sim)
# The node, segment and push kernels (src/sim).
kamata_add_test(course_state_unit kamata_course_state_tests SOURCES course_state_test.cpp LIBS kamata_core kamata_sim)
# The autopilot's steering byte, the decisions of the player step and the aim at a node (src/sim).
kamata_add_test(autopilot_unit kamata_autopilot_tests SOURCES autopilot_test.cpp LIBS kamata_core kamata_sim)
# The sound voices and what asks for them: handles, release, request bits, ramps, channel states, requests (src/sim).
kamata_add_test(sound_voice_unit kamata_sound_voice_tests SOURCES sound_voice_test.cpp LIBS kamata_core kamata_sim)
# Starting a sound on a voice and the game's sound requests: pitch, handle words, routes, dispatch, queue links (src/sim).
kamata_add_test(sound_request_unit kamata_sound_request_tests SOURCES sound_request_test.cpp LIBS kamata_core kamata_sim)
# The sound flush: the events by meaning, the order, the steps of levels, depth and ramps, the end of a voice, the mixer's report (src/sim).
kamata_add_test(sound_flush_unit kamata_sound_flush_tests SOURCES sound_flush_test.cpp LIBS kamata_core kamata_sim)
# The sound loader's eight draws from the C library's generator, in the original's order (src/sim).
kamata_add_test(sound_clip_picks_unit kamata_sound_clip_picks_tests SOURCES sound_clip_picks_test.cpp LIBS kamata_core kamata_sim kamata_load kamata_assets)
kamata_add_test(state_sound_tables_unit kamata_state_sound_tables_tests SOURCES state_sound_tables_test.cpp LIBS kamata_core kamata_sim)
# The sound stages over the records: handles, voices, ramps, levels, channels, request slots and entries (src/sim).
kamata_add_test(sound_stage_unit kamata_sound_stage_tests SOURCES sound_stage_test.cpp LIBS kamata_core kamata_sim)
# The streamed slots: a clip's run and its silence, the disc pair's refill, the callbacks and the stage that applies them (src/sim).
kamata_add_test(sound_stream_unit kamata_sound_stream_tests SOURCES sound_stream_test.cpp LIBS kamata_core kamata_sim)
# The cars' sound in space, slice Q3a: the levels, pitch, pan, closest point, heading and cone leaves (src/sim/sound_space.h).
kamata_add_test(sound_space_unit kamata_sound_space_tests SOURCES sound_space_test.cpp LIBS kamata_core kamata_sim)
# The cars' engine sound, slice Q3c-3: the layer's level, the start of its voice, the engine's rows and a car's engine over ticks (src/sim/engine_voice_stage.h).
kamata_add_test(engine_voice_unit kamata_engine_voice_tests SOURCES engine_voice_test.cpp LIBS kamata_core kamata_sim)
# The cars' sound in the tick over the default preset: no table, or no constants, changes nothing (src/sim/car_sound_step.cpp, D68).
kamata_add_test(car_sound_step_unit kamata_car_sound_step_tests SOURCES car_sound_step_test.cpp LIBS kamata_core kamata_sim)
# The cars' effect voices, slice Q3c-4: the pool of passing voices, the wind and the passing sound (src/sim/car_*_voices.h).
kamata_add_test(car_voice_unit kamata_car_voice_tests SOURCES car_voice_test.cpp LIBS kamata_core kamata_sim)
# The computer driver's stages over the car record: the pulse, the rev band and the gap pick (src/sim).
kamata_add_test(driver_stage_unit kamata_driver_stage_tests SOURCES driver_stage_test.cpp LIBS kamata_core kamata_sim)
# The computer driver's steering stages over the car record: the swerve, its pad word, the aim, the autopilot and the steering tuning (src/sim).
kamata_add_test(aim_stage_unit kamata_aim_stage_tests SOURCES aim_stage_test.cpp LIBS kamata_core kamata_sim)
# The glue of the computer driver and the car's step over the car record: the drivetrain, the frames, the cornering push, the lane planning and the step of a car and its player (src/sim).
kamata_add_test(drive_stage_unit kamata_drive_stage_tests SOURCES drive_stage_test.cpp LIBS kamata_core kamata_sim)
# A player's sound record and the calls about a player's race: crossing of a node, marks, surface, restart byte, lift, place and halfway calls (src/sim).
kamata_add_test(race_calls_unit kamata_race_calls_tests SOURCES race_calls_test.cpp LIBS kamata_core kamata_sim)

# The maths fingerprint must be one value on every build that follows the
# simulation's rules. The AVX2 copy has a fused multiply-add available, so a
# missing contraction rule changes its value and fails the test. The plain build's
# value is checked by maths_fingerprint_notices_ftz (before it sets FTZ and DAZ);
# maths_fingerprint_test.cpp is the AVX2 copy's.
kamata_add_test(maths_fingerprint_notices_ftz kamata_maths_fingerprint_ftz_tests SOURCES maths_fingerprint_ftz_test.cpp
                LIBS kamata_core)

add_library(kamata_core_avx2 STATIC ${CMAKE_SOURCE_DIR}/src/core/hash.cpp ${CMAKE_SOURCE_DIR}/src/core/maths_fingerprint.cpp)
target_include_directories(kamata_core_avx2 PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_options(kamata_core_avx2 PRIVATE ${KAMATA_FMA_PROBE_FLAGS})
kamata_sim_target(kamata_core_avx2)
kamata_warnings(kamata_core_avx2)
kamata_sanitize(kamata_core_avx2)
kamata_add_test(maths_fingerprint_avx2_fma kamata_maths_fingerprint_tests_avx2 SOURCES maths_fingerprint_test.cpp
                LIBS kamata_core_avx2)

if(KAMATA_BUILD_HOST)
  # Needs a hardware adapter; exit code 77 (no adapter, or a feature missing)
  # shows as skipped, not passed.
  # What the renderer needs of a GPU, on every hardware adapter (src/rhi/caps_smoke).
  # LABELS gpu: skip it with `ctest -LE gpu` while the owner is using the GPU.
  # --debug: the API's debug layer is on, so that an invalid call in a check fails the run (src/rhi/d3d12/d3d12_debug_sink.h); the baselines' timings are
  # taken without it.
  if(TARGET kamata_rhi_caps_smoke)   # built with the Direct3D 12 backend (src/rhi/CMakeLists.txt)
    add_test(NAME rhi_caps_smoke COMMAND kamata_rhi_caps_smoke --debug)
    set_tests_properties(rhi_caps_smoke PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 LABELS gpu)
  endif()

  # The named GPU scopes: their GPU times come back in order with the submission's fence, the misuses are refused (tests/rhi_scope_test.cpp).
  add_executable(kamata_rhi_scope_tests rhi_scope_test.cpp)
  target_link_libraries(kamata_rhi_scope_tests PRIVATE kamata_rhi kamata_core)
  target_include_directories(kamata_rhi_scope_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  kamata_warnings(kamata_rhi_scope_tests)
  kamata_sanitize(kamata_rhi_scope_tests)
  add_test(NAME rhi_scope_gpu COMMAND kamata_rhi_scope_tests)
  set_tests_properties(rhi_scope_gpu PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS gpu)

  # The swap chain on a window that is never shown (src/rhi/present/swapchain_test.cpp): buffers, frames in every present mode, refusals, resize, the display
  # timing. It presents to a window that is never shown, so it needs nothing of the owner's display and shows nothing.
  if(TARGET kamata_rhi_swapchain_tests)   # built with either backend (present/swapchain_test.cpp on Direct3D 12, present/swapchain_metal_test.mm on Metal)
    add_test(NAME rhi_swapchain_gpu COMMAND kamata_rhi_swapchain_tests)
    set_tests_properties(rhi_swapchain_gpu PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS gpu)
  endif()

  # The debug layer's sink: an invalid call is caught as an error with the layer's text, a valid frame leaves nothing. Skipped without the layer.
  add_executable(kamata_rhi_debug_layer_tests rhi_debug_layer_test.cpp)
  target_link_libraries(kamata_rhi_debug_layer_tests PRIVATE kamata_rhi kamata_core)
  target_include_directories(kamata_rhi_debug_layer_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  kamata_warnings(kamata_rhi_debug_layer_tests)
  kamata_sanitize(kamata_rhi_debug_layer_tests)
  add_test(NAME rhi_debug_layer_gpu COMMAND kamata_rhi_debug_layer_tests)
  set_tests_properties(rhi_debug_layer_gpu PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS gpu)
endif()

if(KAMATA_PLAIN_BUILD)   # a script over a scratch tree: the same answer in every preset
  add_test(NAME layering_selftest
    COMMAND ${CMAKE_COMMAND} -DKAMATA_SOURCE_DIR=${CMAKE_SOURCE_DIR}
            -DTEST_TMP=${CMAKE_CURRENT_BINARY_DIR}/layering_tmp
            -P ${CMAKE_CURRENT_SOURCE_DIR}/layering_selftest.cmake)
endif()

# Float census helpers (tools/census): rule table and counting variants.
kamata_add_test(census_unit kamata_census_tests SOURCES census_test.cpp LIBS kamata_census)
if(MSVC)
  # The census test compares function addresses with return addresses.
  target_link_options(kamata_census_tests PRIVATE /INCREMENTAL:NO)
endif()

# V2 trail comparer (tools/trail): unit tests, then the command line over
# files the unit test writes.
kamata_add_test(trail_unit kamata_trail_tests SOURCES trail_test.cpp LIBS kamata_trail_lib)
add_test(NAME trail_cli
  COMMAND ${CMAKE_COMMAND}
          -DTRAIL_TESTS=$<TARGET_FILE:kamata_trail_tests> -DTRAIL_TOOL=$<TARGET_FILE:kamatatool>
          -DWORK=${CMAKE_CURRENT_BINARY_DIR}/trail_cli_tmp
          -P ${CMAKE_CURRENT_SOURCE_DIR}/trail_cli.cmake)

# The oracle's tick trace, Fukami's pad log and the pad map (docs/formats/ORACLE_TRACE.md; tools/oracle_import).
kamata_add_test(oracle_import_unit kamata_oracle_import_tests SOURCES oracle_import_test.cpp LIBS kamata_oracle_import)
# V4 for sound: the translator of the driver's batch into the flush's events, its known answers and its refusals (tests/v4); with the oracle's trace of r4 it translates every batch and
# checks the counts (skipped, 77, without the trace). The comparison with the flush, on the same trace, is v4_sound_flush_r4 (tests/v1/CMakeLists.txt, V0 presets).
# sound_batch_events.cpp is compiled once, for the three tests here and the three V0 ones of tests/v1 (an OBJECT library taken as objects, see tests/v1/CMakeLists.txt).
add_library(kamata_v4_sound_batch_events OBJECT v4/sound_batch_events.cpp)
target_include_directories(kamata_v4_sound_batch_events PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(kamata_v4_sound_batch_events PRIVATE kamata_oracle_import kamata_sim kamata_core)
kamata_sim_target(kamata_v4_sound_batch_events)
kamata_warnings(kamata_v4_sound_batch_events)
kamata_sanitize(kamata_v4_sound_batch_events)
add_executable(kamata_v4_sound v4/v4_sound.cpp $<TARGET_OBJECTS:kamata_v4_sound_batch_events>)
target_include_directories(kamata_v4_sound PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(kamata_v4_sound PRIVATE kamata_oracle_import kamata_sim kamata_core)
kamata_sim_target(kamata_v4_sound)
kamata_warnings(kamata_v4_sound)
kamata_sanitize(kamata_v4_sound)
add_test(NAME v4_sound_unit COMMAND kamata_v4_sound)
set(KAMATA_ORACLE_SOUND_R4 "$ENV{KAMATA_ORACLE_ROOT}/local/oracle-out/snd-r4-e/sound.kosn" CACHE FILEPATH "The oracle's trace of r4 with the sound trace, the flush's entry states and the cars' sound's input and output (pieces O, O2 and O3)")
add_test(NAME v4_sound_r4 COMMAND kamata_v4_sound ${KAMATA_ORACLE_SOUND_R4})
set_tests_properties(v4_sound_r4 PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS oracle-data)
# V4 for the shipped read-back (D726): r4's replay through the host's own path, the simulation's report of the voices against the oracle's key-status replies; needs the trace, the replay and the disc (77 without them).
set(KAMATA_R4_REPLAY "$ENV{KAMATA_RP_DIR}/r4.krpl" CACHE FILEPATH "The replay of r4 (made from the oracle's recording by v1_replay_from_tree), the race the sound trace holds")
add_executable(kamata_v4_sound_readback v4/v4_sound_readback.cpp $<TARGET_OBJECTS:kamata_v4_sound_batch_events>)
target_include_directories(kamata_v4_sound_readback PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(kamata_v4_sound_readback PRIVATE kamata_host_race kamata_oracle_import kamata_sim kamata_core)
kamata_sim_target(kamata_v4_sound_readback)
kamata_warnings(kamata_v4_sound_readback)
kamata_sanitize(kamata_v4_sound_readback)
add_test(NAME v4_sound_readback_r4 COMMAND kamata_v4_sound_readback ${KAMATA_ORACLE_SOUND_R4} ${KAMATA_R4_REPLAY})
set_tests_properties(v4_sound_readback_r4 PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "oracle-data;disc")
add_executable(kamata_v4_cinematic_music v4/v4_cinematic_music.cpp $<TARGET_OBJECTS:kamata_v4_sound_batch_events>)
target_include_directories(kamata_v4_cinematic_music PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(kamata_v4_cinematic_music PRIVATE kamata_host_sound kamata_oracle_import kamata_sim kamata_core)
kamata_sim_target(kamata_v4_cinematic_music)
kamata_warnings(kamata_v4_cinematic_music)
kamata_sanitize(kamata_v4_cinematic_music)
add_test(NAME v4_cinematic_music_r4 COMMAND kamata_v4_cinematic_music ${KAMATA_ORACLE_SOUND_R4})
set_tests_properties(v4_cinematic_music_r4 PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS oracle-data)
# The scripted examples of kamatatool sound-render on the disc, game output stage included: their mixer hashes are literals (K4 review; BASELINES "K4 gate determinism").
add_test(NAME sound_render_examples_disc COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:kamatatool> -DSCRIPTS=${CMAKE_SOURCE_DIR}/tools/kamatatool -DWORK=${CMAKE_CURRENT_BINARY_DIR}/sound_render_examples_tmp -P ${CMAKE_CURRENT_SOURCE_DIR}/sound_render_disc_tests.cmake)
set_tests_properties(sound_render_examples_disc PROPERTIES SKIP_REGULAR_EXPRESSION KAMATA_SKIP TIMEOUT 300 LABELS disc)
# The oracle's sound trace, its batch and its census (docs/formats/ORACLE_SOUND.md; tools/oracle_import).
kamata_add_test(oracle_sound_unit kamata_oracle_sound_tests SOURCES oracle_sound_test.cpp LIBS kamata_oracle_import)
# The tree snapshot file of the V1 lockstep test (docs/formats/ORACLE_TREE.md).
kamata_add_test(oracle_tree_unit kamata_oracle_tree_tests SOURCES oracle_tree_test.cpp LIBS kamata_oracle_import)

# V0 harness self-test (bring-up only; plan 7.2). Fukami's generated code on an x86 EE runtime: Windows only.
if(KAMATA_PLATFORM_WINDOWS)
  add_subdirectory(v0)
endif()
add_subdirectory(v1)
add_subdirectory(v4)
add_subdirectory(render)

# Source checks that stand in for CI. There is no hosted CI (AGENTS.md): these run locally, in ctest. They run no binary of this build, so they give the same answer in every preset:
# registered in the plain build only (KAMATA_PLAIN_BUILD, the top CMakeLists.txt), not under ASan or clang-cl.
if(KAMATA_PLAIN_BUILD)
add_test(NAME source_name_check
  COMMAND ${CMAKE_COMMAND} -DKAMATA_SOURCE_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/cmake/CheckSourceNames.cmake)
add_test(NAME source_name_check_selftest
  COMMAND ${CMAKE_COMMAND} -DSELFTEST=ON -DTEST_TMP=${CMAKE_CURRENT_BINARY_DIR}/name_check_tmp
          -P ${CMAKE_SOURCE_DIR}/cmake/CheckSourceNames.cmake)
endif()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND AND KAMATA_PLAIN_BUILD)
  if(EXISTS "${CMAKE_SOURCE_DIR}/.git")   # it lists the files with `git ls-files`: an unpacked source zip is not a repository (a worktree's .git is a file, which EXISTS accepts)
    add_test(NAME line_endings_check
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/hooks/fix_eol.py --all --check)
  endif()
  add_test(NAME line_endings_check_selftest
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/hooks/fix_eol.py --selftest)
  if(EXISTS "${CMAKE_SOURCE_DIR}/scripts/hooks/block_shell_source_edits.py")   # a private workflow hook: not in the public source export
    add_test(NAME shell_edit_hook_selftest
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/hooks/block_shell_source_edits.py --selftest)
  endif()
  # RT M3: the labels compiled into the frontend are the TSVs' (scripts/gen_material_labels.py writes material_labels.inc; the check fails when it is stale).
  if(EXISTS "${CMAKE_SOURCE_DIR}/docs/materials/labels.tsv")
    add_test(NAME material_labels_current COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/gen_material_labels.py --check)
  endif()
  # Nothing from "What Kamata does not contain" (plan section 5) in the code that ships: the names of the EE, guest memory, the vector units, DMA, the GS, the IOP and the SDK.
  add_test(NAME no_ps2_hardware_check
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_no_ps2_hardware.py ${CMAKE_SOURCE_DIR})
  add_test(NAME no_ps2_hardware_check_selftest
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_no_ps2_hardware.py --selftest)
  # No designed screen remains (docs/status/k8/gate-gaps.md, fast boot C2): no name of the deleted picker, results and pause stand-ins comes back into the code.
  add_test(NAME no_designed_screens_check
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_no_designed_screens.py ${CMAKE_SOURCE_DIR})
  add_test(NAME no_designed_screens_check_selftest
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_no_designed_screens.py --selftest)
  # Tier 0: no function over 100 lines unless it is in the allow-list, where it can only shrink (K3a N5; scripts/check_function_length.py).
  add_test(NAME function_length_check
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_function_length.py ${CMAKE_SOURCE_DIR})
  add_test(NAME function_length_check_selftest
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_function_length.py --selftest)
  # The race picture's V5 harness (tools/study/race_v5_gate.py, K3b W10): its metrics on a made-up pair, no disc.
  if(EXISTS "${CMAKE_SOURCE_DIR}/tools/study/race_v5_gate.py")   # a research script: not in the public source export
    add_test(NAME race_v5_gate_selftest
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/study/race_v5_gate.py --selftest)
  endif()
  # The data of the simulation (`SimData`, `GameConstants`, `World`) depends on no stage (docs/ARCHITECTURE.md).
  add_test(NAME data_closure_check
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_data_closure.py ${CMAKE_SOURCE_DIR})
  add_test(NAME data_closure_check_selftest
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_data_closure.py --selftest)
  # The generated records (src/sim/car_record.h, tests/v1/thunks/car_map.h) are what their tables give (docs/behaviour/car-fields.tsv), for the five records; the generator's self-test; the
  # field-table fragments (docs/behaviour/<record>-fields.d): put in, refused when two rename a row, folded back. One test, seven steps (tests/simgen_checks.cmake).
  if(EXISTS "${CMAKE_SOURCE_DIR}/docs/behaviour/car-fields.tsv")   # the field tables are game-derived notes: not in the public source export
    add_test(NAME simgen_selftest
    COMMAND ${CMAKE_COMMAND} -DPYTHON=${Python3_EXECUTABLE} -DSOURCE=${CMAKE_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/simgen_checks.cmake)
  endif()
endif()

# The built release program holds nothing that a release must not (K10 P2, scripts/check_release_binary.py): none of cmake/forbidden_names.txt, no Tracy or PIX, only the allowed system DLLs, no embedded
# executable or PS2 program; with the user's disc, none of its bytes. Release presets only (the debug, profile and sanitiser builds hold Tracy, PIX or debug names on purpose); it reads the exe, so
# it needs the build done first. The self-test plants each forbidden thing in a copy of the exe and demands that the check finds it.
if(Python3_FOUND AND CMAKE_BUILD_TYPE STREQUAL "Release" AND TARGET kamata AND KAMATA_PLATFORM_WINDOWS)   # reads a PE file; the Mac's release check comes with the .app (K13 slice 13)
  add_test(NAME release_binary_check
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_release_binary.py $<TARGET_FILE:kamata>)
  add_test(NAME release_binary_check_selftest
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_release_binary.py $<TARGET_FILE:kamata> --selftest)
  add_test(NAME host_release_binary_disc
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/scripts/check_release_binary.py $<TARGET_FILE:kamata> --disc-only)
  set_tests_properties(host_release_binary_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
  set_tests_properties(release_binary_check release_binary_check_selftest PROPERTIES TIMEOUT 120)
endif()

# The loader's time and its determinism across thread counts (K2 gate), over the user's disc; skipped without one.
add_executable(kamata_load_time load_time_test.cpp)
target_link_libraries(kamata_load_time PRIVATE kamata_core kamata_assets kamata_load kamata_sim)
kamata_sim_target(kamata_load_time)
kamata_warnings(kamata_load_time)
kamata_sanitize(kamata_load_time)
add_test(NAME load_time COMMAND kamata_load_time)
set_tests_properties(load_time PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)
add_executable(kamata_load_whole_time load_whole_time_test.cpp)
target_link_libraries(kamata_load_whole_time PRIVATE kamata_core kamata_assets kamata_load kamata_sim)
kamata_sim_target(kamata_load_whole_time)
kamata_warnings(kamata_load_whole_time)
kamata_sanitize(kamata_load_whole_time)
add_test(NAME load_whole_time COMMAND kamata_load_whole_time)
set_tests_properties(load_whole_time PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 LABELS disc)

# The scenery objects (K3b W6, docs/behaviour/scenery-objects.md): the files over made-up data (the table of events, the pack's entries, the three lifts), the loader's refusals, and the pool's step.
kamata_add_test(assets_scenery_unit kamata_assets_scenery_tests SOURCES assets_scenery_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(scenery_unit kamata_scenery_tests SOURCES scenery_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(scenery_sound_unit kamata_scenery_sound_tests SOURCES scenery_sound_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(scenery_lamps_unit kamata_scenery_lamps_tests SOURCES scenery_lamps_test.cpp LIBS kamata_core kamata_sim)
kamata_add_test(load_scenery_unit kamata_load_scenery_tests SOURCES load_scenery_test.cpp LIBS kamata_core kamata_sim kamata_assets kamata_load)
kamata_add_test(assets_cinematic_unit kamata_assets_cinematic_tests SOURCES assets_cinematic_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(ui_cinematic_unit kamata_ui_cinematic_tests SOURCES ui_cinematic_test.cpp LIBS kamata_core kamata_view kamata_ui_cinematic)
kamata_add_test(assets_lha_unit kamata_assets_lha_tests SOURCES assets_lha_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_character_unit kamata_assets_character_tests SOURCES assets_character_test.cpp LIBS kamata_core kamata_assets)
# The main menu's figure pack (entry 0x328): the thin reader over made-up sections, and its structure on the user's disc (skipped without it).
kamata_add_test(assets_menu_figure_unit kamata_assets_menu_figure_tests SOURCES assets_menu_figure_test.cpp LIBS kamata_core kamata_assets)
kamata_add_test(assets_menu_figure_disc kamata_assets_menu_figure_disc_tests SOURCES assets_menu_figure_disc_test.cpp LIBS kamata_core kamata_assets)
set_tests_properties(assets_menu_figure_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS disc)

# The cinematic character against the oracle's capture C3 (docs/formats/CINEMATIC.md 7.5): the bones' matrices, the clocks of the vertex animations and the skinned positions, colours and environment coordinates, tick by tick. Skipped,
# never passed, without KAMATA_DISC_FOLDER (or KAMATA_DISC_CHD) and KAMATA_CINE_C3 (the capture folder: events.bin and ram.bin).
add_executable(kamata_cinematic_character_lockstep_tests cinematic_character_lockstep_test.cpp)
target_link_libraries(kamata_cinematic_character_lockstep_tests PRIVATE kamata_core kamata_assets kamata_view kamata_ui_cinematic)
target_link_libraries(kamata_cinematic_character_lockstep_tests PRIVATE kamata_load kamata_host_cinematic)
target_include_directories(kamata_cinematic_character_lockstep_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/tools/kamatatool)
target_compile_definitions(kamata_cinematic_character_lockstep_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
kamata_sim_target(kamata_cinematic_character_lockstep_tests)
kamata_warnings(kamata_cinematic_character_lockstep_tests)
kamata_sanitize(kamata_cinematic_character_lockstep_tests)
add_test(NAME cinematic_character_lockstep COMMAND kamata_cinematic_character_lockstep_tests)
set_tests_properties(cinematic_character_lockstep PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS disc)

# The cinematic character's animation and skinning over made-up data (src/ui/cinematic/character_rig.h, character_skin.h).
kamata_add_test(ui_cinematic_character_unit kamata_ui_cinematic_character_tests SOURCES ui_cinematic_character_test.cpp LIBS kamata_core kamata_view kamata_ui_cinematic)
# The skinning in lanes against the one-vertex program, every output bit (src/core/vec4_lanes.h, character_skin.cpp): as the project builds it, and with character_skin.cpp built for AVX2 (which has a fused multiply-add),
# test-only, like unit_avx2_fma: a contraction of the lanes' operations fails the second.
add_library(kamata_ui_skin_avx2 STATIC ${CMAKE_SOURCE_DIR}/src/ui/cinematic/character_skin.cpp)
target_include_directories(kamata_ui_skin_avx2 PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(kamata_ui_skin_avx2 PUBLIC kamata_core)
target_compile_options(kamata_ui_skin_avx2 PRIVATE ${KAMATA_FMA_PROBE_FLAGS})
kamata_sim_target(kamata_ui_skin_avx2)
kamata_warnings(kamata_ui_skin_avx2)
kamata_sanitize(kamata_ui_skin_avx2)
kamata_add_test(ui_character_skin_bits kamata_ui_character_skin_bits_tests SOURCES ui_character_skin_bits_test.cpp LIBS kamata_core kamata_ui_cinematic)
kamata_add_test(ui_character_skin_bits_avx2 kamata_ui_character_skin_bits_avx2_tests SOURCES ui_character_skin_bits_test.cpp LIBS kamata_core kamata_ui_skin_avx2)
# The main menu's figure: the poser over a made-up figure (the projection, the placement, the culling), and the host's figure on the user's disc against the stock frame's place (skipped without the disc).
kamata_add_test(ui_menu_figure_unit kamata_ui_menu_figure_tests SOURCES ui_menu_figure_test.cpp LIBS kamata_core kamata_view kamata_ui_cinematic)
kamata_add_test(host_menu_figure_disc kamata_host_menu_figure_disc_tests SOURCES host_menu_figure_disc_test.cpp LIBS kamata_host_race kamata_render_menu)
set_tests_properties(host_menu_figure_disc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS disc)

# K8: the menus' modules (docs/K8_PLAN.md 3.6). Each folder is one lane's.
foreach(_k8 career menu render_menu)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${_k8}/CMakeLists.txt)
    add_subdirectory(${_k8})
  endif()
endforeach()

# K8 U0c part 2: the pad driver's words (src/sim/pad_menu_words.h) over the pad input of every tick of the stock game's menu trace, both pad records compared at every tick. It reads the trace through the
# menus' reader library and is skipped (77), never passed, without KAMATA_MENU_TRACES. The same process then runs the negative control, which must see a counter that reads 41 where the game's reads
# 40 (until the test review of 2026-11-24 it was a test of its own, v1_pad_menu_trace_negative).
if(TARGET kamata_menu_trace)
  add_executable(kamata_pad_menu_trace_tests pad_menu_trace_test.cpp)
  target_link_libraries(kamata_pad_menu_trace_tests PRIVATE kamata_menu_trace kamata_core kamata_sim)
  target_include_directories(kamata_pad_menu_trace_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  target_compile_definitions(kamata_pad_menu_trace_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  kamata_sim_target(kamata_pad_menu_trace_tests)
  kamata_warnings(kamata_pad_menu_trace_tests)
  kamata_sanitize(kamata_pad_menu_trace_tests)
  add_test(NAME v1_pad_menu_trace COMMAND kamata_pad_menu_trace_tests)
  set_tests_properties(v1_pad_menu_trace PROPERTIES SKIP_RETURN_CODE 77 LABELS oracle-data)
endif()

# K8 H0: the game's menus in the host. `host_menus_run_pads` (no disc): the menus' pad mapping and driver. `host_menus_run_trace`: a --menus run (MenuRun over the pad driver, the flow screen, the host's services and tables) over the
# pad words of the walk W1's main menu span makes the frames the menu module makes by itself; skipped (77) without KAMATA_MENU_TRACES and KAMATA_DISC_FOLDER.
if(TARGET kamata_menu_trace)   # the menus' module is in the tree: both tests (the pad test needs no disc, but shares the executable)
  kamata_add_test(host_menus_run_pads kamata_host_menus_run_tests SOURCES host_menus_run_test.cpp LIBS kamata_host_race kamata_menu_trace)
  target_include_directories(kamata_host_menus_run_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  target_compile_definitions(kamata_host_menus_run_tests PRIVATE _CRT_SECURE_NO_WARNINGS KAMATA_MENU_WALKS_DIR="${CMAKE_SOURCE_DIR}/tests/menu/walks")
  add_test(NAME host_menus_run_trace COMMAND kamata_host_menus_run_tests --trace)
  set_tests_properties(host_menus_run_trace PROPERTIES SKIP_RETURN_CODE 77 LABELS oracle-data TIMEOUT 300)
  add_test(NAME host_menus_run_vs_hub COMMAND kamata_host_menus_run_tests --vs-hub)   # D2009: the hub of the VS menu's two-player race equals the oracle's at the first race tick
  set_tests_properties(host_menus_run_vs_hub PROPERTIES SKIP_RETURN_CODE 77 LABELS oracle-data TIMEOUT 300)
  # K8 menus V5 (D1334, docs/status/k8/menus-v5.md): Kamata's picture of each sampled screen at its walk's tick (the port's frame, drawn through the host's picture path), made by this tool and set against the
  # oracle's frame dumps by tools/study/k8/menus_v5_gate.py (the ctest `menus_v5`: skipped, 77, without KAMATA_MENU_TRACES, the disc or a GPU).
  if(TARGET kamata AND TARGET kamata_render_menu_support AND TARGET kamata_host_live)
    add_executable(kamata_menus_v5_frames host_menus_v5_frames.cpp menu/exe_image.cpp menu/walk_table.cpp menu/walk_run.cpp)
    target_link_libraries(kamata_menus_v5_frames PRIVATE kamata_host_live kamata_menu_trace kamata_render_menu_support kamata_core kamata_view kamata_ui_menus)
    target_include_directories(kamata_menus_v5_frames PRIVATE ${CMAKE_SOURCE_DIR}/tests)
    target_compile_definitions(kamata_menus_v5_frames PRIVATE KAMATA_MENU_WALKS_DIR="${CMAKE_SOURCE_DIR}/tests/menu/walks" _CRT_SECURE_NO_WARNINGS)
    kamata_sim_target(kamata_menus_v5_frames)
    kamata_warnings(kamata_menus_v5_frames)
    kamata_sanitize(kamata_menus_v5_frames)
    if(KAMATA_PLATFORM_WINDOWS AND EXISTS "${CMAKE_SOURCE_DIR}/tools/study/k8/menus_v5_gate.py")   # (the `py` launcher is Windows') a research script: not in the public source export
      add_test(NAME menus_v5 COMMAND py -I ${CMAKE_SOURCE_DIR}/tools/study/k8/menus_v5_gate.py --frames $<TARGET_FILE:kamata_menus_v5_frames> --threshold 8
             --known ${CMAKE_SOURCE_DIR}/tests/menu/v5_known_over.txt --sample ${CMAKE_SOURCE_DIR}/tests/menu/v5_sample.tsv --out ${CMAKE_BINARY_DIR}/menus_v5)
    set_tests_properties(menus_v5 PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900 LABELS "oracle-data;gpu;disc")
    endif()
  endif()
  add_test(NAME host_menus_run_browser COMMAND kamata_host_menus_run_tests --browser)   # K8 H1: the screen browser's keys over fake controls, on the disc's tables
  set_tests_properties(host_menus_run_browser PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 300)
  # K8 A1: the sound of the menus (docs/status/k8/a1.md): the owner's path headless over the host's menu sound.
  kamata_add_test(host_menu_sound kamata_host_menu_sound_tests SOURCES host_menu_sound_test.cpp LIBS kamata_host_race)
  target_compile_definitions(kamata_host_menu_sound_tests PRIVATE _CRT_SECURE_NO_WARNINGS)   # std::getenv for the disc path
  set_tests_properties(host_menu_sound PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 300)
  # K8 H3: the game's own pause in the race (docs/status/k8/h3.md): `--race` the player's race screen over the designed race, `--walk` the wrapped screen over walk W8's pad words and the trace's words.
  kamata_add_test(host_game_pause_race kamata_host_game_pause_tests SOURCES host_game_pause_test.cpp LIBS kamata_host_race kamata_menu_trace)
  target_include_directories(kamata_host_game_pause_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  target_compile_definitions(kamata_host_game_pause_tests PRIVATE _CRT_SECURE_NO_WARNINGS KAMATA_MENU_WALKS_DIR="${CMAKE_SOURCE_DIR}/tests/menu/walks")
  set_tests_properties(host_game_pause_race PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 600 PROCESSORS 8)
  add_test(NAME host_game_pause_walk COMMAND kamata_host_game_pause_tests --walk)
  set_tests_properties(host_game_pause_walk PROPERTIES SKIP_RETURN_CODE 77 LABELS oracle-data TIMEOUT 600)
  # K8, the ending (docs/status/k8/ending.md): `host::GameEnding` over the menus' state, the set-up and the staff roll to the end record, then a second entry left with Start (disc only).
  kamata_add_test(host_game_ending kamata_host_game_ending_tests SOURCES host_game_ending_test.cpp LIBS kamata_host_race)
  target_compile_definitions(kamata_host_game_ending_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_game_ending PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 600)
  # K8 H4: the game's own results after a race (docs/status/k8/h4.md): r4 finished at its first line crossing, the analysis replay, then RETRY, QUIT GP and REPLAY through `host::GameResults` over the menus' state.
  kamata_add_test(host_dev_win kamata_host_dev_win_tests SOURCES host_dev_win_test.cpp LIBS kamata_host_race)
  set_tests_properties(host_dev_win PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 600 PROCESSORS 8)
  kamata_add_test(host_game_results kamata_host_game_results_tests SOURCES host_game_results_test.cpp LIBS kamata_host_race)
  target_compile_definitions(kamata_host_game_results_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_game_results PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 600 PROCESSORS 8 ENVIRONMENT "KAMATA_R4_REPLAY=${KAMATA_R4_REPLAY};KAMATA_OWNER_K5_REPLAY=${KAMATA_OWNER_K5_REPLAY}")
  # Playtest 2 (docs/status/k8/playtest-2-flow.md): the whole flow with the game's menus, headless, to a finished round 1 (the owner's drive), its results and replay, NEXT Rd. and round 2's first ticks.
  kamata_add_test(host_flow_second_race kamata_host_flow_second_race_tests SOURCES host_flow_second_race_test.cpp LIBS kamata_host_race)
  target_compile_definitions(kamata_host_flow_second_race_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_flow_second_race PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 900 PROCESSORS 8 ENVIRONMENT "KAMATA_OWNER_K5_REPLAY=${KAMATA_OWNER_K5_REPLAY}")
  # Playtest 3: the owner's set-up (the "all" career preset, EXTRA's first class) to round 2, whose course card's music choice is moved and must be the race's track.
  add_test(NAME host_flow_owner_career COMMAND kamata_host_flow_second_race_tests --owner-career)
  # Playtest 3: the menus' Free Run and Time Attack from the owner's career, routed to their own races, stepped, and left through the game's pause back to the menus.
  add_test(NAME host_flow_mode_free_run COMMAND kamata_host_flow_second_race_tests --mode free-run)
  add_test(NAME host_flow_mode_time_attack COMMAND kamata_host_flow_second_race_tests --mode time-attack)
  set_tests_properties(host_flow_mode_free_run host_flow_mode_time_attack PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 900 PROCESSORS 8)
  set_tests_properties(host_flow_owner_career PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 900 PROCESSORS 8 ENVIRONMENT "KAMATA_OWNER_K5_REPLAY=${KAMATA_OWNER_K5_REPLAY}")
  # K8 R4 (D1448): the kit's frames along the recorded path, built at the five aspect ratios: no piece changes anchor between two ticks of one screen. Then, on the same menu setup, playtest 5: the page
  # slots (the round list's course picture) survive a change of the loaded list (until the test review of 2026-11-24 the test host_menu_layers_slots, a setup of its own).
  kamata_add_test(host_menu_anchor_scan kamata_host_menu_anchor_scan_tests SOURCES host_menu_anchor_scan_test.cpp LIBS kamata_host_race kamata_render_menu)
  target_include_directories(kamata_host_menu_anchor_scan_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  target_compile_definitions(kamata_host_menu_anchor_scan_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_menu_anchor_scan PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 300)
  # K8 R5: the opening's scene requests on the real kit frames (the walks do not compare a scene's words).
  kamata_add_test(host_menu_intro_scenes kamata_host_menu_intro_scenes_tests SOURCES host_menu_intro_scenes_test.cpp LIBS kamata_host_race kamata_render_menu)
  target_compile_definitions(kamata_host_menu_intro_scenes_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_menu_intro_scenes PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 300)
  # Playtest 4 (O4): the standings' points page reached with no race (host/results_jump.h).
  kamata_add_test(host_standings_jump kamata_host_standings_jump_tests SOURCES host_standings_jump_test.cpp LIBS kamata_host_race)
  target_compile_definitions(kamata_host_standings_jump_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_standings_jump PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 300)
  # The results scenes (docs/status/k8/results-scenes.md): the Duel's winner, Eat It's and the 99 Trial's trophies reached with no race (host/results_jump.h).
  kamata_add_test(host_results_jump kamata_host_results_jump_tests SOURCES host_results_jump_test.cpp LIBS kamata_host_race)
  target_compile_definitions(kamata_host_results_jump_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_tests_properties(host_results_jump PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 300)
endif()
if(TARGET kamata_menu_trace)   # playtest 4: the status report's turntable as facts (host/turntable_pose.h); the oracle pass reads the W7 trace with the camera block (run pt4-w7-cam)
  kamata_add_test(host_turntable_pose_unit kamata_host_turntable_pose_tests SOURCES host_turntable_pose_test.cpp LIBS kamata_host_race kamata_menu_trace)
  target_compile_definitions(kamata_host_turntable_pose_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  kamata_add_test(host_turntable_lamps_unit kamata_host_turntable_lamps_tests SOURCES host_turntable_lamps_test.cpp LIBS kamata_host_race kamata_menu_trace)
  target_compile_definitions(kamata_host_turntable_lamps_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  add_test(NAME host_turntable_lamps_oracle COMMAND kamata_host_turntable_lamps_tests --oracle)   # the trace under KAMATA_MENU_TRACES (pt4-w7-lamps/menu.kmtr)
  set_tests_properties(host_turntable_lamps_oracle PROPERTIES SKIP_RETURN_CODE 77 LABELS oracle-data TIMEOUT 120)
  add_test(NAME host_turntable_pose_oracle COMMAND kamata_host_turntable_pose_tests --oracle)   # the trace under KAMATA_MENU_TRACES, as the walks' (pt4-w7-cam/menu.kmtr)
  set_tests_properties(host_turntable_pose_oracle PROPERTIES SKIP_RETURN_CODE 77 LABELS oracle-data TIMEOUT 120)
  add_test(NAME host_turntable_frames_disc COMMAND kamata_host_turntable_pose_tests --frames)   # `readTurntableFrames` over the disc
  set_tests_properties(host_turntable_frames_disc PROPERTIES SKIP_RETURN_CODE 77 LABELS disc TIMEOUT 120)
endif()
