# What the menus keep as data, over the user's own disc: `kamatatool menu-art` reads the sprite table, the fonts, the colour table, the layout blocks and the backdrops, plays the menu loader's
# picture uploads and counts which sprites and fonts they give a picture, asserting the counts and the digest (docs/status/k8/r.md).
# Usage: cmake -DTOOL=<kamatatool> -P menu_art_disc_tests.cmake
# The disc is the user's and is not in the repository: KAMATA_DISC_FOLDER names the extracted files, KAMATA_DISC_CHD the CHD image. With neither set the test is skipped (ctest shows it as skipped
# through SKIP_REGULAR_EXPRESSION), never passed. KAMATA_MENU_TRACES (the oracle's output folder) adds the colour table's check against walk W1's trace (k8-w1-a/menu.kmtr); a trace that is not there is
# said and the rest runs (the trace check is then not run: the line says so).
if(NOT TOOL)
  message(FATAL_ERROR "TOOL not set")
endif()
set(folder "$ENV{KAMATA_DISC_FOLDER}")
set(chd "$ENV{KAMATA_DISC_CHD}")
if(NOT folder AND NOT chd)
  message("KAMATA_SKIP: set KAMATA_DISC_FOLDER (the extracted disc) or KAMATA_DISC_CHD (the CHD image) to run the menu art disc test")
  return()
endif()
if(folder)
  set(disc "${folder}")
else()
  set(disc "${chd}")
endif()
set(expected --expect colours=256 --expect sprites=223 --expect sprites_resolved=217 --expect sprites_ambiguous=116 --expect sprites_unresolved=6
             --expect fonts=21 --expect fonts_with_picture=19 --expect sources=84 --expect sheets=1664 --expect digest=e60cca7c8b63b597
             --expect race_rows=46 --expect race_rows_resolved=46 --expect race_sheet_pictures=8
             --expect race_box_plates=24 --expect race_courses=7 --expect race_course_names=7)   # K8 music player: the player's box and tile rows 0x118 to 0x121 of the HUD's table after the results' (`playerFiles`), resolved like them (48 sheets more); before: 1609, 83289fffed09f8c4, 36 rows   # K8 results scenes: the results' box rows 0x10B and 0x10C of the HUD's table after the race-side table's 34 (`resultBoxRows`), resolved like them (14 sheets more); before: 1595, eb3b4a34d3672a41, 34 rows   # K8 U6: the column pictures of sprites 0x20 (class plates, 8 rows) and 0x1F (course plates, 16 rows), `MenuRelease::cellColumns` (2 sheets more); before: 1593, 105ac46a8d6a209a   # K8 R7: the 24 title plates' and the 7 course files' pictures (31 sheets more); before: 1562, 70881896e0328a61   # K8 R6: the race-side table's 34 rows and the race sheet resolved like the sprites (410 sheets more); before: 1152, a6000821af4ce925   # R2: the mode band's sprite 0x2A has no static picture (its picture is made at run time) and the shifted sprite 0x1E has a strip of 12 cells instead of its one cell: two resolved sprites fewer; before: 219, 117, 4, 1152, ed2f18b3bd244f53
set(trace_file "$ENV{KAMATA_MENU_TRACES}/k8-w1-a/menu.kmtr")
set(trace_args)
if(DEFINED ENV{KAMATA_MENU_TRACES} AND EXISTS "${trace_file}")
  set(trace_args --trace "${trace_file}" --expect colour_fetches=182908 --expect colour_exact=101105 --expect colour_alpha_only=36080 --expect colour_unmatched=45723 --expect colour_ids_never_matched=9
      --expect text_calls=24733 --expect text_in_executable=1642 --expect text_distinct=7 --expect text_unreadable=0 --expect text_digest=1c860e64eb161b8b)
else()
  message("the colour table is not checked against a trace: KAMATA_MENU_TRACES does not name a folder holding k8-w1-a/menu.kmtr")
endif()
# The course card's 14 3D scenes (K8 U6, docs/formats/COURSE_CARD.md): every file read, the counts and the digest of the points, rows and vertices.
execute_process(COMMAND ${TOOL} course-card ${disc} --expect scenes=14 --expect points=27590 --expect rows=468 --expect strips=165267 --expect vertices=749178 --expect digest=cd429af619db42f5 --expect route_strips=4794 --expect route_vertices=35008 --expect route_digest=c14ec5b7b47e8a31 --expect names=11 --expect names_digest=7724b7893f7deff7
                RESULT_VARIABLE card_rc OUTPUT_VARIABLE card_out ERROR_VARIABLE card_err)
message("course card scenes of ${disc}:
${card_out}${card_err}")
if(NOT card_rc EQUAL 0)
  message(FATAL_ERROR "kamatatool course-card exited ${card_rc}")
endif()

execute_process(COMMAND ${TOOL} menu-art ${disc} --threads 8 ${trace_args} ${expected} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("menu art of ${disc} on 8 threads:
${out}${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kamatatool menu-art exited ${rc}")
endif()
# The same art on one thread (D1952: the sources are played in parallel and built in their order, so the digest does not depend on the thread count).
execute_process(COMMAND ${TOOL} menu-art ${disc} --threads 1 ${expected} RESULT_VARIABLE rc1 OUTPUT_VARIABLE out1 ERROR_VARIABLE err1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "kamatatool menu-art --threads 1 exited ${rc1}:
${out1}${err1}")
endif()

# The stock trace of version 2 (k8-w1-v2) holds each colour fetch's returned word: every fetch's word has the table's red, green and blue (146,645 equal, 36,164 with the alpha a fade lowered), so all
# 47 colour ids are proven, the nine that version 1 could not show among them.
set(v2_file "$ENV{KAMATA_MENU_TRACES}/k8-w1-v2/menu.kmtr")
if(DEFINED ENV{KAMATA_MENU_TRACES} AND EXISTS "${v2_file}")
  execute_process(COMMAND ${TOOL} menu-art ${disc} --trace "${v2_file}" --expect colour_fetches=182809 --expect colour_returned=182809 --expect colour_exact=146645 --expect colour_alpha_only=36164
                          --expect colour_unmatched=0 --expect colour_ids_never_matched=0 RESULT_VARIABLE rc2 OUTPUT_VARIABLE out2 ERROR_VARIABLE err2)
  message("menu art against the version 2 trace:
${out2}${err2}")
  if(NOT rc2 EQUAL 0)
    message(FATAL_ERROR "kamatatool menu-art --trace (version 2) exited ${rc2}")
  endif()
endif()
