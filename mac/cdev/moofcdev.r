/* moofcdev.r - the control panel part of the file "MoofTCP" (Plan 3 Task 8), included by
 * mac/moof/moof.r. Clean-room: the IDs and the resource set follow the Control Panel protocol
 * (Inside Macintosh V, "The Control Panel"): every resource of the panel is -4064 (owned IDs of a
 * cdev run -4064 .. -4033; the alerts are -4048/-4047, fixed IDs: CPanelID is the desk accessory's
 * own base, not ours, see cdev_main.c).
 *
 *   cdev -4064   the code (mac/cdev: cdev_start.s + cdev_main.c, position independent), locked
 *   mach -4064   0000 FFFF: the Control Panel asks the cdev (macDev), which says yes
 *   nrct -4064   the panel's area in the Control Panel window: one rectangle
 *   DITL -4064   the items, appended to the Control Panel's dialog, in window coordinates
 *   ALRT/DITL -4048   stop alert, OK          ALRT/DITL -4047   question, Save / Don't Save
 *   DLOG/DITL -4046   More DNS (1.2)          CNTL -4064   the netmask slider (1.2)
 *   BNDL/FREF -4064, 'ztcp' 0 (signature), ICN#/ics#/icl4/icl8/ics4/ics8 -4064 (icons.r)
 *   vers 1, vers 2
 */
#include "Retro68.r"
#include "Types.r"
#include "Dialogs.r"
#include "mt_version.r"      /* generated in the build tree by scripts/mkvers.py (scripts/build-mac.sh) */

#ifdef MT_NO_DHCP
#define MT_NAME "MoofTCP Lite"
#else
#define MT_NAME "MoofTCP"
#endif

type 'cdev' {
    RETRO68_CODE_TYPE
};

resource 'cdev' (-4064, locked) {
    dontBreakAtEntry, $$read("../cdev/MoofCdev.flt");
};

data 'mach' (-4064) {
    $"0000 FFFF"
};

/* count, then {top, left, bottom, right}: the area right of the icon list, -1..255 x 87..322 */
data 'nrct' (-4064) {
    $"0001 FFFF 0057 00FF 0142"
};

/* Item order is cdev_main.c's IT_* enum (Save added in the Task 8 fix round, the diagnostic-log
 * checkbox in Task 11b, the DHCP checkbox in Plan 4, the slider, its readout and More DNS in 1.2,
 * all appended so earlier item numbers stay).
 * Rows: the DHCP box on top, then label at x 95, field at x 186, 22 px apart, with the netmask
 * slider row between the mask and the router; the log box and More DNS share a row; the status
 * line, the two-line check line (which also carries the restart note: the note item 14 is empty
 * and off the panel since 1.2), and Revert, Save and the version along the bottom. MoofTCP Lite
 * replaces the DHCP box (item 18) with a static text in the same row; every other item is the
 * same in both variants. */
resource 'DITL' (-4064) {
    {
        {228, 95, 248, 160}, Button { enabled, "Revert" };
        {25, 186, 41, 314}, EditText { enabled, "" };
        {47, 186, 63, 314}, EditText { enabled, "" };
        {91, 186, 107, 314}, EditText { enabled, "" };
        {113, 186, 129, 314}, EditText { enabled, "" };
        {135, 186, 151, 314}, EditText { enabled, "" };
        {25, 95, 41, 180}, StaticText { disabled, "IP address" };
        {47, 95, 63, 180}, StaticText { disabled, "Subnet mask" };
        {91, 95, 107, 180}, StaticText { disabled, "Router" };
        {113, 95, 129, 180}, StaticText { disabled, "DNS server" };
        {135, 95, 151, 180}, StaticText { disabled, "Domain" };
        {176, 95, 192, 316}, StaticText { disabled, "" };
        {192, 95, 224, 316}, StaticText { disabled, "" };
        {0, 0, 0, 0}, StaticText { disabled, "" };
        {232, 250, 248, 320}, StaticText { disabled, "v" MT_VERS_STR };
        {228, 170, 248, 235}, Button { enabled, "Save" };
        {155, 93, 173, 222}, CheckBox { enabled, "Diagnostic log" };
#ifdef MT_NO_DHCP
        /* MoofTCP Lite (Rez -DMT_NO_DHCP): no DHCP box; the same item number says so instead */
        {3, 95, 19, 320}, StaticText { disabled, "MoofTCP Lite does not support DHCP." };
#else
        {2, 93, 20, 316}, CheckBox { enabled, "Get the address by DHCP" };
#endif
        {69, 186, 85, 314}, Control { enabled, -4064 };
        {69, 95, 85, 180}, StaticText { disabled, "Prefix" };
        {154, 228, 174, 316}, Button { enabled, "More DNS..." };
    }
};

