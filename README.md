# OS 9 Bluetooth

A native **Mac OS 9** Bluetooth stack. It pairs and drives Bluetooth keyboards, mice,
gamepads and headphones on classic Mac OS 9, a capability Apple never shipped.

It runs the whole stack on the Mac: HCI, L2CAP, SDP, the HID host role and A2DP, over a USB
Bluetooth controller, with an OS 9 control panel and Control Strip module on top. Pairing
happens in OS 9 itself; Mac OS X is never needed.

## Status

**Working on a Power Mac G4 MDD (FW800), with either the internal Apple Bluetooth module
(A1044) or a D-Link DBT-120 USB adapter.** Keyboard and mouse run at the same time, with
battery levels for both.

| | |
|---|---|
| Keyboard | Apple Wireless Keyboard **A1016**: typing, modifiers, media keys and eject |
| Mouse | Apple Wireless Mouse **A1015**: cursor and button |
| Adapters | the internal **A1044** module, or a **D-Link DBT-120** (one at a time) |
| Pairing | from OS 9 alone, with either adapter |
| Battery | both devices, in the control panel and the Control Strip |
| Naming | the device's own name, or one you choose (Rename) |
| Wake | optional: a Bluetooth keyboard or mouse can wake the Mac from sleep (see below) |
| Boot | with the internal module, the paired keyboard still reaches the Open Firmware boot picker |

⚠ **Scope is deliberate: the A1044 module, the DBT-120, the A1016 keyboard and the A1015
mouse.** Those are the devices this has been measured against. Other Bluetooth keyboards and
mice may well work (the HID paths are generic), but they are untested.

**Also working on an iBook G4 (12-inch, mid 2005, PowerBook6,7) with Mac OS 9.2.2**, with its
internal module (`05AC:8207`, Bluetooth 2.0) and both extensions installed. These were tested on
that Mac and on no other:

| | |
|---|---|
| Mouse | Apple **Magic Mouse 2**: cursor, buttons and battery; scrolling with a finger |
| Gamepad | **8BitDo SN30 Pro**, see below |
| Headphones | **P9A**, see below |

## Scrolling

Any mouse with a wheel, and a finger moved on a Magic Mouse 2, scroll the window under the
pointer if it is the front one. Mac OS 9 has no such event, so the driver has the program run its
own scroll bar procedure, once per line; the code is that of
[MacOS9-Trackpad](https://github.com/brunocastello/MacOS9-Trackpad), and with both installed they
share it. A window that draws its own scroll bars instead of using the system's does not scroll.
Mice are read by their own HID descriptor, so nothing is specific to one model.

Tested with the Magic Mouse 2 on the iBook G4. No mouse with a wheel has been tried.

## Gamepads

The right button of any mouse is a Control-click, which opens contextual menus. Tested with the
Magic Mouse 2.

A joystick or gamepad works as a keyboard and mouse: the d-pad, buttons and left stick type
keys, the right stick moves the pointer, and pressing the sticks in clicks. The layout is read
from the pad's own HID descriptor, so nothing is specific to one model.

Select the pad in the control panel and click **Buttons…** to change what each control does.
Rows light up as you press. The Default profile never changes; editing it makes a profile of
your own, kept for that pad.

## Headphones and speakers

Pair them in the control panel (there is no passkey to type; 0000 is tried first, as nearly
all are). **Bluetooth Audio** then works as an output in the Sound control panel, for
everything that plays through the Sound Manager. It is chosen by itself when the headphones
connect.

When they are switched off, the sound moves to the Mac's own output, and back when they
return, without reopening the program that plays. If they were out of range, the Mac calls
them back for about two and a half minutes; after that, switch them off and on. The Sound
control panel shows where the sound goes, but reads it only when it opens or changes tabs.

Any A2DP device should do: sound goes as SBC at 44.1 kHz, in the best quality the device
accepts. **Sound Test…** plays a tune, and its
**Save Log** button puts a report on the desktop if something is wrong.

The control panel shows the battery level of headphones that tell it over the Hands-Free
profile, which many do in steps of 10%. Calls and microphones are not supported.

**Bluetooth Audio** is in the Sound control panel only while headphones or a speaker are
connected. A program still using it when they go carries on through the speakers. A program that
began to play on the speakers meanwhile stays on them until it is reopened.

Their buttons work too: volume and mute as on a keyboard, and play, pause, next and previous in
iTunes while it is running. Many headphones change their volume by themselves and never tell.

## Bluetooth adapters

**The internal Apple Bluetooth module (A1044).** Install both extensions: `USBBluetoothSwitch`
takes the module out of the mode it starts up in, so the stack can drive it. Pairings are
also kept in the module itself, so a paired keyboard works from the moment the Mac starts,
even at the Open Firmware boot picker.

**A D-Link DBT-120 USB adapter.** Install `USB Bluetooth Support` alone; the switcher is for
the internal module. The unit tested here reports itself as `0A12:0001`, a Bluetooth 1.1 CSR
adapter. A paired keyboard works once Mac OS is running; the boot picker cannot use it.

**One adapter at a time.** On a Mac that has the internal module, use a DBT-120 only with
`USBBluetoothSwitch` taken out of the Extensions folder, so the internal module stays with
Mac OS. With both active, devices keep flipping between connected and disconnected.
Pairings belong to the adapter they were made with, so pair your devices again after changing
adapters.

**Other USB adapters are untested.** One modern adapter did not work when it was last tried,
before this release: a generic Bluetooth 5 adapter that also reports `0A12:0001`
("BT DONGLE10") paired as far as the PIN exchange, and then the Mac OS USB Expert removed it
mid-pairing.

## Waking the Mac with Bluetooth

The control panel's **Allow Bluetooth devices to wake this computer** checkbox (off until you
check it) lets a paired keyboard or mouse wake the Mac from sleep, as Mac OS X's Bluetooth
preferences do.

