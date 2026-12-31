/* The resolver alone (type cdev, creator mtcp, the real "MacTCP DNR"'s). Built as "MacTCP DNR.bin";
 * the installer embeds its resource fork as 'MTDN' 128 (scripts/mkembed.py) and writes it on System 7
 * as "MoofTCP DNR" (mac/installer/inst_exec.c: System 7's resolver glue does not look for MoofTCP in
 * the System Folder). Tests also use it as "MacTCP DNR" (ApiProbe group D). Only `dnrp` 0 and the
 * version: the short strings are the release version (scripts/relvers.py, like the MoofTCP file's in
 * mac/cdev/moofcdev.r), the long strings start with "MoofTCP DNR". */
#include "MacTypes.r"
#include "dnrp.r"

resource 'vers' (1) {
    0x01, 0x20, release, 0x00, verUS,
    "1.2",
    "MoofTCP DNR 1.2"
};

resource 'vers' (2) {
    0x01, 0x20, release, 0x00, verUS,
    "1.2",
    "MoofTCP 1.2"
};
