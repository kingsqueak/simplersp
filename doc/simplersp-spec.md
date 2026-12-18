# simplersp: behaviour specification

Version 1, 2026-12-17. **Approved by Chris on 2026-12-17.** Changes after that are dated in section 12.

simplersp is a library that gives programs written for SDRplay's API 3.15 a way to use RSP receivers without SDRplay's background service. It is built on the open receiver library libmirisdr-6. This document says what it must do, not how.

## 1. Sources and roles

### 1.1 Sources this document may use

| Tag | Source |
|---|---|
| **P** + section | SDRplay's *Software Defined Radio API*, revision 3.15 (41 pages, PDF, SHA-256 `b6a8d7f79a6d7660192af791a4ae8ceee41cc359a7b49b54af6d70a7cd07eee9`) |
| **U** | libmirisdr-6 as published, commit `154ff16`: `README.md`, `doc/`, `include/mirisdr.h` |
| **M** | Measured from outside, with a receiver attached, through the public API or on the air |
| **A** | What SimpleScanner and SimpleHPSDR need, from their own source |
| **D** | A design decision made here |

Every requirement carries a tag. One without a tag is a fault in this document.

### 1.2 Who may do what

- **The writer** gets this document, the PDF, and a fresh clone of libmirisdr-6 at `154ff16`. Nothing else.
- **The writer works in a separate session in its own folder**, `~/src/simplersp`.
- **Questions from the writer** are answered by changing this document. Each change is dated in section 12. No side answers.
- **The tester** reports behaviour ("retune confirmed after 48 ms, wanted 5"), never code.

## 2. Scope

| | Requirement | Source |
|---|---|---|
| 2.1 | Models: RSP1, RSP1A, RSP1B, RSP2/RSP2pro, RSPduo, RSPdx, RSPdxR2. | P 1, U |
| 2.2 | Systems: macOS (arm64, x64), Linux (x64, arm64), Windows (x64). | A |
| 2.3 | No background service, no administrator rights at run time beyond the USB access the system asks for. | D |
| 2.4 | Several receivers open at once in one process, each independent. SDRplay's API allows one per process (M: a second `SelectDevice` returned `Fail`); programs must not need to know the difference. | D, M |
| 2.5 | RSPduo: single tuner mode (either tuner) is required. Dual tuner mode is wanted. Master/slave between two programs is **not** provided: `GetDevices` does not offer it and asking for it returns `InvalidMode`. | D |
| 2.6 | Not provided, refused with `NotEnabled` when set to other than the default: synchronous updates (`syncUpdate` fields, `Update_Dev_SyncUpdate`), fixed LO modes, ADS-B modes. Never accepted and silently ignored. | D |
| 2.7 | Nothing writes to a receiver's EEPROM. | D |
| 2.8 | Licence GPL-2.0-or-later, as libmirisdr-6. No file or text of SDRplay's in the tree. | U, D |

## 3. The binary interface

### 3.1 Functions

The library exports these 20 C functions with the parameters given in P 2.1.1 (cdecl): `sdrplay_api_` + `Open`, `Close`, `ApiVersion`, `LockDeviceApi`, `UnlockDeviceApi`, `GetDevices`, `SelectDevice`, `ReleaseDevice`, `GetErrorString`, `GetLastError`, `GetLastErrorByType`, `DisableHeartbeat`, `DebugEnable`, `GetDeviceParams`, `Init`, `Uninit`, `Update`, `SwapRspDuoActiveTuner`, `SwapRspDuoDualTunerModeSampleRate`, `SwapRspDuoMode`. [P 2.1.1]

Where the PDF disagrees with itself:

| Point | Use | Why |
|---|---|---|
| `GetLastErrorByType` returns an error code in P 2.1.1 and a pointer to the error structure in P 3.11 | The pointer | P 3.11, M: SDRplay's library returns a pointer to the structure, or NULL where there is no message of that type |
| `SwapRspDuoDualTunerModeSampleRate` has three parameters in P 2.1.1, two in P 3.19 | Three | D: the new rate has to come from somewhere |
| `Update_Tuner_DcOffset` is listed against `loMode`, `Update_Tuner_LoMode` against `dcOffsetTuner` (P 3.17) | The other way round, as the names say | D |
| `Update_RspDx_HdrBw` is listed under `devParams` (P 3.17), the field is in the receive channel (P 2.2.1, 2.9.3) | The receive channel | P 2.2.1 |

