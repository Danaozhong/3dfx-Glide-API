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

/* First two bytes of a PCI expansion ROM image */
#define HWC_BIOS_ROM_SIGNATURE0 0x55
#define HWC_BIOS_ROM_SIGNATURE1 0xaa

/* Value of a table pointer in erased flash */
#define HWC_BIOS_NO_PTR 0xffff

/* PCI expansion ROM header offsets */
#define HWC_BIOS_PCIR_PTR_OFFSET 0x18
#define HWC_BIOS_PCIR_VPD_OFFSET 0x08

/* PCI VPD resource tags */
#define HWC_BIOS_VPD_TAG_ID      0x82
#define HWC_BIOS_VPD_TAG_RO      0x90

/* Maximum length of a parsed VPD string field, including NUL terminator */
#define HWC_BIOS_VPD_STR_LEN     64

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

typedef struct hwcBiosVpd_s {
  char id[HWC_BIOS_VPD_STR_LEN];           /* VPD identifier, e.g. "3Dfx VPD" */
  char partNumber[HWC_BIOS_VPD_STR_LEN];   /* PN, e.g. "0846001" */
  char engChange[HWC_BIOS_VPD_STR_LEN];    /* EC, e.g. "J00" */
  char serialNumber[HWC_BIOS_VPD_STR_LEN]; /* SN, e.g. "F260971000007BMQRE" */
  char releaseLevel[HWC_BIOS_VPD_STR_LEN]; /* RL, e.g. "1.05" */
} hwcBiosVpd;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Frequency of a PLL.
 * @param[in] pll Value of the pllCtrl0/1/2 register.
 * @return The frequency in kHz.
 */
FxU32 hwcBiosPllToKHz(FxU32 pll);

/**
 * @brief Reads the OEM configuration table from a ROM image.
 * @param[in] rom The ROM image.
 * @param[in] romSize Size of @p rom in bytes.
 * @param[in] isNapalm FXTRUE for the Voodoo4/5 table, which also contains
 * tmuGbeInit.
 * @param[out] cfg The register values of the table.
 * @return FXFALSE if the image has no table, or if the table looks like
 * garbage, e.g. a memory clock outside HWC_BIOS_MIN_MEM_CLOCK and
 * HWC_BIOS_MAX_MEM_CLOCK.
 */
FxBool hwcBiosParseCfg(const FxU8 *rom, FxU32 romSize, FxBool isNapalm,
                       hwcBiosCfg *cfg);

/**
 * @brief Reads the PCI Vital Product Data (VPD) block from a ROM image.
 *
 * Follows the PCI Data Structure ("PCIR") pointer at offset 0x18 and its VPD
 * pointer at PCIR+0x08 to parse the 3dfx VPD identifier and read-only fields
 * (PN, EC, SN, RL). Leading and trailing spaces are trimmed.
 *
 * @param[in] rom The ROM image.
 * @param[in] romSize Size of @p rom in bytes.
 * @param[out] vpd Parsed VPD fields (zero-initialized on entry).
 * @return FXTRUE if a valid VPD block was found and parsed, FXFALSE otherwise.
 */
FxBool hwcBiosParseVpd(const FxU8 *rom, FxU32 romSize, hwcBiosVpd *vpd);

#ifdef __cplusplus
}
#endif

#endif /* HWCBIOS_H */
