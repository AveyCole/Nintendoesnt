#include "gfx.h"
#include "ui.h"
#include <gccore.h>
#include <wiiuse/wpad.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    gfx_init();
    WPAD_Init();
    WPAD_SetDataFormat(WPAD_CHAN_0, WPAD_FMT_BTNS_ACC_IR);
    WPAD_SetVRes(WPAD_CHAN_0, SCREEN_W, SCREEN_H);
    PAD_Init();

    ui_run();

    WPAD_Shutdown();
    return 0;
}
