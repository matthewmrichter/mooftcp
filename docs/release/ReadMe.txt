MoofTCP 1.3
===========

MoofTCP is a replacement for MacTCP. Programs that use MacTCP
should work with it unchanged. It keeps its settings in its own
file and does not need MacTCP's.

It was developed in an emulator of a Mac Classic with 4 MB.
MoofTCP 1.0 was tested on a real Mac Classic (System 6.0.8,
4 MB, a BlueSCSI with DaynaPORT), and the speed-ups of 1.2 on
the same Mac with the MoofPort and DaynaPORT drivers. More DNS
and the netmask slider (1.2) were tested in the emulator only.
System 7 support (new in 1.3) is provisional: it was tested on
a real SE/30 with System 7.1, and in the emulator with 7.1,
7.1.1 and 7.5.3. Other Macs and adapters were not tried.
Please report problems.

Tested with MoofTCP 1.0 in the emulator: Flynn, Wikipedia
Reader, MacTCP Watcher, NCSA Telnet, Fetch and TurboGopher
(they connect and work). Eudora starts; its mail was not tried.
Later versions were tested with the Installer, MultiFinder with
two programs, a MacTCP call-by-call comparison (ApiProbe), the
memory check and the control panel; the programs above were
not all tried again.


NEW IN 1.3

System 7 (provisional). The Installer now works on System 7: it
moves MacTCP out of the Control Panels folder and MacTCP Prep
out of the Preferences folder, and Remove puts each one back
where it was. It also adds a small file, "MoofTCP DNR", to the
System Folder; programs on System 7 need it to look up names.
See SYSTEM 7 below. System 7 support was contributed by Jonty
Sewell.

On System 6 MoofTCP itself is the same as in 1.2. Update from
1.0, 1.1rc1 or 1.2 by running the 1.3 Installer and clicking
Install; your settings stay. MoofTCP still uses less system
memory than MacTCP.

1.2 added More DNS (name servers by domain, see MORE DNS
below), the netmask slider and the speed-ups (measurements in
the CHANGELOG on the project's web page).

To go back to 1.2 on System 6: click Remove in the 1.3
Installer first, then Install in the 1.2 Installer, and
restart. (The 1.2 Installer does not replace a newer MoofTCP.)
Your settings stay. On System 7 use the 1.3 Installer.


TWO VERSIONS: MOOFTCP AND MOOFTCP LITE

The Installer holds two versions of MoofTCP and installs the
one you pick with its box "Lite version (no DHCP)":

  - Box off (the normal choice): MoofTCP. It can get its
    address from a DHCP server (your router).
  - Box ticked: MoofTCP Lite (no DHCP). It saves about 5 KB of
    system memory. Choose it if you set a fixed IP address in
    the MoofTCP control panel. Leave it off if your network
    hands out addresses automatically (DHCP).

Both work the same way otherwise and keep the same settings
file. To switch from one to the other, open the Installer, set
the box the other way, click Install and restart; no Remove is
needed. (When MoofTCP Lite is installed, the box starts ticked.)
MoofTCP Lite uses the address saved in the settings even if
"Get the address by DHCP" was ticked in the other version. Its
control panel says "MoofTCP Lite does not support DHCP."; to
switch back, reinstall without the Lite option.


WHAT YOU NEED

  - A Mac with System 6.0.8 (the version tested most), or
    System 7 (provisional: see SYSTEM 7 below).
  - An Ethernet adapter on the SCSI bus that uses the DaynaPORT
    driver or the MoofPort driver (a BlueSCSI v2 Wi-Fi, for
    example). It is the only adapter MoofTCP was tested with.
  - Nothing else. You do not need MacTCP's settings; MoofTCP
    has its own.


INSTALL

  1. Open "MoofTCP Installer", leave the box "Lite version (no
     DHCP)" off (or tick it for MoofTCP Lite), and click Install.
  2. Restart the Mac.
  3. Open the Control Panel (Apple menu), then "MoofTCP" (on
     System 7: open "MoofTCP" in the System Folder). Fill in
     your IP address, subnet mask, router, DNS server and
     domain, and save. Restart again. (MoofTCP, not Lite: you can
     tick "Get the address by DHCP" instead of typing an address.
     MoofTCP Lite says "MoofTCP Lite does not support DHCP." in
     that place.) The slider under the subnet mask sets the mask
     too: drag it, or type the mask and the slider follows.

MORE DNS

