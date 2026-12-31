# MoofTCP

**A modern, memory-lean replacement for MacTCP on 68k Macs running System 6.**

[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform: System 6 / 68000](https://img.shields.io/badge/platform-System%206%20%2F%2068000-lightgrey.svg)
![Version 1.2](https://img.shields.io/badge/version-1.2-brightgreen.svg)

MoofTCP is a drop-in replacement for Apple's MacTCP. Programs written for MacTCP run on it unchanged, but
underneath it is a fresh TCP/IP stack written from scratch in portable C, with its own control panel, installer
and DHCP client. It was built for a Mac Classic with 4 MB of RAM, so every byte counts. Target OS is System
6.0.8, but there is provisional support for System 7.

![The MoofTCP control panel](docs/images/panel.png)

## Why?

MacTCP is wonderful, but it is old and closed, and on a 4 MB Mac Classic with a SCSI Wi-Fi/Ethernet adapter like
BlueSCSI it is hungry for memory and awkward to set up. MoofTCP aims, in this order, for:

1. **Reliability.** No hangs, no leaks, no surprises when apps quit.
2. **Low latency** for interactive use, like typing in a telnet session.
3. **Throughput**, for handling quasi-modern use cases.

...all while using **no more resident memory than MacTCP does**.

## Features

- **Drop-in compatible.** Implements the MacTCP `.IPP` driver interface (TCP, UDP, ICMP echo) and the `dnrp`
  name resolver. Your existing MacTCP programs just work.
- **DHCP or a fixed address.** Pick either in the control panel. Don't need to manage static IP anymore. For a
  fixed address, a slider sets the subnet mask by prefix length, or you can type it.
- **Name servers by domain.** Like MacTCP's "Domain Name Server Information": names in a domain (a work or
  home-lab domain, say) go to that domain's own DNS server, and a server that does not answer falls back to the
  next one.
- **MoofTCP Lite.** A build without DHCP that saves about 5 KB of system memory, for tight machines. One
  installer holds both; a checkbox picks which one.
- **A friendly installer.** It moves MacTCP's files aside, installs MoofTCP, and its Remove button puts
  everything back exactly as it was. An interrupted install repairs itself.
- **MultiFinder-aware.** Quitting an app that had connections open cleans up after it.
- **Built-in diagnostics.** An optional in-memory log and a small `MoofDiag` tool for bug reports.
- **A portable core.** The TCP/IP stack in `core/` has no `malloc` and no global state, and is tested on the
  desktop with sanitizers and fuzzers.

## Screenshots

| Installer                                   | More DNS                                         | MoofTCP Lite panel                            |
| ------------------------------------------- | ------------------------------------------------ | --------------------------------------------- |
| ![The installer](docs/images/installer.png) | ![The More DNS dialog](docs/images/more-dns.png) | ![The Lite panel](docs/images/panel-lite.png) |

## Quick start

1. Download `MoofTCP-1.2.dsk`, `MoofTCP-1.2.hqx` or `MoofTCP-1.2.sit` from the
   [Releases](../../releases) page and get it onto your Mac (a BlueSCSI shared folder works well).
2. Open **MoofTCP Installer**, leave **Lite version (no DHCP)** unticked, and click **Install**.
3. Restart the Mac.
4. Open **Control Panels, MoofTCP**, enter your IP address, mask, router and DNS server (or tick
   **Get the address by DHCP**), and save. On System 7, MoofTCP is in the System Folder itself: open it there.
5. Restart again. You're online.

To go back to MacTCP, run the installer and click **Remove**. The `Read Me` file in the release has the
details, including how to switch between MoofTCP and MoofTCP Lite.

StuffIt Lite 3.6 is tested as working for expanding the `.hqx` packages.

### What you need

- A 68k Mac with **System 6.0.8** (the version it was tested on). Please report back if it works on other versions!
- **System 7** support is provisional; see [Compatibility](#compatibility). Thanks to Jonty Sewell ([@jonty-comp](https://github.com/jonty-comp)) for the contribution.
- An Ethernet adapter that provides the `.ENET0` driver, such as a **BlueSCSI v2 WiFi with DaynaPORT**. MoofTCP
  does not include an Ethernet driver.

## Compatibility

Tested on a real **Mac Classic** (System 6.0.8, 4 MB, BlueSCSI v2 WiFi with DaynaPORT) and in the
[Snow](https://github.com/twvd/snow) emulator.

| Program (1.0)           | Result                       |
| ----------------------- | ---------------------------- |
| Flynn (telnet terminal) | Works, real Mac and emulator |
| Wikipedia Reader        | Works, real Mac and emulator |
| MacTCP Watcher          | Works in the emulator        |
| NCSA Telnet             | Works in the emulator        |
| Fetch (FTP)             | Works in the emulator        |
| TurboGopher             | Works in the emulator        |
| Eudora                  | Starts; mail was not tried   |

### System 7 (provisional)

MoofTCP runs on System 7 as well, it was tested on a real **SE/30** (System 7.1, 4 MB, BlueSCSI v2 Wi-Fi, MoofPort driver)
with DHCP, Fetch 2.1.2 and a long telnet session to a host found by DNS, and in Snow on 7.1, 7.1.1 and 7.5.3 (install,
Fetch, Remove).

On System 7 the installer moves MacTCP out of Control Panels and MacTCP Prep out of Preferences, and Remove puts
each file back where it was. MoofTCP stays in the System Folder itself, and the installer adds a small file,
**MoofTCP DNR**, beside it, which programs need to look up names there. Don't move either file into Control
Panels: the installer stops and asks you to move it back.

Have a program that doesn't work? Please open an issue (see below).

## Memory

|                                                                                      | MoofTCP       | MoofTCP Lite  |
| ------------------------------------------------------------------------------------ | ------------- | ------------- |
| Driver code                                                                          | 95,008 bytes  | 90,175 bytes  |
| Resident over the no-network baseline after network use (emulator; MacTCP: 195,046)  | 173,284 bytes | 168,356 bytes |
| Free system heap after first open, 1.0 (real Mac Classic, single Finder, full build) | about 30.7 KB | n/a           |

MultiFinder grows the system heap on demand, so free memory varies more there.

## Something went wrong?

MoofTCP keeps a small diagnostic log in memory. If a program misbehaves but the Mac keeps running, run
**MoofDiag** right away (it is in the release's diagnostic tools download), and open an issue with the
`MoofDiag.out` file it writes next to itself, plus a note about what you were doing. Feel free to ask your LLM
to analyze the codebase and the diagnostic output as well and to submit fix PRs.

## Known limitations

- No IPv6.
- Tested only with the DaynaPORT and MoofPort Ethernet drivers on System 6.0.8, and provisionally on System 7
  (see [System 7](#system-7-provisional)).
- On System 7, MacTCP Ping 2.0 says "Cannot Open Resolver": it looks for the resolver only in Control Panels.
- The timer's once-a-second heartbeat runs only while some program calls `SystemTask`. A program that waits in a
  synchronous MacTCP call on a quiet network calls nothing, so a lost timer task then waits for the next packet
  or call.
- DHCP is basic: no lease RELEASE, no INIT-REBOOT and no address-conflict probe. While it runs, programs cannot
  use UDP port 68. With no DHCP server, the first open waits about 10 seconds and then fails.

### Network setup note: AppleShare at start-up

AppleShare volumes set to open at start-up can fail to mount. At start-up AppleShare finds the server with
AppleTalk multicast lookups (4 tries in about 2 seconds, no retry), and on Wi-Fi these are lost far more often than
normal traffic. Measured on the test setup: with the server's Wi-Fi power saving on, about 1 in 7 to 1 in 3 boots
failed; with it off, 0 of 15 at night but up to 1 in 3 at busy times of day. The stock MacTCP + DaynaPORT driver
fails the same way, and in an interleaved test MacTCP + MoofPort failed 4 of 10 boots and MoofTCP 1.1rc1 + MoofPort 1
of 10. It is not caused by MoofTCP or MoofPort. Workaround: open the volume from the Chooser; to make it rarer,
reduce multicast loss (a wired connection for the server, the server's Wi-Fi power saving off).

## Building from source

You only need Docker. The pinned [Retro68](https://github.com/autc04/Retro68) cross-compiler image is pulled
automatically.

```sh
scripts/build-mac.sh MoofTCP              # the MoofTCP file -> build-mac/moof/
MT_LITE=1 scripts/build-mac.sh MoofTCP    # MoofTCP Lite -> build-mac-lite/
scripts/release.sh --force 1.2            # one installer with both -> dist/MoofTCP-1.2.{dsk,hqx,sit}
```

`release.sh` also needs hfsutils, macutils, unar, gcc and Python 3.

### Running the tests

The portable core and the glue logic are tested on your desktop with gcc and CMake (AddressSanitizer and
UBSan are on by default):

```sh
cmake -S . -B build && cmake --build build
ctest --test-dir build --output-on-failure
cmake -S . -B build-lite -DMT_NO_DHCP=ON   # the Lite configuration
```

The emulator tests (Snow) need Apple system software and the BlueSCSI DaynaPORT image. Those are not in this
repository and you must supply them yourself; the scripts in `scripts/` (`setup-home.sh`, `golden-stage.sh`) show
what is expected.

## Project layout

```
core/      portable TCP/IP stack (no malloc, no globals), host-tested
mac/       Mac glue: .IPP driver, INIT, resolver, control panel, installer, diagnostic apps
tests/     host tests (ctest), including fuzzers
scripts/   build, release, emulator and hardware-session scripts
tools/     pinned tool versions; tools/sit is a small StuffIt-format writer
```

## Contributing

Bug reports, compatibility reports ("program X does/doesn't work") and pull requests are welcome. For code
changes, please read [CONTRIBUTING.md](CONTRIBUTING.md) and run the host tests first (see above). `CLAUDE.md` is a
detailed map of the code and its rules. Security problems: see [SECURITY.md](SECURITY.md).

## Credits

- [Retro68](https://github.com/autc04/Retro68) for the 68k cross-compiler.
- [Snow](https://github.com/twvd/snow) for the Mac emulator the tests run in.
- [BlueSCSI](https://bluescsi.com) and DaynaPORT for the network hardware this was built around.
- [Claude Code](https://claude.ai) was used to develop this project, with human planning and testing.

## TODO

- More comprehensive bake-in testing on real hardware as we use it
- Remake Daynaport similarly (stay tuned for _MoofPort_)
- Review the BlueSCSI codebase for opportunities to integrate more tightly for better performance
- There is potential for further algorithm optimization for added performance on smaller or older systems.

## License

[MIT](LICENSE). "MacTCP" and "StuffIt" are trademarks of their owners and are used here only to describe
compatibility. MoofTCP contains no Apple or third-party code; building it uses Apple's interfaces as shipped in
the Retro68 toolchain.