/* The netmask slider: a horizontal scroll bar (procID 16), prefixes 8..30 (cdev_logic.h
 * CDL_PREFIX_MIN/MAX); the rectangle is the DITL item's. */
/* Retro68's multiversal RIncludes have no 'CNTL' type (Inside Macintosh I, Control Manager). */
type 'CNTL' {
    rect;
    integer;                                /* value */
    byte invisible = 0, visible = 255;
    fill byte;
    integer;                                /* max */
    integer;                                /* min */
    integer scrollBarProc = 16;             /* procID */
    longint;                                /* refCon */
    pstring;                                /* title */
};

resource 'CNTL' (-4064) {
    {69, 186, 85, 314}, 24, visible, 30, 8, scrollBarProc, 0, ""
};

/* More DNS (1.2): name servers by domain, MacTCP's "Domain Name Server Information". Items:
 * OK, Cancel, the explanation, two column heads, then domain / server per row (tab order), and
 * the check line. cdev_main.c's MD_* enum. */
resource 'DLOG' (-4046) {
    {60, 70, 286, 450}, dBoxProc, invisible, noGoAway, 0, -4046, "", alertPositionMainScreen
};

resource 'DITL' (-4046) {
    {
        {198, 290, 218, 360}, Button { enabled, "OK" };
        {198, 205, 218, 275}, Button { enabled, "Cancel" };
        {8, 14, 72, 366}, StaticText { disabled,
            "Names that end in a domain below are looked up with its server; other names with the "
            "DNS server in the control panel. A domain of \".\" means every name." };
        {74, 14, 90, 200}, StaticText { disabled, "Domain" };
        {74, 230, 90, 366}, StaticText { disabled, "Server" };
        {94, 17, 110, 215}, EditText { enabled, "" };
        {94, 233, 110, 363}, EditText { enabled, "" };
        {118, 17, 134, 215}, EditText { enabled, "" };
        {118, 233, 134, 363}, EditText { enabled, "" };
        {142, 17, 158, 215}, EditText { enabled, "" };
        {142, 233, 158, 363}, EditText { enabled, "" };
        {162, 14, 194, 366}, StaticText { disabled, "" };
    }
};

resource 'ALRT' (-4048) {
    {50, 40, 196, 472},
    -4048,
    {
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1
    },
    alertPositionMainScreen
};

resource 'DITL' (-4048) {
    {
        {114, 352, 134, 417}, Button { enabled, "OK" };
        {10, 70, 106, 420}, StaticText { disabled, "^0" };
    }
};

resource 'ALRT' (-4047) {
    {50, 40, 196, 472},
    -4047,
    {
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1
    },
    alertPositionMainScreen
};

resource 'DITL' (-4047) {
    {
        {114, 337, 134, 417}, Button { enabled, "Save" };
        {114, 237, 134, 327}, Button { enabled, "Don't Save" };
        {10, 70, 106, 420}, StaticText { disabled, "^0" };
    }
};

resource 'FREF' (-4064) {
    'cdev', 0, ""
};

resource 'BNDL' (-4064) {
    'ztcp', 0,
    {
        'ICN#', { 0, -4064 };
        'FREF', { 0, -4064 }
    }
};

/* The owner (signature) resource of creator 'ztcp': a version string, as is customary. */
type 'ztcp' { pstring; };
resource 'ztcp' (0) { MT_NAME " " MT_VERS_STR };

#include "icons.r"

/* The version comes from the build (mt_version.r, scripts/mkvers.py: MT_VERSION, else a development
 * version from git): the short string is the same in both variants (scripts/relvers.py checks it is the
 * release's); the long strings name the variant: "MoofTCP Lite 1.3" in Lite (Get Info shows them). */
resource 'vers' (1) {
    MT_VERS_BYTES, verUS,
    MT_VERS_STR,
    MT_NAME " " MT_VERS_LONG
};

resource 'vers' (2) {
    MT_VERS_BYTES, verUS,
    MT_VERS_STR,
    MT_NAME " " MT_VERS_LONG
};