"More DNS..." in the control panel holds up to three extra name
servers, each for a domain, like MacTCP's "Domain Name Server
Information". A name that ends in one of the domains (say
nas.home.lan for the domain home.lan) is looked up with that
server; other names use the DNS server in the panel. A domain of
"." means every name, for a backup server. If a server does not
answer, MoofTCP tries the next one that fits, then the panel's
DNS server. Click OK, then Save, and restart.

Until you save an address, MoofTCP stays "not configured" and
programs see that no network is set up. It needs no default
settings.

The Installer moves your MacTCP files into a folder called
"MacTCP (Disabled)" in the System Folder and puts the MoofTCP
file in the System Folder. On System 7 it adds "MoofTCP DNR"
there too: programs use it to look up names. Do not move
either file into Control Panels.


SYSTEM 7

System 7 support is provisional: it has had far less testing
than System 6. On System 7:

  - MoofTCP stays in the System Folder itself. To set the
    address, open "MoofTCP" there. Do not move it, or "MoofTCP
    DNR", into Control Panels: the Installer then stops and asks
    you to move it back. (A file dropped on the System Folder
    icon goes into Control Panels; drop it into the open System
    Folder window instead.)
  - MacTCP Ping 2.0 says "Cannot Open Resolver": it looks for
    the resolver only in Control Panels.
  - Not tested yet: System 7.5 on a real Mac, System 7.0, 32-bit
    addressing, virtual memory, and updating a MoofTCP 1.2 that
    was installed on System 7 before 1.3.


REMOVE

  1. Open "MoofTCP Installer" and click Remove (the same for
     both versions).
  2. Restart the Mac.

Remove deletes MoofTCP and puts your MacTCP files back where
they were. They come back exactly as they were when you
installed (MacTCP itself updates its own files every time it
starts, so they may differ from before only in that way).


WARNING

Never copy the "MoofTCP" file into the System Folder by hand next
to MacTCP. It wastes about 190 KB of system memory and MacTCP
stays active, so MoofTCP does nothing. Always use the Installer.


THINGS YOU MAY NOTICE

  - The Finder may show a wrong icon on the parked MacTCP file
    until you rebuild the Desktop (hold Command and Option while
    the Mac restarts).
  - If an install is interrupted (power loss, crash), there can
    be an empty "MacTCP (Disabled)" folder and no network. Run
    the Installer again; it repairs itself.


[BEGIN DIAGNOSTIC LOG TEXT: shipped only if DIAGLOG_TEXT=1 in scripts/release.conf]
REPORTING PROBLEMS

MoofTCP keeps a small diagnostic log of what it did (connections
opening and closing, retransmissions, dropped packets, failed
name lookups). It costs almost nothing and is on by default for
new settings. The switch is the "Diagnostic log" box in the
MoofTCP control panel, under the five fields; a change takes
effect after you restart.

If a program misbehaves (a connection hangs, a transfer stops, a
name does not resolve) but the Mac keeps running:

  1. Right after the problem, without restarting, run MoofDiag.
     It is one of the release-candidate test files; ask for it
     if you do not have it.
  2. MoofDiag writes a text file "MoofDiag.out" next to itself.
  3. Send that file with a short description: the program, what
     you did, and what happened.

The log lives in memory only. A crash or a restart erases it, so
after a crash it cannot help: then please send a photo of the
screen (or the MacsBug text, if you use MacsBug) and describe
what you were doing.
[END DIAGNOSTIC LOG TEXT]


KNOWN LIMITS

  - MoofTCP Lite has no DHCP: you must enter the address yourself.
  - No IPv6.
  - Tested only with the DaynaPORT and MoofPort Ethernet
    drivers.
  - System 7 support is provisional (see SYSTEM 7).
  - MoofTCP's timer has a once-a-second backup that runs only
    while a program calls the system (SystemTask). A program
    that waits in a MacTCP call on a quiet network does not, so
    a rare lost timer event then waits for the next packet.


NETWORK SETUP NOTE: APPLESHARE AT START-UP

AppleShare volumes set to open at start-up may not mount. At
start-up AppleShare finds the server with AppleTalk multicast
lookups (4 tries in about 2 seconds, no retry). On Wi-Fi these
are lost far more often than normal traffic. On the test
setup, with the server's Wi-Fi power saving on, about 1 boot
in 7 to 1 in 3 failed; with it off, none of 15 at night but up
to 1 in 3 at busy times of day. Stock MacTCP with the DaynaPORT
driver fails the same way. It is not caused by MoofTCP or
MoofPort. Open the volume from the Chooser; to make it rarer,
use a wired connection for the server or turn its Wi-Fi power
saving off.