### 3.2 Constants and enumerations

Names and values exactly as in P 2.1.2, 2.1.3, 2.3.1, 2.4.1, 2.4.2, 2.5.1, 2.6.1, 2.7.1, 2.7.2, 2.8.1, 2.8.2, 2.9.1, 2.9.2 and 2.10.1. The header is written anew from the PDF, as one file `sdrplay_api.h`. [P, D]

### 3.3 Structure layouts

Fields, order and types as in P 2.1.4 to 2.10.2, with the C compiler's natural alignment. These 64-bit sizes and offsets were computed on 2026-12-17 by compiling the definitions taken from the PDF's text, on macOS arm64. They are to be held by compile-time checks. [P]

| Structure | Size | Offsets |
|---|---|---|
| `DeviceT` | 96 | SerNo 0, hwVer 64, tuner 68, rspDuoMode 72, valid 76, rspDuoSampleFreq 80, dev 88 |
| `DeviceParamsT` | 24 | devParams 0, rxChannelA 8, rxChannelB 16 |
| `ErrorInfoT` | 1540 | file 0, function 256, line 512, message 516 |
| `DevParamsT` | 64 | ppm 0, fsFreq 8, syncUpdate 24, resetFlags 32, mode 36, samplesPerPkt 40, rsp1aParams 44, rsp2Params 46, rspDuoParams 48, rspDxParams 52 |
| `FsFreqT` | 16 | fsHz 0, syncUpdate 8, reCal 9 |
| `SyncUpdateT` | 8 | sampleNum 0, period 4 |
| `ResetFlagsT` | 3 | resetGainUpdate 0, resetRfUpdate 1, resetFsUpdate 2 |
| `RxChannelParamsT` | 144 | tunerParams 0, ctrlParams 72, rsp1aTunerParams 104, rsp2TunerParams 108, rspDuoTunerParams 124, rspDxTunerParams 140 |
| `TunerParamsT` | 72 | bwType 0, ifType 4, loMode 8, gain 12, rfFreq 40, dcOffsetTuner 56 |
| `GainT` | 24 | gRdB 0, LNAstate 4, syncUpdate 5, minGr 8, gainVals 12 |
| `GainValuesT` | 12 | curr 0, max 4, min 8 |
| `RfFreqT` | 16 | rfHz 0, syncUpdate 8 |
| `DcOffsetTunerT` | 12 | dcCal 0, speedUp 1, trackTime 4, refreshRateTime 8 |
| `ControlParamsT` | 32 | dcOffset 0, decimation 2, agc 8, adsbMode 28 |
| `DcOffsetT` | 2 | DCenable 0, IQenable 1 |
| `DecimationT` | 3 | enable 0, decimationFactor 1, wideBandSignal 2 |
| `AgcT` | 20 | enable 0, setPoint_dBfs 4, attack_ms 8, decay_ms 10, decay_delay_ms 12, decay_threshold_dB 14, syncUpdate 16 |
| `Rsp1aParamsT` | 2 | rfNotchEnable 0, rfDabNotchEnable 1 |
| `Rsp1aTunerParamsT` | 1 | biasTEnable 0 |
| `Rsp2ParamsT` | 1 | extRefOutputEn 0 |
| `Rsp2TunerParamsT` | 16 | biasTEnable 0, amPortSel 4, antennaSel 8, rfNotchEnable 12 |
| `RspDuoParamsT` | 4 | extRefOutputEn 0 |
| `RspDuo_ResetSlaveFlagsT` | 2 | resetGainUpdate 0, resetRfUpdate 1 |
| `RspDuoTunerParamsT` | 16 | biasTEnable 0, tuner1AmPortSel 4, tuner1AmNotchEnable 8, rfNotchEnable 9, rfDabNotchEnable 10, resetSlaveFlags 11 |
| `RspDxParamsT` | 12 | hdrEnable 0, biasTEnable 1, antennaSel 4, rfNotchEnable 8, rfDabNotchEnable 9 |
| `RspDxTunerParamsT` | 4 | hdrBw 0 |
| `CallbackFnsT` | 24 | StreamACbFn 0, StreamBCbFn 8, EventCbFn 16 |
| `StreamCbParamsT` | 20 | firstSampleNum 0, grChanged 4, rfChanged 8, fsChanged 12, numSamples 16 |
| `EventParamsT` (union) | 16 | all members 0 |
| `GainCbParamT` | 16 | gRdB 0, lnaGRdB 4, currGain 8 |
| `PowerOverloadCbParamT` | 4 | powerOverloadChangeType 0 |
| `RspDuoModeCbParamT` | 4 | modeChangeType 0 |

