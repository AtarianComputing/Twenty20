/*
 * Twenty20: a backup program for FreeMiNT and MagiC.
 *
 * Milestone 0 stub: starts as a GEM application, says who it is, quits.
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
#include <gem.h>
#include <stdio.h>

#include "version.h"

int main(void)
{
    char msg[200];

    if (appl_init() < 0)
        return 1;

    snprintf(msg, sizeof msg,
             "[1][ " T20_NAME " " T20_VERSION " | | " T20_TAGLINE " | "
             "| This is a development build. ][ OK ]");
    graf_mouse(ARROW, NULL);
    form_alert(1, msg);

    appl_exit();
    return 0;
}
