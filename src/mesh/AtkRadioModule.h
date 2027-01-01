#pragma once

#ifdef ATK_RADIO_AUTODETECT
#include <stdint.h>

// Which radio module path the boot probe found on ATK-MeshCombo, and which
// Pager variant the user confirmed (the probe cannot tell the 22 dBm E22 from
// the 1 W one). The device UI declares the same C functions and values in its
// own AtkRadioModule.h; keep both in step.
enum AtkRadioModulePath : uint8_t {
    ATK_RADIO_PATH_UNKNOWN = 0,
    ATK_RADIO_PATH_JUNIOR = 1, // Ra-01SH, crystal reference
    ATK_RADIO_PATH_PAGER = 2,  // E22-900M, TCXO
};

enum AtkPagerVariant : uint8_t {
    ATK_PAGER_UNCONFIRMED = 0,
    ATK_PAGER_22DBM = 1,
    ATK_PAGER_1W = 2,
};

// The path about to be probed: atkMaxDrive() needs it before the result is known.
void atkSetRadioProbePath(AtkRadioModulePath path);
void atkSetRadioModulePath(AtkRadioModulePath path);

extern "C" {
uint8_t atkRadioModulePath(void);
uint8_t atkPagerVariantGet(void);
bool atkPagerVariantSet(uint8_t variant);
// Highest lora.tx_power the radio will use in the selected region. The Pager 1W
// is held to the region limit by its real output, not by its drive.
int8_t atkMaxDrive(uint8_t pagerVariant);
}
#endif
