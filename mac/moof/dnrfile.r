/* The resolver alone (type cdev, creator mtcp, the real "MacTCP DNR"'s). Built as "MacTCP DNR.bin";
 * the installer embeds its resource fork as 'MTDN' 128 (scripts/mkembed.py) and writes it on System 7
 * as "MoofTCP DNR" (mac/installer/inst_exec.c: System 7's resolver glue does not look for MoofTCP in
 * the System Folder). Tests also use it as "MacTCP DNR" (ApiProbe group D). Only `dnrp` 0 and the
 * version, which comes from the build (mt_version.r, scripts/mkvers.py) like the MoofTCP file's: the
 * long strings start with "MoofTCP DNR", and mkembed.py and scripts/relvers.py check the short one. */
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
