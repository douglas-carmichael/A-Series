# Open firmware for the A5000, and an independent clone: feasibility

2026-12-21. Written from this repository's own findings (docs/FINDINGS.md, cited as F and a section number), the public sources listed at the end, and
estimates. Estimates are marked as such: no hardware was opened, measured or flashed for this.

## Summary

| Goal | Feasible? | Main obstacle |
|---|---|---|
| **A.** Open firmware running on an original A5000 | **Yes, but hard.** A useful subset is realistic; full parity is a multi-year project | Effects, and unknowns on the real board |
| **B.** A new unit built around the same chips | **No**, except from salvaged parts | The SWP30B is a Yamaha custom chip; I found no supplier |
| **C.** An independent sampler on modern parts that works like an A5000 | **Yes. Recommended** | Matching the sound; the amount of user interface |
| **D.** Yamaha's firmware, emulated, in a box | **Yes, and the shortest route** | Not independent: every user must supply Yamaha's firmware |

**Recommendation:** write one portable sampler core (C++), develop it on a PC against this emulator, and give it two back ends: software
sound for a modern board (C), and an SWP30B driver for the original machine (A). Do C first. Use D as the reference to compare against, not as
the product.

Three small experiments (section 8) would settle most of what is unknown, and should come before any large commitment.

## 1. What has to be replaced

An A5000 is two computers (F 8, 9, 16):

| Part | A5000 | What we know |
|---|---|---|
| Master CPU | SH7043A (SH-2, 28 MHz assumed), flash, DRAM | Emulated; runs Yamaha's V1.50 |
| Slave CPU | A second SH7043A with its own flash, DRAM and sound chip | Emulated; an A4000 does not have it |
| Link | Dual-port memory at 0x400000 with doorbells | Protocol largely decoded |
| Sound | Two SWP30B (one in an A4000): sample playback, filters, envelopes, mixer, and an effects DSP (MEG) | Emulated, from MAME's work; calibration incomplete |
| Sample memory | Up to 128 MB in SIMMs | Access protocol known (F 13, 28) |
| Disks | Floppy, SCSI (MB89352), IDE | Floppy and SCSI emulated; **IDE is not** |
| Panel | 320 x 80 LCD (SED1335), 5 push encoders, 19 keys, LEDs | Emulated |
| Audio in, extra outputs | SPF gate array, A/D, AIEB1 board | Partly understood (F 17, 30) |
| Settings | I2C EEPROM on port E | Emulated |

Yamaha's software on top is large: the V1.50 update files are 1.36 MB (master) and 0.40 MB (slave). It has a multitasking kernel, sampling and wave editing, a
sequencer, several disk formats, SysEx, 97 effect types (one of them "Through") and many screens.

This repository answers the usual first question of such a project, "what does the hardware look like to the software?", for almost everything above.
That is a large head start. I found no existing open replacement firmware for these machines.

## 2. Option A: open firmware on an original A5000

### Getting code onto the machine

Better than expected. According to the Modding Fridays page (source 1):

- Holding COMMAND/EXIT + ASSIGNABLE + AUDITION at power-on enters a **FIRMWARE VERSION UP MODE** that takes a complete OS over MIDI, even when the
  installed OS is corrupt. That is an unbrick path needing no opened case or programmer.
- A working machine also updates from floppy (DISK > LOAD_OS, with the .pgm files).
- The A5000's slave is updated separately, in the same two ways.

This fits what we see: Yamaha's OS starts at flash address 0x40000, leaving the area below it for a boot block. This repository already decodes the .pgm format; an *encoder* is
needed, and is small work.

**Not known:** whether the loader checks more than a checksum, and whether it is truly out of reach of a bad update. The boot block has never been dumped (F 7, 8). Until it has been,
treat the first flash as something that could lose the machine.

### Writing it

