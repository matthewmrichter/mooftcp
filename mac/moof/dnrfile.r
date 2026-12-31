/* "MacTCP DNR": the resolver alone (type cdev, creator mtcp, the real file's). Tests use it as "MacTCP DNR"
 * (ApiProbe group D); the installer embeds its resource fork and writes it on System 7 as "MoofTCP DNR".
 * Only `dnrp` 0 and the version, which comes from the build (mt_version.r, scripts/mkvers.py). */
#include "MacTypes.r"
#include "mt_version.r"      /* generated in the build tree by scripts/mkvers.py (scripts/build-mac.sh) */
#include "dnrp.r"

resource 'vers' (1) {
    MT_VERS_BYTES, verUS,
    MT_VERS_STR,
    "MoofTCP DNR " MT_VERS_LONG
};

resource 'vers' (2) {
    MT_VERS_BYTES, verUS,
    MT_VERS_STR,
    "MoofTCP " MT_VERS_LONG
};
