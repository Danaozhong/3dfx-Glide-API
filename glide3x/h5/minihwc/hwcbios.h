/*
** hwcbios.h - the OEM configuration table of the Voodoo3/4/5 video BIOS
**
** The BIOS initializes the card at POST from a table of register values in
** its ROM. When the BIOS did not run (secondary card, UEFI without CSM, or a
** non-x86 machine), Glide reads the table itself and boots the card with it.
*/
#ifndef HWCBIOS_H
#define HWCBIOS_H

#include <3dfx.h>

/* ROM offset of the pointer to the ROM configuration table, whose first
 * entry points to the OEM configuration table. */
#define HWC_BIOS_CFG_PTR_OFFSET 0x50

/* Offsets in the OEM configuration table */
#define HWC_BIOS_CFG_PCIINIT0   0x00
#define HWC_BIOS_CFG_MISCINIT0  0x04
#define HWC_BIOS_CFG_MISCINIT1  0x08
#define HWC_BIOS_CFG_DRAMINIT0  0x0c
#define HWC_BIOS_CFG_DRAMINIT1  0x10
#define HWC_BIOS_CFG_AGPINIT0   0x14
#define HWC_BIOS_CFG_PLLCTRL1   0x18
#define HWC_BIOS_CFG_PLLCTRL2   0x1c
#define HWC_BIOS_CFG_SGRAMMODE  0x20
/* Voodoo4/5 only, not dword aligned */
#define HWC_BIOS_CFG_TMUGBEINIT 0x32

/* Memory clock range accepted from the table, in kHz. Higher clocks can
 * damage the board. */
#define HWC_BIOS_MIN_MEM_CLOCK  40000
#define HWC_BIOS_MAX_MEM_CLOCK 200000

typedef struct hwcBiosCfg_s {
  FxU32 pciInit0;
  FxU32 miscInit0;
  FxU32 miscInit1;
  FxU32 dramInit0;
  FxU32 dramInit1;
  FxU32 agpInit0;
  FxU32 pllCtrl1;     /* memory clock */
  FxU32 pllCtrl2;     /* 0 if the board does not set it */
  FxU32 sgramMode;    /* SGRAM/SDRAM mode register */
  FxBool hasTmuGbeInit;
  FxU32 tmuGbeInit;
} hwcBiosCfg;

#ifdef __cplusplus
extern "C" {
#endif

/* Frequency of a pllCtrl register value in kHz */
FxU32 hwcBiosPllToKHz(FxU32 pll);

/* Reads the OEM configuration table from the ROM image rom of romSize bytes.
 * isNapalm selects the Voodoo4/5 table, which also contains tmuGbeInit.
 * Fails if the image has no table, or if the table looks like garbage. */
FxBool hwcBiosParseCfg(const FxU8 *rom, FxU32 romSize, FxBool isNapalm,
                       hwcBiosCfg *cfg);

#ifdef __cplusplus
}
#endif

#endif /* HWCBIOS_H */