| Work | Difficulty | Notes |
|---|---|---|
| Boot, memory setup, interrupts, small kernel | Medium | The boot block sets the bus and DRAM timing; the emulator does not check these. Rely on the boot block for them |
| Panel, LCD, EEPROM, MIDI, floppy | Low to medium | Standard parts, access patterns known |
| SCSI | Medium | The emulated chip is "instant"; real timing, disconnects and cable errors are not modelled |
| IDE | Medium | Only the register addresses and an empty bus are known here (F 11) |
| Sample playback on the SWP30B | Medium to high | Registers known from MAME and tracing; exact curves are not |
| **Effects on the MEG** | **High** | See below |
| Second CPU and chip | Medium to high | New code on both sides may use its own protocol |
| Sampling, resampling, wave editing | Medium | Audio input path only partly known |
| User interface | Low difficulty, very large | Many screens |

**The MEG is the hard part.** It is a DSP of 384 steps per sample with 64-bit instructions. Yamaha's effect programs are Yamaha's copyright and cannot be reused, so an open firmware
needs its own: an assembler first (MAME has a disassembler to start from), then reverbs, delays, EQ and the rest. There is no official documentation. A first release could ship with a
handful of effects, not all 96.

**CPU headroom** is modest, but Yamaha's software shows it is enough. The sound chips do the per-sample work.

### Toolchain

GCC has a SuperH target, but its upkeep is a risk: Debian reports from mid-2025 list it among the last back ends not moved to GCC's newer register allocator, and
GCC 16's release notes have no SuperH entry. Pin a known-good version and archive it. For the kernel, a small purpose-written one is realistic.

### Verdict

Feasible for a determined SH-2 developer with a spare machine. The gains over V1.50 are what the hardware allows: a better workflow, fixes, modern disk images and file
formats, faster SysEx. **It cannot add** what the sound chip lacks, such as more voices or time stretching in real time. The audience is owners of a machine from 1999, and it
shrinks every year.

## 3. Option B: a clone around the same chips

Not viable as a product. The SWP30B was made for Yamaha's own instruments; I found no datasheet, distributor or price for it. Parts would have to come from scrapped units,
each donating one or two chips. The SPF gate array is custom as well. Reimplementing the SWP30B in an FPGA is possible in principle from MAME's description, but that inherits its gaps
and costs far more than doing the same arithmetic on a processor.

## 4. Option C: an independent sampler on modern parts

### Is there enough processing power?

Estimate, for the A5000's 126 notes at 44.1 kHz:

- 126 voices x 44,100 = **5.6 million voice-samples a second**.
- At an assumed 100-150 cycles each (interpolation, two filter stages, EQ, envelopes, routing): **0.56-0.83 billion cycles a second**.
- Six effect blocks come on top.

| Platform | Fit |
|---|---|
| Cortex-M7 at 480 MHz (Daisy Seed: 64 MB SDRAM) | Prototype or a 32-48 voice instrument. Not A5000 parity |
| Cortex-M7 at 1 GHz (i.MX RT1176, about EUR 15-18 in ones) | Tight at full polyphony; needs careful optimisation |
| **Quad Cortex-A module at 1.5 GHz or more, running Linux** | **Comfortable.** Four-at-a-time vector code, large RAM, ready USB, storage and display support |
| FPGA with ARM cores | Works, but more expensive to develop for no benefit here |

The precedent is encouraging: Synthstrom's Deluge, whose firmware is open (GPLv3), is a commercial sampler and synthesizer on a single 400 MHz Cortex-A9 with 64 MB of SDRAM.

I would start on a quad Cortex-A compute module on a carrier board. Boot time and audio latency under Linux need engineering, but both are known problems.

### What "clone" should mean

Three levels, each a superset in effort:

1. **Works like one.** The same objects (programs, banks, samples, easy edit), reads A3000/A4000/A5000 disks, same SysEx, similar screens. Most of the value.
2. **Sounds like one.** Matching filter, envelope and LFO curves, level laws and DAC character. Needs recordings from a real A5000 as reference: this emulator is a guide, not proof.
3. **Identical effects.** The 96 effects, matched. The most work for the least benefit; do the well-liked ones.

