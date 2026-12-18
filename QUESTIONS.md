# Questions from the writer

To the author of `doc/simplersp-spec.md`, version 1 of 2026-12-17. Answers come as changes to the specification or as `doc/simplersp-spec-answers.md`, which wins where the two differ. Until then the default is what gets built. Numbers in brackets are sections of the specification.

**Note on numbers:** the specification has its own Q1 to Q4 in section 12. The ones here are separate: please cite them as "writer's Q1".

## Open

Small points, built as written unless told otherwise. S27 to S37 stand, by the answers to test reports 1 and 2:

| | Point | Default |
|---|---|---|
| S27 | Changing the transfer mode while the stream runs [5.11, 6.9] | 6.9 speaks of it, but no reason in P 3.17 names `devParams->mode`, and by 6.1 nothing else may be applied. So the mode is read at `Init` only |
| S28 | `Update_Tuner_DcOffset` and `Update_Tuner_LoMode` [6.1] | The table in P 3.17 has the fields of the two the other way round from their names. Either reason checks `loMode`. `dcOffsetTuner` has no effect anyway |
| S29 | `samplesPerPkt` [6.10] | 2016, the most samples a block can have. Blocks are often smaller |
| S30 | After `DeviceFailure` [10.3] | The stream stays off until `Uninit` and `Init`. `Update` gives `Fail` meanwhile, `Init` without `Uninit` `AlreadyInitialised` |
| S31 | Two stage combinations as near to a state's figure [7.3] | The one with more gain. With the same gain: amplifier off before LNA off before mixer off, pads only for the rest |
| S32 | `GainChange` after a retune or a change of filter [7.4.1] | Sent whenever `currGain`, `gRdB` or `lnaGRdB` differs from the last event. `grChanged` only when the program named the gain |
| S33 | An `LNAstate` the band does not have [7.1] | `OutOfRange` when the call names the gain, also together with a frequency. Otherwise the band's last state. The program's `LNAstate` field is not written to |
| S34 | The last LNA state of the RSP1A and RSPduo from about 900 MHz to 1 GHz [7.3] | Up to 5 dB short of the table's 64, as the amplifier has less gain there. `currGain` says what it really is |
| S35 | Test report 1, T1: when the RSPdx's amplifier comes on again | Before the tuner's words, 600 µs after the filter bank moved, not 2 ms after the tune as in the tester's trial. Section 9 gives 400 µs as enough, and the core wants the amplifier settled before the tuner calibrates. To be confirmed on the RSPdx |
| S36 | Test report 1, T3: the kernel driver message | Taken to come from the listing's claim just before the open. The open now waits up to 300 ms for the system to show the receiver as free. A guess until tried on a receiver |
| S37 | `SIMPLERSP_ROM_ON_CLOSE` [4.17] | `1` switches it on, anything else is off. Read at `sdrplay_api_Open`. A program that ends without `ReleaseDevice` or `Close` hands back only if it ends normally, and within the time the design's 6.3 allows |
| S38 | Test report 2, T6: a receiver without a USB configuration | Free, when it still has none 20 ms later. It is not claimed for the check, as that could set a configuration. Not tried on a receiver |
| S39 | Test report 2, T7: the RSPdx's amplifier | Counted 4 dB lower than the core's figure from 60 to 250 MHz, on the RSPdx only. The core's figures are the RSPdx-R2's. This rests on one receiver at 162.4 MHz. The step with the amplifier in and out, at some frequencies from 30 MHz to 2 GHz, would settle the other bands |
| S40 | Test report 2, T8: a receiver another program is using | `GetDevices` now gives that as a reason in `GetLastError(NULL)` too, as it does for one the user may not open (S23). The tool prints it |
| S41 | `wideBandSignal` [5.3] | One filter for both values: flat within 0.25 dB over the inner 80% of the output, 70 dB down where signals would fold into it |
| S42 | A narrow `bwType` in software [5.3] | Flat over the bandwidth, 60 dB down from one and a half times it (200 kHz: from 150 kHz off the centre). Without decimation at 6 MS/s and more the filter is cut short to save the processor, and comes down more slowly. At a low IF where the tuner has no filter as narrow (200 kHz at 1.62 MHz) the same filter is used |
| S43 | DC correction [5.2, 5.4] | Always on in the six low IF cases, whatever `DCenable` says: the offset is not at the centre there, and nobody wants it. At zero IF, and at a low IF delivered as it comes, `DCenable` decides. It follows the offset from sample to sample with a time constant of 3 ms, so it takes out about 50 Hz to either side of the centre: a signal 200 Hz off loses 0.3 dB, 1 kHz off nothing measurable. Right from the first sample after a start or retune (changed after test report 3, T11: it was 30 ms, once a block, and fell behind an offset that wanders) |
| S44 | IQ correction [5.4] | Measured on the signals themselves, one figure for the whole band, averaged over 0.5 s. With no signal in the band there is nothing to measure, and nothing to correct. What lies within a few kHz of the centre hardly counts, as a station tuned right onto looks like an imbalance. The correction never goes beyond what an image 20 dB down would need. Tested on a made-up imbalance only: what it does on a tuner is for the tester |
| S45 | What a new filter costs [5.5, 6.9] | After a start, a retune, or a change of decimation or `bwType`, the filter's length in samples is left out and counted in `firstSampleNum`: 0.02 to 0.35 ms more than without a filter |
| S46 | `grChanged` with a filter [5.7] | The filter delays the signal by half its length, and the flag is not moved by that. So the new gain shows up to 0.17 ms after the first sample of the flagged block, not on it |
| S47 | The level at a low IF (spec Q3) [7.4.5] | Nothing is allowed for in `currGain` yet. The software has a gain of 1, so what the tester measures between zero and low IF is the receiver's own step |
| S48 | Block sizes with decimation [4.12] | At most 2016 delivered samples, often fewer: a block is made of what has arrived, and is not held back to fill it |
| S49 | Test report 3, T8b: a receiver another program has open, on macOS | Reported as in use by another program. macOS keeps no user from a USB device, so a refused open means another holder, such as SDRplay's service. On Linux a refused open still says the user may not open it |
| S50 | Test report 3, T13: the threads that move samples | Ask to run ahead of ordinary work: on macOS the class for what a user is looking at, on Windows one step above normal. On Linux nothing is asked: more needs a right to real time, and that is the program's call |
| S51 | Test report 3, T12: the image at 10 MS/s | Not changed. The correction has one figure for the whole band; across an 8 MHz filter the tuner's imbalance changes with frequency, and following that needs a filter of its own. SDRplay's library is no better there (46.3 dB) |
| S52 | The AGC's loop [7.5] | Measured on the samples the program gets, after the filters and corrections, with their DC taken out: the set point is their level (T15, T15b). Clipping is seen in the raw samples, where it shows. Within 3 dB of the set point it keeps still. Much too loud, more than 6 dB over the set point in a window of 10, 20 or 200 ms (100, 50, 5 Hz): one step to the set point at once, and more at once while it is still falling. A little too loud or too quiet: by the mean over the decay delay (0.5 s), at most one step a second; down to the set point, up to 1.5 dB under it. So a signal that wanders across the band's edges in short windows makes no swings (T20). Steps are sized by how far the level moved for a dB of `gRdB` in the last steps up, within 0.8 to 1.6 (T17). Within a second of a step up, a step down only for a level 9 dB over the band's top or a clip. Only samples of the gain in force count, and not the first 2 ms after a change |
| S53 | `CTRL_EN` with its fields at 0, their defaults [7.5] | Each 0 means the 50 Hz mode's value: attack window 20 ms, decay window 100 ms, decay delay 0.5 s, threshold 3 dB |
| S54 | The set point's top [7.5, P 2.5.3] | -20 dBfs, or 0 with `minGr` at its extended value. Outside the PDF's range for the rate: `OutOfRange` while the AGC is on; with it off the set point is not looked at |
| S55 | Overload [7.6] | A sample at ±32000 or beyond is a clip, in every format, and so is a jump of 49152 or more between neighbouring samples, which a converter that wraps instead of clipping gives (T14). An overload is at least 10 of them in the last 50 ms, in at least 3 different milliseconds; it is over after 100 ms in which that was not so, about 150 ms after the last clip. Clipping counts only once the tuner has settled, which is taken to be 2 ms after libmirisdr says so, and what is counted goes on over retunes (report 12). After an acknowledgement, the state at that moment: nothing if it is what was last told. All by the converters' samples, so an overload the AGC cures is corrected after the cure |
| S56 | Notches [8] | The PDF's AM/FM notch is libmirisdr's broadcast FM and MW notches together. On the RSPduo's Hi-Z input the MW notch follows `tuner1AmNotchEnable` instead |
| S57 | Bias-T off at `SelectDevice` [8] | By a tune with everything at its default and the bias-T off, on boards that have one. So the receiver is tuned once, to 100 MHz, before `Init`. The RSP1 gets nothing |
| S58 | A change of antenna, bias-T, notch or reference output while running [8, 6.9] | One tune like a retune, without a new start: the samples while it settles are left out and counted, and no flag is set, as the PDF has none for them |
| S59 | HDR mode [8] | Not built, by Chris's decision: `hdrEnable` gives `NotEnabled`, "HDR mode: not built yet". An optional step after step 9, built only when Chris asks for it. Why it is a step of its own: libmirisdr's direct sampling in a stream of raw samples has one gain step, its amplifier on or off, so `gRdB` would have nothing to move; its baseband stream has a digital gain of 0 to 59 dB, but is a stream of its own kind, with floating point samples |
| S60 | How an unplugged receiver is told from a failing one [10.1] | After a run breaks, by whether its USB port is still on the list. `DeviceRemoved` only if it is not; nothing is sent to it after that, not even the bias-T off. Within 1 s, as libusb ends the transfers at once. An unplug during `Init` gives `HwError` and no event, as the program has not heard the stream begin |
| S61 | Opening again after failures [10.2] | The second failed run in a row closes the receiver and opens it again before the third, without a USB reset: libmirisdr's open is all the core offers, and it stops a stream still running. A failure to open counts as a failed run |
| S62 | The RSPduo swaps [P 3.18, 3.20] | Only after `Init`, else `NotInitialised`; not from a callback (S3). Done as `Uninit` and `Init` inside the library, so the program sees `reset` and `firstSampleNum` from 0. On tuner 1 the bias-T is off, as it has none. If the `Init` inside refuses, the parameters and tuner go back, the stream starts again as it was, and the swap gives the error. Other models: `InvalidParam`. `SwapRspDuoMode` to any mode but single tuner gives `InvalidMode`, as `SelectDevice` does (2.5) |
| S63 | The RSPduo's dual tuner mode [2.5] | Not built: the specification wants it but does not require it. `GetDevices` does not offer it, and `SwapRspDuoDualTunerModeSampleRate`, which only that mode and master and slave use, gives `InvalidParam`. Like HDR, an optional step after step 9, if Chris wants it |
| S64 | A gain the AGC chose that clips [7.5, 7.6] | The step down that ends the clip sets the most gain the AGC takes for 30 s, or until `Init` or an `Update` with any reason but `Ctrl_OverloadMsgAck`. It may then stay under the set point. After 30 s it tries once more. The slope it learns from its steps up is kept within 0.8 to 1.6 dB a dB, so one step measured on a wandering signal cannot make the next much too big (T19) |
| S65 | Level correction per model: the specification's Q4 [7.4.6] | Not built yet, by Chris's word: it waits for a signal of known level. First rough data (report 11, by ear against the TS-590SG's S meter): on the RSPdx on 75 m, levels read about 17 dB low on simplersp and about 6 dB low on SDRplay's library, so simplersp is about 11 dB under it. Suggested aim: match SDRplay's library per band and model, so one meter calibration in a program fits both. When measured, the correction goes into the gain figure (`currGain`) per model and band, from the measurement only, never from SDRplay's figures |
| S66 | The RSP1 skips 32 to 60 samples about 2 ms after `Init` at 6, 8 and 9 MS/s (T21, report 11) [5.5] | Left as it is for now: under 10 µs once, and far less than SDRplay's library loses there. Without a receiver I cannot tell a real gap from packets counted wrongly at the start; a look needs a recording of the raw USB data at those rates |

## For the specification's author to know

- **Lost packets during a retune (section 9).** I found the cause in the core's source and measured it without a receiver: one packet lost while a change is on its way delays its confirmation by 250 ms. The design has a small core change for it (`doc/simplersp-design.md`, 4.4). **Approved** as a commit of its own.
- **Isochronous mode at 10 MS/s carries 8 bits per sample**, bulk 12 at the core's default USB figure. 5.1 asks for the most bits USB allows and the PDF makes isochronous the default, so programs at 10 MS/s get 8 bits unless they ask for bulk. **Accepted.**

## Answered

On 2026-12-17, approved by Chris. The answers as given are in `doc/simplersp-spec-answers.md`, this is a summary beside the questions.

### Q1. HDR mode crosses 2 MHz: may the stream restart? [6.9, 8]

6.9 says a frequency change never restarts the stream. Direct sampling takes one converter only, so the sample format changes. At 2 MS/s that converter sees only 0 to 1 MHz, so its rate has to go up as well. Neither can change without a restart. The core does the same.

**Default:** with `hdrEnable` set, a tune that crosses 2 MHz, and switching `hdrEnable` below 2 MHz, restart the stream, with `reset` and `rfChanged` on the same block. Tunes that stay on one side do not.

**Answer:** default. 6.9 gets this one exception.

### Q2. Samples during a retune or gain change: left out and counted as missing? [5.5, 5.7]

While the tuner settles (about 0.1 to 0.4 ms in a band, more across bands) samples belong to neither setting. 5.7 allows them neither before nor after the change, so they have to be left out. By 5.5 `firstSampleNum` then jumps. SimpleHPSDR counts losses from it, so it would count a loss at every retune and every AGC step.

**Default:** left out, and the number jumps. This keeps the time right and follows both sentences. The other ways are to leave them out without a jump, or to put zeros there.

**Answer:** split. **Frequency change, alone or with others:** default. **Change of gain only:** nothing is left out, `firstSampleNum` runs on, the samples taken while the gain settles come before the block with `grChanged`, and the filters are not emptied. One internal switch, so that both ways can be compared.

### Q3. Which flags does the first block after `Init` carry? [5.6, 5.7]

Only `reset` is named. A program could also expect `rfChanged`, `grChanged` and `fsChanged`, as everything is new.

**Default:** only `reset`. After a later restart, `reset` plus the flags of changes not yet confirmed.

**Answer:** default.

### Q4. May `Update` return before the receiver has the change? [6.2, 6.6]

The call has to return within 2 ms, but some tunes take longer (L band, a board filter switching, a restart).

**Default:** `Update` checks everything, returns `Success` when the change is accepted, and the receiver follows. Wrong values are still refused at once. A USB failure after that leads to a restart or `DeviceFailure`, so `HwError`, `RfUpdateError`, `GainUpdateError` and `FsUpdateError` never come from `Update`.

**Answer:** default, with an addition. A change the receiver refuses or fails after `Update` accepted it is tried again. If that fails too, it is a failure under 10.2 and 10.3, recorded for `GetLastError`, and never dropped silently.

### Q5. `Uninit` while the program's callback does not return [4.12]

Two promises collide: no callback is running when it returns, and it returns within 2 s.

**Default:** the first one wins. The 2 s hold for a stuck or missing receiver, and `Uninit` waits for the callback as long as it takes. Returning early would let the program free memory its callback still uses.

**Answer:** default, with an addition: after 2 s of waiting for the callback, one line in the log.

### Q6. IQ correction at low IF [5.2, 5.4]

5.2 puts it last, after the down-conversion. At low IF the image comes from the other side of the local oscillator and lands on the wanted band. After down-conversion and filtering the other side is gone, and nothing is left to correct with. The core gives about 37 dB of image rejection by itself, 5.4 asks for 50.

**Default:** at zero IF as written. At low IF the IQ correction runs on the raw samples, before the down-conversion. A program cannot see the order, only the result.

**Answer:** default.

### Q7. A low IF outside the six cases: where is the frequency asked for? [5.2]

"Delivered as it comes from the converters" does not say where the local oscillator sits.

**Default:** the oscillator is one IF above the frequency asked for, so the signal lies at −IF in the samples, the right way round. It is the side the tuner's filter passes.

**Answer:** default.

### Q8. What do `fsChanged` and `reset` do when the delivered rate changes by other means? [5.7, 6.9]

Decimation, `bwType` and `ifType` can change the delivered rate without `fsHz` changing.

**Default:** `fsChanged` whenever the delivered rate changes, and after `Update_Dev_Fs` and `Update_Dev_Ppm`. Decimation does it without `reset`. From the change on, `firstSampleNum` counts at the new rate, carrying on from the last number.

**Answer:** default.

### Q9. Finding a receiver that other software holds [4.4]

Programs using simplersp can be told apart without touching the receiver. For others (SDRplay's service, other users of the core) the only way I see is to open the USB device and try to claim its interface. Nothing is sent to the receiver, and the claim fails if it is in use.

**Default:** do that. **For the tester:** with another program streaming, `GetDevices` in a loop must not cost it a sample. Also whether SDRplay's service holds a receiver that no program has selected. If it does, it would not be listed.

**Answer:** default, with a limit: the check must not detach a kernel driver, set a configuration or reset the device. It is taken out if the tester finds that it disturbs a running program.

### Q10. Bias-T off at a normal end without `ReleaseDevice`, on Windows [8]

macOS and Linux run an exit handler in which USB still works. On Windows a DLL is told only after its threads have been ended, when waiting for USB is not safe.

**Default:** promised on macOS and Linux. On Windows only with `Uninit`, `ReleaseDevice` or `Close`, and the README says so.

**Answer:** default.

### Q11. How is "hand the receiver back on close" switched on? [4.17]

3.1 names exactly 20 functions, so there is none for it. Programs started from the Finder or Dock do not get a shell's environment variables.

**Default:** no extra function. An environment variable `SIMPLERSP_HAND_BACK=1`, off when not set, and the command-line tool for everything else. A settings file could come later.

**Answer:** default.

### Q12. `LockDeviceApi` when another program holds the lock [4.3]

Wait or fail? Waiting for ever repeats the trouble 4.3 describes.

**Default:** wait up to 5 s, then `Fail`. A second call by the program that has the lock succeeds. `GetDevices` and `SelectDevice` work without the lock.

**Answer:** default.

### Q13. AGC and the program's `gRdB` [7.4, 7.5]

When AGC moves the gain, does it write `gRdB` in the program's structure? And what does `Update_Tuner_Gr` do while AGC is on?

**Default:** the library never writes `gRdB` or `LNAstate`, also not when a retune takes the band's last state (7.1). The event and `gainVals` say what is in force. With AGC on, `Update_Tuner_Gr` applies `LNAstate`, and takes `gRdB` as the value AGC goes on from.

**Answer:** default.

### Q14. The shape of the software filters for 200, 300 and 600 kHz [5.3]

**Default:** `bwType` is the full width. Flat within 0.5 dB over the inner 80% of it, 60 dB down from 120% on.

**Answer:** default.

### Q15. Rates and filters in dual tuner mode [2.5, 8]

The specification gives no rates for it.

**Default:** `fsHz` 6 MHz with the 1.620 MHz IF or 8 MHz with the 2.048 MHz IF, both tuners the same, 2 MS/s delivered for each tuner before decimation. Others give `OutOfRange`. Needed for step 8 only.

**Answer:** default. To be looked at again before step 8.

## Small points, answered

All as the default says, with additions to S23 and S26.

| | Point | Default |
|---|---|---|
| S1 | `Open` twice [4.1] | The second succeeds and changes nothing. The first `Close` closes |
| S2 | Error code before `Open` and after `Close` [4.1] | `Fail`. `GetErrorString` works always, and `GetLastError(NULL)` too |
| S3 | `ReleaseDevice`, `Close` and the swaps from inside a callback [4.13] | `Fail`, like `Init` and `Uninit` |
| S4 | NULL callbacks in `Init` | `StreamACbFn` is required, else `InvalidParam`. `EventCbFn` may be NULL. `StreamBCbFn` is required in dual tuner mode only |
| S5 | `tuner` in `Update` | On one-tuner models A and Both are the same. Neither, or a tuner not selected, gives `InvalidParam` |
| S6 | `Update` before `Init` | `NotInitialised`. Parameters written before `Init` need no `Update` |
| S7 | `loMode` `Undefined`, `bwType` or `ifType` `Undefined` | `NotEnabled` for the first, as 2.6 refuses all but the default. `OutOfRange` for the other two |
| S8 | Wrong values in structures of another model | Not looked at |
| S9 | Fractions of a hertz [6.4] | Rounded to 1 Hz, as the core takes whole hertz. Below 1 Hz becomes 1 Hz |
| S10 | Hi-Z with a low IF [8] | The core's 30 MHz limit is on the oscillator, so the limit for the frequency is 30 MHz less the IF |
| S11 | `ppm` [5.1] | The core has no correction. The library asks it for a rate and frequency scaled by `ppm`. A positive value means the receiver's clock runs fast |
| S12 | Overload not acknowledged, then `Uninit` and `Init` [7.6] | `Init` starts afresh, as if acknowledged |
| S13 | `SelectDevice` for a receiver that is gone or taken meanwhile | `Fail`, with the reason in `GetLastError` |
| S14 | Several things wrong in one call [4.1, 10.6] | Looked at in this order: library not open, NULL argument, no receiver selected, wrong value |
| S15 | `time` in `GetLastErrorByType` [4.15] | Milliseconds since 1970. The PDF gives no unit. 0 when there is no error |
| S16 | `DebugEnable` levels [4.16] | Each shows its own kind and the more serious ones: `Verbose`, `Warning`, `Error`, `Message`, from most output to least. Another number gives `InvalidParam`. The PDF only names them |
| S17 | `GetLastError` when nothing has failed [4.15] | An empty structure, never NULL, as programs print it without looking. `GetLastErrorByType` gives NULL |
| S18 | `UnlockDeviceApi` without holding the lock [4.3] | `Fail` |
| S19 | RSPduo in single tuner mode with `tuner` as listed, both [4.7, 4.8] | Tuner A, and the structure says so after `SelectDevice`. Neither gives `InvalidParam`. Dual tuner mode is not listed until it is built (step 8), and gives `InvalidMode` |
| S20 | An error of a call on a selected receiver [4.15] | Kept for the receiver and as the library's last one, so `GetLastError(NULL)` tells of it too |
| S21 | `ReleaseDevice` on a receiver that does not answer [4.9, 4.12] | `Success` after at most 1.5 s. The receiver is not listed and cannot be selected until it has answered or failed |
| S22 | What names a receiver in `SelectDevice` [4.8] | `SerNo` and `hwVer` together. A receiver without a serial has only a number, which can be another one's after a replug |
| S23 | A receiver the system does not let this user open [4.4] | Not listed, as it cannot be selected. With `DebugEnable` there is a line about it. **Answer:** also in `GetLastError(NULL)` |
| S24 | Receivers libmirisdr-6 knows and the specification does not name: nRSP-ST, TV sticks [2.1] | Not listed |
| S25 | Numbers for receivers without a serial [4.6] | By USB port, RSP1s first, counting those in use. Unplugging one moves those after it up |
| S26 | Where the locks are on macOS and Linux [4.3] | Files `/tmp/simplersp-*.lock`, which stay there empty. A program in Apple's app sandbox may not reach them. Then `LockDeviceApi` gives `Fail`, and selecting still works, as only one program can claim a receiver's USB interface. **Answer:** default, and the lock is checked to be on the file the path still names, every user can use the files, and symbolic links are not followed |
