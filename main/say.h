// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// What a person reads when the show cannot start (host/say.c draws each of these on the PC). At most 44 letters fit in a line.
#pragma once
#define SAY_TITLE   "Masagin"
#define SAY_BACK    "Press any key to go back"
#define SAY_NO_CARD "There is no SD card, or it cannot be read.\n\nThe show and its music are on the card. Put the card in and start Masagin again."
#define SAY_MEMORY  "There is not enough memory for the show.\n\nSwitch the badge off and on, and start Masagin again."
#define SAY_SOUND   "The sound does not start, and the show follows the music.\n\nSwitch the badge off and on, and start Masagin again."
#define SAY_FILE    "The file %s %s\n\nInstall Masagin again from the app repository, on the SD card. Or copy loader.dat, masagin.dat and masagin.ogg to the folder masagin on the card. They are here:\ngithub.com/annejan/tanmatsu-masagin"
#define SAY_GONE    "is not on the SD card."
#define SAY_READ    "cannot be read to its end."
#define SAY_BROKEN  "is damaged."
