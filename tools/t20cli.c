/*
 * t20cli: command-line front end to the Twenty20 engine.
 * Builds as T20CLI.TTP for the Atari and as a plain binary on Linux.
 *
 * Milestone 0 stub: only --version and --help.
 *
 * Copyright (C) 2026 AtarianComputing
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include <stdio.h>
#include <string.h>

#include "../src/version.h"

static void usage(FILE *f)
{
    fprintf(f,
            "usage: t20cli --version\n"
            "       t20cli --help\n"
            "\n"
            "Backup and restore commands arrive in later versions.\n");
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("%s %s\n", T20_NAME, T20_VERSION);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        printf("%s %s: %s\n\n", T20_NAME, T20_VERSION, T20_TAGLINE);
        usage(stdout);
        return 0;
    }
    usage(stderr);
    return 2;
}
