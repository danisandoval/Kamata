# Initial cache for release_check.ps1 only. FORCE also replaces stale paths on warm builds.
set(KAMATA_FUKAMI_DIR "" CACHE PATH "V0 is outside the release check" FORCE)
set(KAMATA_K6_ORACLE_OUT "$ENV{KAMATA_K6_ORACLE_OUT}" CACHE PATH "K6 recordings" FORCE)
foreach(key IN ITEMS CAMERA_TRACE CARDRAW_TABLE CINEMATIC_CARDS CINEMATIC_FX CINEMATIC_TRACE DEMO_TRACE
                     ORACLE_SOUND_R4 OWNER_K5_REPLAY R4_REPLAY SELECT_RACE_TRACE)
  set(KAMATA_${key} "$ENV{KAMATA_${key}}" CACHE FILEPATH "Release input KAMATA_${key}" FORCE)
endforeach()
