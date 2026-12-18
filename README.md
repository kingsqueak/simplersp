LibMiriSDR-6
============

A library and tools for receivers built on the Mirics MSi2500 and MSi001 chips, such as the SDRplay RSP1, RSP1A, RSP1B, RSP2, RSPdx(-R2), nRSP-ST and RSPduo.

This is another flavour of libmirisdr, started from the original libmirisdr-2 by Miroslav Slugeň, with additions by Leif Åsbrink SM5BSZ in libmirisdr-3-bsz and by Edouard Griffiths (f4exb) in libmirisdr-4, and by Erik Bročko  in libmirisdr-5.

This library is an API compatible drop-in replacement for libmirisdr-5, it only adds extra functions providing additional functionality.

<h2>What is new in this version</h2>

<h3>For users</h3>

  - **Support for all SDRplay devices, supporting all features of the devices:**
      - **RSP1B support.** Filters, notches, bias-T, the amplifier and pads.
      - **RSPdx(-R2) and nRSP-ST support.** Filters, notches, bias-T, the amplifier and pads, all antenna inputs and direct sampling below 2 MHz.
      - **RSPduo support.** Both tuners, alone or together (a low IF each, delivered as two labelled streams or two SoapySDR channels). Each tuner's filters, notches, amplifier and pads, the bias-T, the Hi-Z input, the tie that feeds both tuners from one port, and the reference output.
      - **RSP1A support.** Filters, notches, bias-T, the amplifier and pads, and the board's test oscillator as an antenna.
      - **RSP2 support.** Filters, notches, bias-T, attenuator, the reference output, ports A and B, the Hi-Z input, and the board's test oscillator.
      - **RSP1 support.**
  - **A SoapySDR module.** Programs that use SoapySDR can use the receivers with `driver=mirisdr`. With `report=true` it logs what the receiver runs after each change: the rate, the IF, the NCO, direct sampling and more.
  - **Low sample rates.** Any rate down to about 3.5 ksps, through the tuner's low IF.
  - **High sample rates.** Up to 12 Msps with isochronous USB transfers, and about 27.5 Msps with bulk transfers.
  - **Better reception on all MSi001 receivers.**
  - **A stable stream.** The library loads its own firmware ([msi2500-pps](https://github.com/BertoldVdb/msi2500-pps)) into the receiver when it opens it. Together they keep the stream running across rate changes, start and stop, and USB stalls, without resetting the receiver.

<h3>For developers</h3>

  - **One request for the tune and one for the stream.** A combination the receiver cannot do is refused. A value it has no exact step for is taken to the nearest, or refused on request (`strict`). The result says what is in force. The structs have room to grow, so programs keep working with newer versions.
  - **Complex float output** at any IF, with the frequency you set at 0 Hz.
  - **Time stamps** from a GNSS receiver's PPS output, so samples can be tied to real time, for example for TDOA. Without a PPS source the USB start of frame can be used. To use the SOF sync, you need a utility such as [sofcapture](https://github.com/BertoldVdb/sofcapture).
  - **Lost samples** are found reliably, from markers the firmware puts in the stream. Each buffer says where its gaps are, and gaps can be filled with zeros so the timing stays right.
  - **Events** say at which sample a tune or gain change took effect.
  - **Fast tuning and scanning.** A tune is a single USB request. Lists of frequencies can hop in the receiver itself, with a report for every hop. The tuner's calibration can be learned once and replayed.
  - **More stream options:** real modes that capture one converter and halve the USB data, a bypass of the receiver's own decimation filter for rates up to about 30 Msps, and an automatic choice of sample format.
  - **More low-level functionality:** GPIO pins, a serial port, an I2C master, the infrared input, and the EEPROM.
  - **A null device** that runs your own USB data through the library, for tests.
  - Future versions of this library will maintain binary compatibility with this commit.

<h3>Tools</h3>

  - `miri_test` checks the receiver and the library for many known problems.
  - `miri_eeprom` reads, writes and backs up the EEPROM. It can also put the firmware there, with a USB id and serial of your choice. See [Firmware in the EEPROM](doc/eeprom.md) before you do this.
  
<h2>Documentation</h2>

  - [Using the receivers with SoapySDR](doc/soapysdr.md): for SDR++, GQRX, CubicSDR, GNU Radio and other programs. Sample rates, filters, gain, settings and the device string.
  - [The C API](doc/c-api.md): for your own programs. Opening, tuning, streaming, baseband output, time stamps and scanning.
  - [Firmware in the EEPROM](doc/eeprom.md): a serial from the moment the receiver is plugged in. Backing up the EEPROM, writing the firmware and the serials of SDRplay boards.
  - [The firmware](https://github.com/BertoldVdb/msi2500-pps): the source of the firmware the library loads into the receiver.

<h2>Building</h2>

    mkdir build
    cd build
    cmake ..
    make
    sudo make install

The SoapySDR module is built too when the SoapySDR development files are installed. To use the receivers without root, copy `mirisdr.rules` to `/etc/udev/rules.d/`.

<h3>The kernel's own drivers</h3>

Linux has its own drivers for these chips, `msi2500` and `msi001`. They USB ids `1df7:2500` and `2040:d300` as a radio device, `/dev/swradio0`. The RSP1A and later receivers have other ids, which these drivers do not take. On Linux libmirisdr detaches the kernel driver when it opens such a receiver and gives it back when it closes it (build with `-DDETACH_KERNEL_DRIVER=OFF` to leave it alone). Two drivers taking turns on one receiver is fragile, so it is better to keep the kernel's away altogether:

    printf 'blacklist msi2500\nblacklist msi001\n' | sudo tee /etc/modprobe.d/blacklist-msi.conf
    sudo modprobe -r msi2500 msi001

The first line keeps the drivers from loading from the next boot on, the second unloads them now.

<h3>simplersp</h3>

`simplersp` is a library with the 20 functions of SDRplay's API 3.15, on top of this one. A program made for SDRplay's API can use the receivers through it without SDRplay's service. The full description is in [the specification](doc/simplersp-spec.md) and [the design](doc/simplersp-design.md). It is not built by default.

    cmake -DENABLE_SIMPLERSP=ON ..
    make
    ctest
    sudo make install

The tests need no receiver: they run the library on made-up USB data. It builds on macOS, Linux and Windows (MSVC or MSYS2), with libusb 1.0 as for the rest of this library.

**What it does.** Listing, selecting and releasing receivers, the lock between programs, streaming, `Update` with the events and sample flags the PDF describes, the AGC, overload messages, the antennas, notches, bias-T and reference output, and the RSPduo in single tuner mode on either tuner, with both swaps of that mode. Several receivers can be open in one program at once. A receiver that stops sending is restarted in the same process; one that is unplugged gives `DeviceRemoved`.

**What it does not do.** These are refused with `NotEnabled` or `InvalidMode`, never accepted and ignored:

  - HDR mode on the RSPdx.
  - The RSPduo's dual tuner mode and its rate swap, and master and slave between two programs.
  - Synchronous updates, fixed LO modes and the ADS-B modes.

**Tested on receivers:** the RSPdx and the RSP1, on macOS. The other models are untested until an owner reports.

**Your own program** includes `simplersp/sdrplay_api.h` and links with `-lsimplersp`. It is installed as `libsimplersp` (`simplersp.dll` on Windows), and never under SDRplay's names or in SDRplay's folders.

**A released program, unchanged.** Build with `-DSIMPLERSP_TEST_COPY=ON`. That puts a copy of the library under SDRplay's file name in the build folder, `simplersp/copy`; it is never installed. If the program asks for another file name (`otool -L` on macOS, `ldd` on Linux), give it with `-DSIMPLERSP_TEST_COPY_NAME=`. Then start the program with that folder first in `DYLD_LIBRARY_PATH` (macOS) or `LD_LIBRARY_PATH` (Linux), or put the copy next to the program's `.exe` (Windows). macOS ignores `DYLD_LIBRARY_PATH` for programs signed with the hardened runtime.

**Handing back.** After simplersp has used a receiver, SDRplay's own service cannot use it until it is plugged in again, or handed back. Run `simplersp_handback` when no program is using the receiver, or give it serial numbers to hand back only those. With `SIMPLERSP_ROM_ON_CLOSE=1` in a program's environment, simplersp hands each receiver back when the program closes it. Closing and the next opening then take about a second longer each.

**The bias-T** is switched off by `Uninit`, `ReleaseDevice` and `Close`, and when a program ends on macOS and Linux. On Windows a program that ends without them can leave it on, until the next program selects the receiver.

**USB access** is the same as for the rest of this library: on Linux, `mirisdr.rules` and the kernel's drivers kept away, as above.

**Build options:**

  - `SIMPLERSP_SANITIZE`, such as `address,undefined` or `thread`, builds simplersp and its tests with those sanitizers (GCC and Clang).
  - `SIMPLERSP_TEST_COPY` and `SIMPLERSP_TEST_COPY_NAME`, as above.

<h2>Credits</h2>

Thanks to Nicolas Kulaga for remote access to SDRplay receivers. The support for the RSP2, RSPdx and RSP1A was mapped and tested on them.