(Names without their `sdrplay_api_` prefix.)

### 3.4 Defaults

After `SelectDevice`, `GetDeviceParams` gives the defaults printed beside each field in P 2.3.2, 2.4.3, 2.5.2, 2.6, 2.7.3, 2.8.3 and 2.9.3. Among them: 2 MHz sample rate, 200 MHz, 200 kHz bandwidth, zero IF, `gRdB` 50, LNA state 0, AGC at 50 Hz with a set point of −60 dBfs, DC and IQ correction on, decimation off. [P]

### 3.5 File name and place

| | Requirement | Source |
|---|---|---|
| 3.5.1 | The library is named `simplersp` (`libsimplersp.dylib`, `libsimplersp.so`, `simplersp.dll`), so that it cannot be taken for SDRplay's. | D |
| 3.5.2 | Installing it never writes to a place SDRplay's installer uses: `/usr/local/lib/libsdrplay_api*`, `C:\Program Files\SDRplay`. | P 6, D |
| 3.5.3 | A build option makes a copy under SDRplay's file name in the build folder, for testing released programs unchanged. It is off by default and never installed. | D |

## 4. Sessions

| | Requirement | Source |
|---|---|---|
| 4.1 | `Open` comes before any other call. Before it, and after `Close`, the others fail. `Close` stops and releases whatever is still running. | P 3.1, 3.2 |
| 4.2 | `ApiVersion` gives 3.15; a NULL pointer gives `InvalidParam`. Programs compare the value for equality. | P 3.3, 4 |
| 4.3 | `LockDeviceApi` gives one program at a time the right to list and select receivers, across processes. If a program ends without unlocking, however it ends, the lock is free. (With SDRplay's API a hung program left it locked for everyone, M.) | P 3.4, M, D |
| 4.4 | `GetDevices` lists the receivers that can be selected, up to `maxDevs`, without disturbing one in use. One in use by any program is not listed. `hwVer` as in P 2.1.2, `valid` 1. | P 3.6, A |
| 4.5 | `SerNo` is the receiver's own serial, also straight after power-on, when the receiver does not report it on USB. | U |
| 4.6 | A receiver with no serial (the RSP1) is listed as `0000000001`, as SDRplay's API lists it, because programs save settings under that name. Further ones count up in a stable order. | M |
| 4.7 | RSPduo, when free: `tuner` gives both tuners, `rspDuoMode` the modes offered: single and, if built, dual. | P 2.1.4, 2.8.2, D |
| 4.8 | `SelectDevice` opens the receiver named in the structure, fills in `dev`, and makes it unavailable to others. It takes the tuner and RSPduo mode the program has put there. | P 3.7 |
| 4.9 | `ReleaseDevice` frees it. The same program can select it again at once. | P 3.8, A |
| 4.10 | `GetDeviceParams` gives a pointer that stays the same and valid until `ReleaseDevice`. The program writes to it at any time; nothing takes effect until `Init` or `Update`. `rxChannelB` is NULL on all but the RSPduo. | P 3.14, A |
| 4.11 | `Init` starts the stream with the parameters as they stand. A second one gives `AlreadyInitialised`; a wrong value gives `OutOfRange`; before selecting, `NotInitialised`. A failed `Init` leaves the receiver selected, and a corrected second `Init` works. | P 3.15, D |
| 4.12 | `Uninit` stops the stream. When it returns, no callback is running and none will come. It returns within 2 s even if the receiver is stuck or gone. | P 3.16, A, D |
| 4.13 | `Init` and `Uninit` called from inside a callback return `Fail` and do not hang. | D |
| 4.14 | `GetErrorString` gives a non-empty static string for every error code and for unknown ones. In our own words. | P 3.9, D |
| 4.15 | `GetLastError` gives file, function, line and message of the last failure, for a receiver or, with NULL, for the library. `GetLastErrorByType` knows types 0 and 1; 2 and 3 are the service's and give NULL. | P 3.10, 3.11, D |
| 4.16 | `DisableHeartbeat` succeeds and does nothing. `DebugEnable` switches logging to standard error by level. | P 3.12, 3.13, D |
| 4.17 | When a program closes a receiver, or ends normally, SDRplay's own service can use it again without a replug. libmirisdr-6 documents an open flag that returns the receiver to its ROM on close. Because that costs about a second on each close and the next open, it is a choice: a setting of the library, plus a small command-line tool that hands back idle receivers. | U, D |

## 5. The stream

| | Requirement | Source |
|---|---|---|
| 5.1 | `StreamACbFn` gets the samples as separate 16-bit I and Q arrays, full scale ±32768. `StreamBCbFn` gets tuner B's in dual tuner mode only. | P 3.21, 4, A |
| 5.2 | Processing order: DC correction, AGC, down-conversion, decimation, IQ correction. | P 3.15 |
| 5.3 | Callbacks come from a thread of the library's. A slow callback never holds up USB: it may take 25 ms now and then at 10 MS/s with nothing lost. If the program is slower than that for longer, samples are dropped and counted (5.5), and nothing deadlocks. | A, D |
| 5.4 | Blocks come at least every 20 ms when the computer is not overloaded. | A, D |
| 5.5 | `firstSampleNum` counts delivered samples, modulo 2^32. Where samples are missing, for any reason, it jumps by the number missing. SimpleHPSDR counts losses from it. | P 2.10.2, A |
| 5.6 | `reset` is 1 on the first block after `Init` and after any restart of the stream that breaks its timing, and 0 otherwise. | P 3.21 |
| 5.7 | `rfChanged`, `grChanged` and `fsChanged` are 1 on the first block with the new setting and 0 on all others. No sample in that block, or after it, is from the old setting; none before it is from the new. If a change falls inside a block, the block is split there. | P 2.10.2, A, D |
| 5.8 | Every accepted frequency change is followed by exactly one block with `rfChanged`, or by fewer only when a later change overtook it. SimpleScanner throws away all samples until it sees one, so a missing flag is half a second of silence. | A |
| 5.9 | Samples taken while the tuner settles after `Init` are not delivered. | D |
| 5.10 | `params->numSamples` equals the `numSamples` argument. | P 2.10.2 |
| 5.11 | Both transfer modes, isochronous (default) and bulk. | P 2.3.1 |

### 5.1 Rates

- `fsHz` from 2 to 10.66 MHz; outside gives `OutOfRange`. [A]
- The most bits per sample the USB allows at each rate. [U]
- A measured rate within 20 ppm of the one asked, over ten minutes, at `ppm` 0. [D]
- `ppm` corrects frequency and sample rate, −1000 to +1000. [P 2.3.2, D]

### 5.2 Low IF

Down-conversion to 0 Hz happens in exactly the six cases of P 3.15:

| `fsHz` | `bwType` | `ifType` | Delivered rate |
|---|---|---|---|
| 6.000 MHz | up to 1.536 MHz | 1.620 MHz | 2 MS/s [M, SimpleHPSDR's default mode] |
| 8.192 MHz | 1.536 MHz | 2.048 MHz | 2.048 MS/s [M] |
| 8.000 MHz | 1.536 MHz | 2.048 MHz | 2 MS/s [M] |
| 8.000 MHz | 5 MHz | 2.048 MHz | 2 MS/s [M] |
| 2.000 MHz | up to 300 kHz | 450 kHz | 500 kS/s [M] |
| 2.000 MHz | 600 kHz | 450 kHz | 1 MS/s [M] |

- The frequency asked for lands at 0 Hz, the spectrum the right way round, with no DC spike there. [P 3.15, M]
- The tuner has no 5 MHz filter at the 2.048 MHz IF [U], but SDRplay's library accepts the fourth case and delivers 2 MS/s [M]. It is accepted here too, with the 1.536 MHz filter, the widest that IF has. [D]
- Any other low IF setting is delivered as it comes from the converters. [D]

### 5.3 Decimation and filters

- Factors 1, 2, 4, 8, 16 and 32, after any down-conversion; others give `OutOfRange`. [P 2.5.2, A]
- Both values of `wideBandSignal` are accepted. Signals that would fold into the inner 80% of the output are at least 60 dB down; the inner 80% is flat within 0.5 dB. [A, D]
- `bwType` picks the tuner's filter. At zero IF the narrowest is 1.536 MHz [U]; 200, 300 and 600 kHz are then filtered in software. [D]

### 5.4 DC and IQ correction

With `DCenable`, the spike at the centre at zero IF is no more than 6 dB over the floor in a 1 kHz bandwidth from 2 s after a start, and from 0.5 s after a gain change or retune. With `IQenable`, images are at least 50 dB down. Each can be switched off. [P 2.5.2, D; the figures are targets]

## 6. Tuning and updates

| | Requirement | Source |
|---|---|---|
| 6.1 | `Update` applies the parameters its reasons name (P 3.17) and no others, even if the program has changed others too. | P 3.17 |
| 6.2 | All reasons in one call take effect together, or none does: a refused call changes nothing on the receiver. | D |
| 6.3 | Reasons that do not belong to the model give `InvalidParam`. | P 3.17, D |
| 6.4 | Frequencies above 0 and up to 2 GHz; outside gives `OutOfRange`. | A |
| 6.5 | `Update` may be called from any thread, including a callback, and while another call is under way. The calls take effect in order. | P 4 (its sample acknowledges overload from the callback), D |
| 6.6 | A frequency change inside a band: the call returns within 2 ms, and the first block with `rfChanged` arrives within 5 ms of it, median, at 7.68 MS/s. Across bands within 10 ms. (SDRplay's API: 12 to 17 ms, M.) | D, M |
| 6.7 | A gain change sent with a frequency change costs no extra time. | A, M |
| 6.8 | A scan that retunes without pause for an hour does not slow down, and is back to full speed within 100 ms after samples were lost or the computer was overloaded. (SDRplay's service stayed slow until restarted, M.) | M |
| 6.9 | A change of sample rate, IF or transfer mode may restart the stream (`reset`). Changes of frequency, gain, filter, antenna, notch, bias-T or decimation do not. | P 3.17, D |
| 6.10 | Fields the PDF names without saying what they do (`dcOffsetTuner`, `reCal`, `resetFlags`, `resetSlaveFlags`) are accepted and have no effect, with a debug message. This is the one exception to 2.6, because programs may set them without depending on them. `samplesPerPkt` is an output and is filled in. | P 2.3.2, 2.4.3, D |

## 7. Gain

### 7.1 What the parameters mean

- `gRdB` is the IF gain reduction, absolute: 0 is the most IF gain, 59 the least. The range is 20 to 59, or 0 to 59 with `minGr` at `EXTENDED_MIN_GR`; outside gives `OutOfRange`. [P 2.4.1, 2.4.2, 4; U gives the tuner's IF stage as 0 to 59 dB]
- `LNAstate` is a row position in the tables of 7.2 for the model, band and port. A state the band does not have gives `OutOfRange`. [P 5]
- When a retune moves to a band with fewer states, the call is accepted with the band's last state. The programs correct it themselves straight after. [A, D]

### 7.2 LNA gain reduction by state, in dB

The PDF prints footnote numbers against some figures; they are left out here. [P 5]

**RSP1**

| MHz | 0 | 1 | 2 | 3 |
|---|---|---|---|---|
| 0-420 | 0 | 24 | 19 | 43 |
| 420-1000 | 0 | 7 | 19 | 26 |
| 1000-2000 | 0 | 5 | 19 | 24 |

State 2 is the mixer alone, state 3 both.

**RSP1A** (RSP1B the same, except that its first row ends at 50 MHz and its second begins there)

| MHz | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |
|---|---|---|---|---|---|---|---|---|---|---|
| 0-60 | 0 | 6 | 12 | 18 | 37 | 42 | 61 | | | |
| 60-420 | 0 | 6 | 12 | 18 | 20 | 26 | 32 | 38 | 57 | 62 |
| 420-1000 | 0 | 7 | 13 | 19 | 20 | 27 | 33 | 39 | 45 | 64 |
| 1000-2000 | 0 | 6 | 12 | 20 | 26 | 32 | 38 | 43 | 62 | |

**RSP2**

| MHz | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|---|
| 0-420, ports A and B | 0 | 10 | 15 | 21 | 24 | 34 | 39 | 45 | 64 |
| 420-1000 | 0 | 7 | 10 | 17 | 22 | 41 | | | |
| 1000-2000 | 0 | 5 | 21 | 15 | 15 | 34 | | | |
| 0-60, Hi-Z | 0 | 6 | 12 | 18 | 37 | | | | |

**RSPduo**: as the RSP1A, and 0-60 on the Hi-Z port: 0, 6, 12, 18, 37.

**RSPdx and RSPdxR2**

| MHz | States from 0 |
|---|---|
| 0-2, HDR mode | 0 3 6 9 12 15 18 21 24 25 27 30 33 36 39 42 45 48 51 54 57 60 |
| 0-12 | 0 3 6 9 12 15 24 27 30 33 36 39 42 45 48 51 54 57 60 |
| 12-50 | 0 3 6 9 12 15 18 24 27 30 33 36 39 42 45 48 51 54 57 60 |
| 50-60 | 0 3 6 9 12 20 23 26 29 32 35 38 44 47 50 53 56 59 62 65 68 71 74 77 80 |
| 60-250 | 0 3 6 9 12 15 24 27 30 33 36 39 42 45 48 51 54 57 60 63 66 69 72 75 78 81 84 |
| 250-420 | 0 3 6 9 12 15 18 24 27 30 33 36 39 42 45 48 51 54 57 60 63 66 69 72 75 78 81 84 |
| 420-1000 | 0 7 10 13 16 19 22 25 31 34 37 40 43 46 49 52 55 58 61 64 67 |
| 1000-2000 | 0 5 8 11 14 17 20 32 35 38 41 44 47 50 53 56 59 62 65 |

A frequency on a boundary belongs to the upper band. [D]

### 7.3 Reaching a state

Each state is made with the board's real stages (pads, board amplifier, tuner LNA, mixer, AM stage; U lists them per board). Where no combination is within 1 dB of the table, the nearest is used, and the gain reported (7.4) is that of the stages really in use. A higher state never gives more gain than a lower one, except in the RSP1 and RSP2 rows where the table itself does. [D]

### 7.4 Gain events and `currGain`

| | Requirement | Source |
|---|---|---|
| 7.4.1 | A `GainChange` event comes once after `Init`, before or with the first samples, and once after every change of gain, whoever made it. | A |
| 7.4.2 | `gRdB` is the IF reduction in force, `lnaGRdB` the table's figure for the state, `currGain` the total gain in dB. | P 2.10.2, 4 |
| 7.4.3 | `currGain` + `gRdB` stays the same, within 0.1 dB, when only `gRdB` changes. Both programs rely on it. | A |
| 7.4.4 | **The level at the antenna, worked out as sample level − `currGain`, does not move** when the gain, filter, sample rate, IF or decimation changes: within 2 dB for any change within a band. | A, D |
| 7.4.5 | So `currGain` counts the tuner's loss with wide filters, which the core does not: about 8 dB at 5 MHz, 9.7 at 6, 11 at 7 and 12.2 at 8 MHz against 1.536 MHz. And it allows for the level step between zero and low IF that U mentions (about 12 dB, unexplained there): Q3. | U |
| 7.4.6 | Across bands the figure comes from the core's own stage gains. **The gain figures that SDRplay's service reports are not copied.** Levels in the programs may then read differently from SDRplay's API, by an amount to be measured and corrected with a signal of known level, per model: Q4. | D, decided by Chris 2026-12-17 |
| 7.4.7 | `gainVals` in the parameters holds the same current value, and the highest and lowest for the band. | P 2.4.3 |

### 7.5 AGC

The PDF names the modes (`100HZ`, `50HZ`, `5HZ`, `CTRL_EN`) and fields but does not describe the loop. It is therefore ours to design. Both programs switch it off; other programs get it by default. [P 2.5, A]

- It moves `gRdB` inside its allowed range so that the mean level of the samples settles within 3 dB of `setPoint_dBfs`. Set point limits by sample rate as in P 2.5.3. [P, D]
- The three fixed modes differ in speed, 100 Hz the fastest, 5 Hz the slowest. `CTRL_EN` uses `attack_ms`, `decay_ms`, `decay_delay_ms` and `decay_threshold_dB`. [P 2.5.2, D]
- It never slows a retune (6.6 holds with it on), and it does not hunt on a steady signal: no more than one change a second. [M: SDRplay's took retunes from 13 to 400-500 ms; D]

### 7.6 Overload

- `PowerOverloadChange` with `Overload_Detected` when the converters clip, within 50 ms. `Overload_Corrected` when they have stopped for a while. [P 2.10, D]
- After either event no further one is sent until the program acknowledges it with `Update_Ctrl_OverloadMsgAck`. A program that never acknowledges must still get its samples. [P 3.17, D]
- Programs acknowledge late, from another thread, up to a few hundred milliseconds after. [A]

## 8. Board features

| Feature | Parameter | Boards | Source |
|---|---|---|---|
| Antenna | `rspDxParams.antennaSel` A, B, C | RSPdx, RSPdxR2 | P 2.9 |
| | `rsp2TunerParams.antennaSel` A, B; `amPortSel` 1 is Hi-Z | RSP2 | P 2.7, 5 |
| | `rspDuoTunerParams.tuner1AmPortSel` 1 is Hi-Z | RSPduo tuner 1 | P 2.8, A |
| Bias-T | `biasTEnable` in the model's structure | all but the RSP1; port B on the RSPdx and RSP2, tuner 2 on the RSPduo | P, U |
| AM/FM notch | `rfNotchEnable` | all but the RSP1 | P, U |
| DAB notch | `rfDabNotchEnable` | RSP1A, RSP1B, RSPduo, RSPdx, RSPdxR2 | P, U |
| AM notch on Hi-Z | `tuner1AmNotchEnable` | RSPduo tuner 1 | P 2.8 |
| Reference output | `extRefOutputEn` | RSP2, RSPduo | P |

- **The bias-T is off** after `SelectDevice`, after `Uninit`, after `ReleaseDevice` and when the program ends normally, whatever it was before. A wrong voltage on an antenna socket can do damage. [D]
- **Hi-Z** works below 30 MHz in the core [U], while the PDF's tables go to 60 MHz. A frequency from 30 to 60 MHz on Hi-Z gives `OutOfRange`. [D]
- **HDR mode** (RSPdx, RSPdxR2; `hdrEnable`, `hdrBw` 200, 500, 1200, 1700 kHz) uses the core's direct sampling path below 2 MHz. The PDF allows it at ten listed frequencies only (P 3.15); here it works at any frequency below 2 MHz. Above, `hdrEnable` has no effect. [P 2.9, U, D]
- **RSPduo swaps** (P 3.18 to 3.20): `SwapRspDuoActiveTuner` in single tuner mode keeps all settings. The sample rate swap takes 6 and 8 MHz. `SwapRspDuoMode` between the modes offered. The structures the program holds are updated. [P]

## 9. Hardware facts found by measurement

Hardware observations: facts about the receivers, found by measurement. [M, all 2026-12-16 on the Mac Studio, RSPdx and RSP1]

- **RSPdx, filter bank and amplifier.** If the front end's filter bank is switched while the board amplifier is on, the amplifier can stay 7 to 10 dB low until it is next switched off. It did not happen when the amplifier was off during the switch and for at least 400 µs; 200 µs was sometimes too short.
- **libusb 1.0.30 on macOS** can hang while its last context closes, if a receiver leaves USB at that moment. Loading firmware makes the receiver leave.
- **Lost USB packets during continuous retuning** can make the core at `154ff16` report every later change late (about 50 ms) until the retuning pauses.
- **DC offset** drifts for a second or two after a start or a gain change.
- **RSP1 on macOS:** its USB data pipe can jam ("babble error") after minutes to hours. With SDRplay's service only a replug cured it. See 10.2.

## 10. Failures

| | Requirement | Source |
|---|---|---|
| 10.1 | Receiver unplugged: `DeviceRemoved` once, within 1 s. No crash, no hang, and `Uninit` and `ReleaseDevice` still work. | P 2.10.1, A |
| 10.2 | USB pipe stuck, or no samples for 1 s: the library restarts the stream by itself, without a replug and in the same process. The program sees `reset` and a jump in `firstSampleNum`, and samples again within 1 s of the restart. | M, D |
| 10.3 | If that fails three times running: `DeviceFailure` once. | P 2.10.1, D |
| 10.4 | Events are never lost because the program is slow with samples. | D |
| 10.5 | A program that crashes leaves the receiver usable by the next one without a replug. | D |
| 10.6 | No exception, abort or exit leaves the library. Wrong arguments give an error code. | D |

## 11. Acceptance

The writer delivers tests that need no receiver. The tester then runs the rest on the RSPdx and RSP1. Receive only; nothing here transmits.

**Without a receiver**, on macOS, Linux and Windows:
1. Every size, offset, constant and default of section 3.
2. Every function with NULL and wrong arguments, and out of order.
3. Sample numbers, flags and losses, with made-up USB data (U documents a null receiver for this).
4. Filters, down-conversion and decimation against 5.2 and 5.3.
5. A slow callback, and `Uninit` during one.
6. Clean under the address, undefined behaviour and thread sanitizers.

**With receivers:**

| Test | Pass |
|---|---|
| 10 minutes at 2, 6 (low IF), 7.68 and 10 MS/s | Nothing lost; rate within 20 ppm |
| Both receivers in one process at 7.68 MS/s, 30 minutes | Nothing lost |
| `rsp-bench` scan of 150-160 MHz, 1 hour | 6.6 and 6.8; no change unconfirmed |
| The same with all processor cores loaded for a minute | Back to full speed |
| Every LNA state in every band on a steady signal | 7.2 within 2 dB, 7.4.4 |
| 200 starts and stops | All work; none over 3 s |
| Unplug while streaming; jammed pipe | 10.1, 10.2 |
| Released SimpleScanner and SimpleHPSDR, unchanged, separate settings | A day of normal use |
| SDRplay's service after a hand-back | Lists and runs the receiver |

The other models have no hardware here. They are announced as untested until an owner reports.

## 12. Open questions and changes

| | Question | How to settle it |
|---|---|---|
| Q1 | What does `GetLastErrorByType` really return? | **Settled 2026-12-17:** a pointer, NULL when there is none |
| Q2 | Delivered sample rates of the low IF modes other than 6 MHz | **Settled 2026-12-17** on the RSPdx, API 3.15.1, 60 s each, nothing lost: see 5.2 |
| Q3 | The 12 dB step between zero and low IF: is it there on the RSPdx and RSP1? | Steady signal, both modes, after the writer's first version runs |
| Q4 | Level correction per model | A signal of known level, if Chris has a generator; otherwise the TS-590SG's S-meter as a rough check |

| Date | Change |
|---|---|
| 2026-12-17 | Draft 1 |
| 2026-12-17 | 7.4.6 decided by Chris: our own level calibration, none of SDRplay's gain figures |
| 2026-12-17 | Section 9 stays, decided by Chris |
| 2026-12-17 | Q1 and Q2 measured: 3.1 and 5.2 filled in, the 5 MHz low IF case now accepted |
| 2026-12-17 | Approved by Chris as version 1 |
| 2026-12-18 | 1, 9 and 11 shortened for publication. No requirement on the library changed |
