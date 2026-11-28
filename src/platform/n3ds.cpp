#include "platform/n3ds.h"

#include <3ds.h>
#include <cstdio>

namespace platform {

bool isNew3DS() {
    bool n3ds = false;
    // APT_CheckNew3DS reports false (and returns an error) on Old 3DS kernels.
    if (R_FAILED(APT_CheckNew3DS(&n3ds))) return false;
    return n3ds;
}

void showOld3DSMessageAndWait() {
    PrintConsole top, bottom;
    consoleInit(GFX_TOP, &top);
    consoleInit(GFX_BOTTOM, &bottom);

    consoleSelect(&top);
    printf("\x1b[9;2H\x1b[35mHM3DS\x1b[0m");
    printf("\x1b[11;2HThis game needs a New Nintendo 3DS,");
    printf("\x1b[13;2HNew 3DS XL or New 2DS XL.");
    printf("\x1b[16;2HThis system is an original 3DS / 2DS,");
    printf("\x1b[18;2Hwhich does not have enough CPU or RAM.");

    consoleSelect(&bottom);
    printf("\x1b[13;6HPress START to exit.");

    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
}

void enableSpeedup() {
    osSetSpeedupEnable(true);
}

} // namespace platform
