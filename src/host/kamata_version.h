#pragma once
// The program's version: the one place. kamata.rc (the file's version resource), the log's first line, --version and --help, and scripts/package_release.py (the zip's name) all read it.
// Plain macros only, because the resource compiler reads this file too. Change the three numbers here and nowhere else.
#define KAMATA_VERSION_MAJOR 1
#define KAMATA_VERSION_MINOR 4
#define KAMATA_VERSION_PATCH 0

#define KAMATA_VERSION_TEXT_(a, b, c) #a "." #b "." #c
#define KAMATA_VERSION_TEXT__(a, b, c) KAMATA_VERSION_TEXT_(a, b, c)
#define KAMATA_VERSION_STRING KAMATA_VERSION_TEXT__(KAMATA_VERSION_MAJOR, KAMATA_VERSION_MINOR, KAMATA_VERSION_PATCH)
