#include "AtkRadioModule.h"

#ifdef ATK_RADIO_AUTODETECT
#include <Preferences.h>
#include <atomic>

#include "MeshRadio.h"
#include "NodeDB.h"

namespace
{
constexpr const char *kNamespace = "atk_radio";
constexpr const char *kPagerVariantKey = "pager_var";
constexpr int8_t kChipMaxDrive = 22;

// Pager 1W output per drive in 0.1 dBm, highest first: bench measurements, -1
// interpolated. Drive 22 read 30.5 and counts as the module's nominal 30 dBm.
// Drive 0 (10.6 dBm) is left out because lora.tx_power 0 means Auto.
struct PagerOutput {
    int8_t drive;
    int16_t deciDbm;
};
constexpr PagerOutput kPager1WOutput[] = {{22, 300}, {15, 267}, {10, 259}, {9, 209}, {8, 184}, {7, 175}, {5, 163},
                                          {3, 158},  {2, 121},  {1, 113},  {-1, 94}, {-5, 48}, {-9, 16}};

constexpr int8_t pager1WMaxDrive(uint8_t limitDbm)
{
    for (const auto &point : kPager1WOutput)
        if (point.deciDbm <= limitDbm * 10)
            return point.drive;
    return -9;
}
// every limit in the region table
static_assert(pager1WMaxDrive(36) == 22 && pager1WMaxDrive(30) == 22 && pager1WMaxDrive(27) == 15 && pager1WMaxDrive(24) == 9 &&
                  pager1WMaxDrive(23) == 9 && pager1WMaxDrive(20) == 8 && pager1WMaxDrive(19) == 8 && pager1WMaxDrive(14) == 2 &&
                  pager1WMaxDrive(13) == 2 && pager1WMaxDrive(10) == -1,
              "Pager 1W drive exceeds a region limit");

constexpr uint8_t kVariantNotLoaded = 0xff;

std::atomic<uint8_t> modulePath{ATK_RADIO_PATH_UNKNOWN};
std::atomic<uint8_t> probePath{ATK_RADIO_PATH_UNKNOWN};
std::atomic<uint8_t> pagerVariant{kVariantNotLoaded};

bool isValidVariant(uint8_t variant)
{
    return variant == ATK_PAGER_UNCONFIRMED || variant == ATK_PAGER_22DBM || variant == ATK_PAGER_1W;
}

uint8_t loadVariant()
{
    Preferences prefs;
    uint8_t variant = ATK_PAGER_UNCONFIRMED;
    if (prefs.begin(kNamespace, true)) {
        variant = prefs.getUChar(kPagerVariantKey, ATK_PAGER_UNCONFIRMED);
        prefs.end();
    }
    return isValidVariant(variant) ? variant : static_cast<uint8_t>(ATK_PAGER_UNCONFIRMED);
}

bool storeVariant(uint8_t variant)
{
    Preferences prefs;
    if (!prefs.begin(kNamespace, false))
        return false;
    const bool ok = prefs.putUChar(kPagerVariantKey, variant) == sizeof(uint8_t);
    prefs.end();
    return ok;
}

// Power limit of the selected region, 0 for none. Read from the config because
// the UI asks before myRegion is set.
uint8_t regionPowerLimit()
{
    const auto region = config.lora.region;
    const RegionInfo *r = regions;
    while (r->code != meshtastic_Config_LoRaConfig_RegionCode_UNSET && r->code != region)
        r++;
    return r->powerLimit;
}
} // namespace

void atkSetRadioProbePath(AtkRadioModulePath path)
{
    probePath.store(path);
}

void atkSetRadioModulePath(AtkRadioModulePath path)
{
    modulePath.store(path);
}

extern "C" uint8_t atkRadioModulePath(void)
{
    return modulePath.load();
}

extern "C" uint8_t atkPagerVariantGet(void)
{
    uint8_t variant = pagerVariant.load();
    if (variant == kVariantNotLoaded) {
        variant = loadVariant();
        pagerVariant.store(variant);
    }
    return variant;
}

extern "C" bool atkPagerVariantSet(uint8_t variant)
{
    if (!isValidVariant(variant) || !storeVariant(variant))
        return false;
    pagerVariant.store(variant);
    return true;
}

extern "C" int8_t atkMaxDrive(uint8_t pagerVariant)
{
    const uint8_t limit = regionPowerLimit();
    if (limit == 0 || owner.is_licensed)
        return kChipMaxDrive;
    // A Pager not known to be the 22 dBm one counts as 1W. Every other module puts
    // out what it is set to.
    if (probePath.load() != ATK_RADIO_PATH_JUNIOR && pagerVariant != ATK_PAGER_22DBM)
        return pager1WMaxDrive(limit);
    return limit < kChipMaxDrive ? static_cast<int8_t>(limit) : kChipMaxDrive;
}
#endif