### What this repository provides

| Piece | Reuse |
|---|---|
| Disk code: Yamaha's own format (SFS), FAT, CD images | Direct (`src/sfs_volume`, `fat_volume`, `cd_image`) |
| Parameter tables, value names, units | Direct as data (`EditorData.inc`); see section 6 |
| SysEx protocol | Implemented from the editor's side; the clone needs the other side |
| **The editor** | Works as a compatibility test: a clone that speaks the same SysEx can be edited with it |
| The SWP30B emulation | Reference for the sound, and possibly the first sound engine |
| The emulator | Reference: play the same notes into Yamaha's firmware and the new core, compare the output |

### Hardware, roughly

A compute module; a good stereo ADC and 4-10 DAC channels; MIDI in, out and thru; USB; SD card in place of floppy and SCSI (with SCSI2SD-type devices left to
the owner's old machine); a 320 x 80 or larger display; five push encoders, 19 keys and LEDs; a case and power supply. None of it is exotic. For small runs the case, panel, assembly and compliance
testing (CE/FCC) will probably cost more than the electronics. I have not priced a full parts list.

## 5. Option D: the emulator in a box

This repository already runs Yamaha's firmware faster than real time on a PC (an idle A4000: 60 s of machine time in 0.35 s on an M2 Pro; under a full load, not measured). Put on an ARM board with a panel, it gives an exact A5000 workflow quickly. Before
planning on it, **measure it**: I have no figures for a small ARM board, and the SWP30B emulation under full polyphony is the load that matters.

It is a good prototype for the panel and audio hardware of option C. It is not an independent A5000: the firmware must come from each user, and a product that depends on that has a weak
legal and commercial footing.

## 6. Legal

This is an engineer's reading, not legal advice. Take advice in your own country before publishing firmware or selling hardware.

- **Interfaces can generally be reimplemented; code cannot be copied.** In the US, *Sega v. Accolade* (9th Cir. 1992) held that intermediate copying to reach functional
  requirements can be fair use, and 17 U.S.C. 1201(f) has an interoperability exception. Neither covers copying Yamaha's code into the result.
- **The EU exception is narrower than often assumed.** Article 6 of Directive 2009/24/EC allows decompilation only where indispensable for interoperability, limited to the parts needed. What is learned
  may not be used for other goals, nor to develop a program "substantially similar in its expression", and may be given to others only where interoperability requires it. Disks, SysEx and driving the hardware fit
  that purpose much better than copying the behaviour of the user interface.
- **Yamaha's licence terms** for current products forbid reverse engineering. I have not seen the terms that came with the A5000.
- **docs/FINDINGS.md was partly written from Yamaha's disassembled code.** Anyone who worked on that is a poor choice to write the matching parts of a clean firmware.
- **Must not be copied:** code, MEG programs and their coefficients, screen bitmaps and fonts, manual text, demo and preset sounds.
- **Names:** do not use "Yamaha" or "A5000" as the product name. "Reads A5000 disks" is a statement of compatibility.
- **Patents:** those from the late 1990s should have expired. A quick check is still worthwhile.

**Working method.** Two groups. One studies the original and writes behaviour specifications in plain words: registers, formats, protocols, measured curves. The other writes the firmware
from those and never sees the disassembly. Keep the record in version control. Buying a machine and measuring it from outside is the cleanest source, and for sound also the best one.

**Licences.** This repository is GPLv3, and the MAME-derived sound code BSD-3-Clause. GPLv3 for the new firmware is the simple choice, but it obliges a hardware
seller to let users install modified firmware. That suits this project; decide it at the start.

## 7. Effort

These are judgements, for people experienced in embedded audio, with this repository as the starting point. Treat them as sizes relative to each other, not a quotation.

| Milestone | Person-months |
|---|---|
| Portable core: objects, voices, modulation, SysEx, disk formats, tests | 6-10 |
| A first set of about 15 effects | 3-5 |
| User interface for a panel | 4-8 |
| **C, first playable instrument** on a development board with a rough panel | **12-20 in total** |
| C, hardware design to a small production run | 8-15 more, plus tooling and certification costs |
| **A, useful subset** on a real A5000, reusing the core | **8-14 more** |
| Parity with V1.50 (sequencer, all effects, all utilities), either route | 24 or more on top |

For volunteers working evenings, multiply the calendar time several times over. The usual failure is not technical: it is attempting parity first and releasing nothing.

## 8. First steps, cheapest first

1. **Hello, A5000** (option A). Write a small SH-2 program that draws on the LCD and reads the keys. Run it in this emulator, which accepts a decoded image for 0x40000. *Proves the toolchain; needs no hardware.*
2. **Dump the boot block** of a spare A4000 or A5000 with a program like the one above, or a programmer. *Answers: is the recovery loader protected, and what does it check? Go/no-go for option A.* Keep the dump private; it is Yamaha's.
   Reading it by programmer first is the safer order, since it does not depend on the loader it is meant to examine.
3. **Voice benchmark** (option C). One voice as specified, 126 at once, on two candidate boards. *Decides the platform.*
4. **Run this emulator on an ARM board** under full polyphony. *Decides whether option D is a usable prototype.*
5. **Record a real A5000**: filter sweeps, envelopes at each rate, LFO shapes, level laws, each through the digital output if fitted. *Checks this emulator, and is the reference for the clone.*
6. **Get legal advice** on the two-group method, before the first public code.

Go ahead with C if 3 shows headroom of a third or more and someone commits to the user interface. Go ahead with A only if 2 shows that a bad flash can be recovered.

## 9. Main risks

| Risk | Likelihood | Response |
|---|---|---|
| Effort underestimated, above all the interface | High | Release the core as a desktop plug-in early; the instrument follows |
| Does not sound like an A5000 | Medium | Step 5 before tuning by ear; publish the differences |
| A bad flash loses a machine | Unknown until step 2 | Spare machine, programmer at hand |
| Claim of copying | Low with the working method, higher without | Section 6 |
| SuperH compiler decays | Medium | Pinned toolchain; affects only option A |
| Too few users for A | High | Keep A a back end of the shared core, never the main line |

## Sources

1. Modding Fridays, "Unbrick Yamaha A4000 and A5000 Samplers": <https://moddingfridays.bleu255.com/Unbrick_Yamaha_A4000_and_A5000_Samplers>
2. MAME wiki, "Yamaha Rompler RE" (AWM2 and MEG): <https://wiki.mamedev.org/index.php/Yamaha_Rompler_RE>; MAME's `swp30.cpp` by Olivier Galibert, BSD-3-Clause
3. Directive 2009/24/EC, Article 6: <https://www.legislation.gov.uk/eudr/2009/24/article/6>
4. Debian on GCC's SuperH back end, 2025: <https://lists.debian.org/debian-gcc/2025/07/msg00034.html>; GCC bug 55212; GCC 16 changes: <https://gcc.gnu.org/gcc-16/changes.html>
5. Polyphony and effect counts: Yamaha's A4000/A5000 brochure, <https://au.yamaha.com/files/download/brochure/2/323892/a4000_a5000_en_01.pdf> (read through search results, not opened)
6. i.MX RT1176 and Daisy Seed prices and specifications: distributor listings, December 2026
7. Synthstrom Deluge community firmware (GPLv3)
8. *Sega Enterprises v. Accolade*, 977 F.2d 1510 (9th Cir. 1992); 17 U.S.C. 1201(f). From general knowledge and search results; not re-read for this document
9. This repository: docs/FINDINGS.md, README_Technical.md, NOTICE.md, third_party/PATCHES.md
