// MokaBot: allocation of DOOM's arrays in PSRAM (see doom_psram.h).
#include <string.h>
#include "esp_heap_caps.h"
#include "doom_psram.h"
#include "i_system.h"

void *doom_psram_calloc(size_t count, size_t size)
{
    void *p = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL)
    {
        I_Error("Out of PSRAM (%u bytes)", (unsigned)(count * size));
    }
    return p;
}

void R_Plane_PsramInit(void);
void D_Loop_PsramInit(void);
void R_Main_PsramInit(void);
void R_Bsp_PsramInit(void);
void R_Things_PsramInit(void);
void StatDump_PsramInit(void);
void Info_PsramInit(void);
void R_Draw_PsramInit(void);
void P_Maputl_PsramInit(void);

void doom_psram_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    R_Plane_PsramInit();
    D_Loop_PsramInit();
    R_Main_PsramInit();
    R_Bsp_PsramInit();
    R_Things_PsramInit();
    StatDump_PsramInit();
    Info_PsramInit();
    R_Draw_PsramInit();
    P_Maputl_PsramInit();
}