It needs a Mac whose USB ports can wake it from sleep, as a wired USB keyboard does. On the
Power Mac G4 MDD FW800, where it was tested, that requires an additional extension called
Sleep Assistant. It was tested with the internal module; with a DBT-120 it is untested.

## Components

| file | version | goes in | what it does |
|---|---|---|---|
| `USB Bluetooth Support` | 18.7 | Extensions | the driver: USB transport, HCI, L2CAP, HID host, input injection, sound output |
| `USBBluetoothSwitch` | 1.7 | Extensions | takes the internal A1044 module out of HID-proxy mode so the stack can own it. Not needed with a DBT-120 |
| `Bluetooth` | 19.8 | Control Panels | scan, pair, delete, disconnect, rename; per-device details; the wake option |
| `Bluetooth Strip` | 2.7 | Control Strip Modules | battery gauge, device switching, quick access |
| `BTCheck` | 99.111 | anywhere | **strictly optional.** A diagnostic that writes a log rather than making you read a window. The stack does not need it and never calls it: install it only if something is wrong and you want to see why, or if you are reporting a problem. |

Every file's Get Info names the release it came from, and Extensions Manager and Apple System
Profiler show the same in their Package column: `OS 9 Bluetooth 18.7` for the driver and
BTCheck, `OS 9 Bluetooth 18.6` for the three files 18.7 did not change.

⚠ Keep the extension named **`USB Bluetooth Support`**. The Mac OS USB Expert scans only
Extensions files whose name begins "USB", so renaming it stops the driver loading, with no
error and no other symptom.

## Known issues

- ⚠ **While a paired Bluetooth keyboard is switched on, a wired USB keyboard is ignored at
  the Open Firmware boot picker** (internal module). Your Bluetooth keyboard works there
  (that is the point, and it is tested), but the wired one beside it will not respond,
  including its Return key. Switch the Bluetooth keyboard off and the wired one works again
  immediately. Nothing of ours runs at Open Firmware time; pairing makes the Bluetooth card
  present a second USB keyboard, and the firmware appears to use only one. Measured both
  directions on a G4 MDD.
- After a failed pairing with the internal module, the **first boot afterwards still needs a
  manual pairing click** in the control panel.
- **A device still paired with another adapter or Mac does not enter pairing mode on a quick
  power cycle.** Take its batteries out for a while (a quick pull may not be enough), then
  switch it on: its light blinks and a scan finds it.
- **USB 2.0 coexistence is not re-tested for this release.** Release 17.6 ran alongside the
  USB 2.0 (EHCI) extension on a G4 MDD FW800, with a ROM that leaves the Bluetooth module's
  USB port to Mac OS.

- Gamepads and headphones with a fixed passkey pair if it is 0000, 1234, 1111 or 8888. Each
  attempt after a refused one uses the next, so it can take four. Only 0000 was tested.
- A gamepad's battery level may be missing: the SN30 Pro refuses the request for it.
- A program that was already playing when headphones connect for the first time has to be
  reopened to play on them. Mac OS says the same when an output is chosen by hand.
- **Not tested with sound:** sleep and wake, using the mouse while the Mac calls back headphones
  that were out of range, headphones running out of battery, headphones with a keyboard or mouse
  and a gamepad all in use, any headphones but the P9A, the A1044 module and the DBT-120.

## Building

Requires [Retro68](https://github.com/autc04/Retro68) with the PowerPC toolchain.

```
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=$HOME/Retro68-build/toolchain/powerpc-apple-macos/cmake/retroppc.toolchain.cmake
cmake --build build
```

The control panel, Control Strip module and BTCheck build the same way from `cpanel/`, `csm/`
and `bt-check/`. Several invariants are checked at build time and will fail the build rather
than ship quietly: the counter-block layout shared by four binaries, every BTstack run-loop
timer being added to the run loop, the version stamps in every 'vers' resource, and the
driver's PEF export hashing.

The GitHub workflow builds the driver, the control panel and the Control Strip module.

Off-target unit tests (report decoding, UTF-8 conversion, the HID identity rules, gamepad
descriptors, sound packets) run with the host compiler:

```
tests/run-tests.sh
```

## Credits and licensing

**[BTstack](https://github.com/bluekitchen/btstack)**, © 2009 BlueKitchen GmbH, provides the
Bluetooth host stack above the transport. It is used under its own licence, which is included
with the source. ⚠ That licence permits redistribution, use and modification **solely for
personal benefit and not for any commercial purpose or monetary gain**. That restriction
carries over to this project and to anything built from it. Commercial licensing is BlueKitchen's
to grant, not ours; see their contact details in the licence. This project's changes to
BTstack are listed in `vendor/btstack/CLAUDE-OS9-PATCHES.md`.

**The SBC encoder** in `vendor/btstack/3rd-party/bluedroid` comes with BTstack and is Android's,
© The Android Open Source Project and Broadcom, under the Apache License 2.0.

**"Bluetooth Control Center"**, © 2003 Benjamin S. Ralston, is the only known prior OS 9
Bluetooth effort, and reading it is what settled how to fill Apple's USB parameter blocks and
control-transfer arguments. That work is gratefully credited. Its source is **not** redistributed
here: it carries a copyright notice with no licence grant, so it is reference material only.

Apple's *Mac OS USB DDK API Reference* (Rev 26, 1999) is the reference for the USB class-driver
side.

Everything else in this repository is original work, released under the **MIT licence**
(see `LICENSE`).

⚠ MIT covers this project's own source. It does **not** relicense BTstack: because the
driver links BTstack, BlueKitchen's non-commercial clause applies to any binary built
from here regardless of the MIT grant.
