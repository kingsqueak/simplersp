# simplersp: design

Draft 4, 2026-12-17, with the answers of `simplersp-spec-answers.md` and after the tester's fourth report. How simplersp will do what `simplersp-spec.md` asks. Numbers in brackets are sections of that specification. Built: everything in the specification but HDR mode (S59) and the RSPduo's dual tuner mode (S63). Figures marked "planned" are starting points to be measured.

## 1. The main choices

- **The library takes raw converter samples from libmirisdr-6 and does all further processing itself.** The core's `baseband` output is not used, except perhaps for HDR mode (Q1). So every mode has one path and one way of counting samples.
- **Every raw sample has a number**, its place in time since the stream started, lost samples included. Losses, retunes and settings are all ranges or points on that one line.
- **A program's settings are a target, not a list of orders.** `Update` writes the target. One thread brings the receiver to it.
- **There is one way to restart a stream:** end the run and start a new one. Rate changes, transfer mode changes and recovery all use it.

## 2. Threads

Each selected receiver has its own threads and shares none with another receiver [2.4].

| Thread | Lives | Does | Never does |
|---|---|---|---|
| **Control** | `SelectDevice` to `ReleaseDevice` | Every libmirisdr call for this receiver, except the read loop and its cancel. Opens, tunes, restarts, closes. | Call the program |
| **USB** | one run of the stream | Sits in `mirisdr_read_async()`. Copies samples into the ring. | Wait for the program, or make a setting |
| **Delivery** | `Init` to `Uninit` | Filters, AGC and overload measurement, and **all** calls to the program, samples and events alike | Call libmirisdr |

The program's own threads only check, write the target and wait. They never touch USB, except in `GetDevices`.

All callbacks of a receiver come from one thread, so two never run at once and an event keeps its place between the samples [7.4.1]. A callback may call `Update`, because `Update` waits for neither the delivery nor the control thread [6.5].

Why the control thread is alone with libmirisdr: the core has no lock around its settings and asks for one control thread (`doc/c-api.md`, Threads).

The core's sample callback can run on the control thread too, while that thread waits for a USB request. So it takes only the ring's lock, which is held just long enough to update positions, and the control thread holds no lock while it calls the core.

## 3. Who owns what

| Thing | Owner | Others |
|---|---|---|
| Open or closed, the list of selected receivers, the lock between processes | the library, one mutex | |
| The parameter structures the program writes to | the program [4.10] | `Init` and `Update` copy from them, in the calling thread. No other thread reads them |
| Output fields in them (`gainVals`, `samplesPerPkt`) | written by the delivery thread before the matching event | the program reads them |
| The **target**: the accepted settings | the receiver, under its settings mutex | `Init` and `Update` write, the control thread copies |
| The **planner**: a null receiver of the same board | the same mutex | `Update` checks settings with it |
| The core's device handle | the control thread | the only call from elsewhere is `mirisdr_cancel_async()`, which the core allows |
| The ring of raw samples, and the list of marks | the receiver | USB thread writes, delivery thread reads |
| Filter and AGC state | the delivery thread | AGC asks for gain through the target |

Locks are taken in the order library, settings, ring. The library has two: one held over listing, selecting and releasing, which can take seconds, and one for the table of selected receivers, held for a moment only. `Update` and the like take just the second, so a receiver that is slow to open holds up no other. None is held while the program is called.

Threads hold shared ownership of the receiver's state, so a thread that outlives a `ReleaseDevice` (section 6) never touches freed memory. `dev` is a number looked up in a table, not an address, so an old or wrong handle gives an error and not a crash [10.6].

### Checking before acting

`Update` has to refuse a bad request at once and change nothing [6.2], while the control thread may be busy with the receiver. `mirisdr_tune_check()` on the real device may not run next to a tune. So each receiver also keeps a null device, `mirisdr_open_null()`, set to the same board. It answers the same question without USB. `Update` then:

1. takes the settings mutex,
2. copies the fields its reasons name into a copy of the target [6.1],
3. checks the copy against the specification's ranges and with the planner,
4. refuses, or makes the copy the target, gives it the next number and wakes the control thread.

It returns then, without waiting for the receiver. That meets the 2 ms of 6.6 also when a band change takes longer. What it costs: a USB failure after that shows as recovery or `DeviceFailure` (section 10 of the specification), not as a return code (Q4).

## 4. How a change is tied to its sample

### 4.1 From the target to the receiver

The control thread compares the target with what is in force and sends the difference as one `mirisdr_tune()`, so frequency, gain, filter and front end go together [6.7]. **It sends the next one only when the last one is confirmed in the stream.** If the program, or the AGC, changes the target several times meanwhile, the newest one goes next and covers the others. That is the "later change overtook it" of 5.8.

Each tune carries its number in `change_tag`. The target keeps, per kind (frequency, gain, rate), the number of the last request. So the stream knows which flags a confirmation settles, also where two requests became one tune, or where the frequency asked for was the one in force already.

### 4.2 From the receiver to the sample

With a change callback set, the core flips a marker that travels in the packet headers, and reports twice: DIRTY, from which sample on the change may show, and CLEAN, from which sample on the new setting holds. Both count raw samples, lost ones included, as `mirisdr_get_buffer_info()` does for the buffers. Both can come before the samples they are about, as the core looks at all headers of a transfer first.

The core may report DIRTY for the packet before the one being delivered. So the delivery thread always keeps the newest packet back until the next one has arrived. That delays those few samples by one transfer, about 1 ms, and nothing else.

### 4.3 From raw samples to delivered ones

The delivery thread walks along the line of raw samples. The ones to leave out are: lost ones, dirty ones, those taken while the tuner settles after a start [5.9], and those dropped because the program was too slow.

- A delivered sample belongs to a raw position, m × decimation, counted from where the run or the decimation began. The oscillator of the down-conversion is worked out from the raw position as well, where it repeats within 4096 samples, as it does without a clock correction; else it runs on from sample to sample. So the output's time grid never shifts, whatever is missing.
- **A delivered sample goes out only if every raw sample its filters used was good, and from one setting.** After a hole the filters start empty and fill again. With the narrowest output this loses a fraction of a millisecond more.
- `firstSampleNum` is the place on the output's grid. A hole of any kind therefore shows as a jump of the right size without any special case [5.5].
- **A change of gain alone leaves nothing out** (Q2). The samples from DIRTY to CLEAN go out with the block before, the filters go on, and the block from CLEAN on carries `grChanged`. If CLEAN is more than 10 ms away, the stream goes on without waiting, and the flag comes as soon as it is known. With `SIMPLERSP_GAIN_GAP=1` in the environment when the receiver is selected, a gain change is treated like a retune, to compare the two.
- A request that changes nothing on the receiver is not sent to it. Its flag goes on the next block.
- A CLEAN always starts a new block. That block carries the flags of all requests the tune covered, and no other block does [5.7]. The `GainChange` event goes out just before it.

### 4.4 When packets are lost

At `154ff16`, a packet lost while a change is on its way makes the core wait until the marker has been quiet for 250 ms. I measured this on the null device: the CLEAN came after 250 ms. Under continuous retuning that is the late confirmation of section 9, and it misses the 100 ms of 6.8.

Because simplersp has only one change on its way at a time, the marker's level alone says whether it has arrived: the level is in every packet header. So the core has a small change: **with exactly one flip outstanding, the first packet after a gap settles it at once.** If the level is new, the change is dirty from before the gap and clean after the packet plus the settling time. If it is still old, the change is yet to come. It is of use to any program, comes with a test beside the core's own, and is a commit of its own.

### 4.5 Restarts

A new run counts its raw samples from 0. The delivery thread gets a "new run" mark and sets `reset` on the next block. `firstSampleNum` starts at 0 after `Init`. After a restart of the library's own it goes on, with the samples missed worked out from the computer's clock [5.6, 10.2]. Requests not confirmed before the restart get their flags on the first block after it.

### 4.6 The ring and the time it takes

The ring holds 2 million raw samples, 8 MB, which is about 200 ms at the highest rate. When it is full, the USB thread drops samples until half of it is free, as one long hole is better than many small ones. Only the numbers go on. Marks and events have a list of their own that is never dropped [5.3, 10.4].

A transfer brings about 1 ms of samples. Expected for a retune inside a band at 7.68 MS/s: request 1 ms, settling 0.25 to 0.4 ms, transfer 1 to 2 ms, so about 3 ms against the 5 allowed [6.6]. To be measured by the tester.

## 5. Processing

In the delivery thread, per block: DC correction, measurement for AGC and overload, down-conversion, filter for the bandwidths the tuner lacks, decimation, IQ correction, rounding to 16 bits [5.2]. At low IF the order of the IQ correction is Q6.

Built (`samples.h`), in this order, on floating point numbers, per block:

- **DC correction.** The offset is followed from sample to sample (time constant 3 ms) and taken off. The offset wanders by a few hertz at some tunings, and 5.4 measures it in a 1 kHz band where the noise is far below one converter step, so a slower follower leaves too much (test report 3, T11). This takes out about 50 Hz to either side of the centre. After a start, a retune or switching it on, it is a plain average of what has come so far, so it is right from the first sample. In the six low IF cases it is always on: the converters' offset lands one IF beside the frequency asked for, which at 1 MS/s out is still inside what is delivered.
- **IQ correction.** A signal that carries a little of its own mirror image has a mean of its square that a clean one does not have. That mean, over half a second, gives the amount, and the image is taken off. It needs no test signal, and takes one figure for the whole band. A DC offset, or an AM or CW station the receiver is tuned right onto, has such a mean without any imbalance. So the measuring is done on the second difference of the samples, which keeps the amount and all but removes what is near the centre; and a result worse than an image 20 dB down is not believed. At low IF it comes here, before the down-conversion (Q6), as afterwards the image lies on the wanted band.
- **Down-conversion**, in the six cases of 5.2 only. The receiver's oscillator is one IF above the frequency asked for (Q7), so the samples are turned up by the IF. Where exactly the frequency lies in the stream is asked of libmirisdr, not assumed.
- **One filter**, which does the decimation of the low IF case, the decimation the program asked for, and a `bwType` narrower than the tuner's filter, all at once: a windowed sinc (Kaiser) made when the setting changes. For decimation by n it is flat to 0.4/n of the rate and 70 dB down from 0.6/n on, so what folds into the inner 80% of the output is at least 60 dB down [5.3]. For a bandwidth it is flat over the bandwidth and down at one and a half times it. Both values of `wideBandSignal` get this filter. Its length is limited to what one processor core does easily (10⁹ multiplications a second); that only shortens it for a narrow `bwType` without decimation at 6 MS/s and more, where it then comes down more slowly.
- **Rounding** to 16 bits. The chain has a gain of 1.

With nothing switched on the samples are copied as they came. The cost on the Mac this was written on is 2 to 15% of one core, the most at 10 MS/s with decimation by 32.

A change of decimation, filter or correction by `Update` reaches the delivery thread with the block it holds from, without a new start [6.9]. A new filter starts empty, so its length in samples is left out, and counted. `fsChanged` is set whenever the delivered rate changes, and `firstSampleNum` goes on from the last number at the new rate (Q8). Another IF moves the oscillator, and is a new start.

Overload detection (built, `agc.h`) measures in the delivery thread, on the converters' samples before any correction: that is where a level means clipping. Only there is it known which samples are of a settled tuner. The AGC measures in the delivery thread, on each block as the program gets it, which carries the number of the target it comes with. A change that needs no tune takes its place after every change still ahead of the delivered samples, so an older one never gives the samples an older number (T18); a clip in the raw samples a block was made of is passed on to it, if the tuner had settled. A clipped sample is one at ±32000 or beyond, which every format libmirisdr delivers reaches at full scale, or one a jump of 49152 or more from its neighbour, as a converter that wraps instead of clipping gives. The AGC takes the power of the delivered samples with their DC taken out: out of band signals and noise in the raw samples do not count (T15b).

- **Overload [7.6].**
  - **What makes one:** at least 10 clipped samples in the last 50 ms of the stream, in at least 3 different milliseconds. One impulse is none, however long it rings through the filters: it lies in one or two. Steady clipping is told after 2 to 3 ms, weak clipping of 200 samples a second and more within 50 ms.
  - **What counts:** only samples of a settled tuner. After any change the receiver is sent (frequency, LNA state, `gRdB`, filter, antenna, notches, the AGC's steps), the settling is taken to last from the first sample the change may show in until **2 ms after** libmirisdr calls it settled, which is itself 0.1 to 0.4 ms after the change. After `Init` and any other start it is the first 2 ms of the stream. The program gets its samples earlier than that; only the overload waits (test report 12). The samples of a gain change count no more than those of a retune, though the program gets them all. A change that never is confirmed hides clipping for 50 ms, not longer.
  - **Retunes:** nothing starts afresh with one. The 50 ms go on over them, so a scanner's stays add up. A program that stays less than about 3 ms on each frequency leaves no sample that counts: then no overload begins, and one that stands does not end.
  - **The end:** `Overload_Corrected` when the above has not been so for 100 ms, at least 10 ms of it heard. That is about 150 ms after the last clip, with and without retunes.
  - After either event, nothing more until `Update_Ctrl_OverloadMsgAck`; then whatever is true by then, at once. The events go through the delivery like the others [10.4], and the samples never wait for an acknowledgement.
- **AGC [7.5].** It hears only delivered samples of the gain the target has: none while a change is on its way, and not the first 2 ms after one. It compares the mean level over a window with the set point, and keeps still within 3 dB of it. Much too loud, 6 dB over the set point in a window of 10, 20 or 200 ms for the 100, 50 and 5 Hz modes: one step to the set point at once. Just over the band: by the mean over 0.5 s, as a carrier that wanders reads a few dB high in many short windows while its mean is right (T20). A clip: at least 10 dB at once. Too quiet by the mean over 0.5 s, so a fading signal that wavers across the band's edge still counts: one step up, aimed 1.5 dB under the set point, and never twice within a second. Each step up also measures how far the level moved for a dB of `gRdB`, which near the top of the range is more than one (T17); the next steps are sized by that. Within a second of a step up, a step down comes only for a clip or a level 9 dB over the set point, which is the signal rising and not the step overshooting. A clip ends with a step down, and the gain it went to is the most the AGC takes for 30 s, or until the program changes anything but an overload acknowledgement: a strong signal outside the program's band can clip the converters at a gain the set point would want, and the AGC then stays under the set point instead of clipping again and again (T19). So a steady signal is never hunted. `CTRL_EN` takes its attack, decay, decay delay and threshold from the program, and a 0 there means the 50 Hz mode's. The step goes into the target as a new `gRdB`, inside minGr to 59, and the LNA state stays the program's. The program gets a `GainChange` event and no `grChanged` (Q13). A retune waiting is not held up: the AGC only asks when nothing is on its way, and its change is one tune like any other.

LNA states [7.2, 7.3] are worked out per board and frequency from the planner's stage gains. Built:

- The planner asks libmirisdr what each stage is worth at the frequency: the board's amplifier, the tuner's LNA, mixer and AM stage, and each pad. Their gains add up, so every combination has a known reduction. It takes some 25 checks of 0.2 µs each, so nothing is kept between calls.
- A state gets the combination nearest to the table's figure. Of two as near, the one with more gain. Of two with the same gain, the one that switches off an amplifier nearest the antenna, and uses the pads only for the rest: a pad costs noise and nothing else.
- `lnaGRdB` is the table's figure. `currGain` is the gain of the stages in use, less the pads, less what a wide filter costs [7.4.5]. Of 1832 states over all models and 22 frequencies, 1812 are within 1 dB of the table. The furthest is 5 dB off: the last state of the RSP1A and RSPduo just under 1 GHz, where the amplifier has less gain than the table takes off.
- A `GainChange` event goes out whenever `currGain`, `gRdB` or `lnaGRdB` is not what the last event said, so also after a retune to another band or a change of filter [7.4.1]. `grChanged` is only set when the program named the gain.
- An `LNAstate` the band does not have is refused when the call names the gain. When it is left over from another band, the band's last state is used, and the program's own field is left alone [7.1].

## 5a. The front end [8]

Built: the antennas (RSPdx A, B, C; RSP2 A, B and its Hi-Z; the RSPduo's Hi-Z on tuner 1), the bias-T, the notches and the reference output. They go to libmirisdr as part of the tune, so a change of any of them is one tune like a retune: the samples while it settles are left out, without `rfChanged`. What a board or tuner lacks is refused with `NotEnabled` and its name, from the capabilities libmirisdr gives. The PDF's AM/FM notch is libmirisdr's broadcast FM and MW notches together; on the RSPduo's Hi-Z input the MW notch is `tuner1AmNotchEnable`. On a Hi-Z input the LNA states are its own table, and a frequency from 30 MHz less the IF up is `OutOfRange`.

**The bias-T is switched off** by a tune of its own after `SelectDevice`, on boards that have one, and after `Uninit` or a failure, with every other setting as it was. `ReleaseDevice`, `Close` and the exit handler close the receiver, and libmirisdr's close switches it off. A program that set it on at `Init` gets it on again at the next `Init`.

**The RSPduo** [2.5, 8]. Single tuner mode on either tuner. `SwapRspDuoActiveTuner` and `SwapRspDuoMode` (single tuner mode only) stop the stream, change the parameters and the tuner, and start it again, inside the library: the program's callbacks stay, and it sees `reset` and sample numbers from 0, as after an `Init`. The settings go over to the other tuner as they are, but for what that tuner lacks: tuner 1 has the Hi-Z input, which the swap's own argument chooses, and tuner 2 the bias-T, which is off on tuner 1. If the new start is refused, everything goes back as it was, the stream starts again, and the program gets the error (S62). Dual tuner mode, and with it the rate swap, is not built (S63).

**HDR mode is not built** (S59), by Chris's decision. It is an optional step after step 9, built only when he asks for it.

## 6. How a stop is made safe

### 6.1 `Uninit`

1. Refuse if called from this receiver's own callback [4.13]. The delivery thread is known by its id.
2. Mark the receiver as stopping. From here no new callback begins.
3. Wait until a callback that is running has returned, and end the delivery thread. **From here on the program hears nothing**, whatever USB does.
4. Cancel the stream and have the control thread switch the bias-T off and end the run.
5. Wait for that, up to a limit that keeps the total under 2 s (1.5 s). Normally it takes some 50 ms.

If the limit passes, the receiver does not answer. The core itself may wait 2 s for one request and 5 s for its transfers. `Uninit` returns and the control thread finishes on its own. It owns the handle, so nothing is freed under it. `Init`, `SelectDevice` and `GetDevices` treat that receiver as busy until it is through. In that case the bias-T cannot be promised off.

A callback of the program that never returns is the one thing step 3 cannot bound (Q5). After 2 s there is a line in the log.

### 6.2 `ReleaseDevice` and `Close`

`ReleaseDevice` does an `Uninit` if needed, then has the control thread close the handle and ends it, with the same limit. `Close` does this for all receivers at once.

The PDF tells programs to unload the library after `Close` (section 6), and a thread left running in unloaded code crashes the program. So `Close` waits longer for a thread left behind, and if it still runs, keeps the library loaded instead.

### 6.3 The program ends without `Close`

`Open` registers an exit handler that does the same as `Close`, with a short limit. It also switches the bias-T off [8]. Windows is Q10. After a crash the system frees the lock between processes and the USB handle. The next open stops a stream still running (the core does that) and starts from known settings [10.5].

### 6.4 Failures while running

The control thread also watches the stream: the read loop ending, or no samples for 1 s.

- The receiver is no longer in the USB list: `DeviceRemoved`, once, and the receiver stays selected until the program releases it. Nothing more is sent to it. `Update` gives `Fail` and `Init` `HwError`, both saying it was unplugged; `Uninit` and `ReleaseDevice` work. Plugged in again, it is listed and can be selected anew [10.1] (S60).
- A setting the receiver refuses, or that fails on the USB, is tried once more. If that fails too, or a change does not show in the stream within 2 s, it counts as a failure like the two above (Q4).
- Otherwise a new run. If that fails too, close the receiver, open it again, set everything again, new run. A run of 2 s or more ends a series. After three failures in a row, `DeviceFailure`, once [10.2, 10.3] (S61).

An `Uninit` during this takes effect between two steps, or by the limit of 6.1.

libusb on macOS can hang while its **last** context closes, if a receiver leaves USB at that moment [9]. simplersp keeps a context of its own from the first listing to `Close`, so the core's are never the last while firmware loads.

## 7. Listing, and the lock between processes

- The lock is a lock on a file, taken by the system for the process. The system drops it when the process ends, however it ends [4.3].
- Each selected receiver has such a file lock too, named after its USB port. `GetDevices` leaves out a receiver whose lock is held, without touching it.
- A receiver held by other software is found by trying to claim its USB interface, which sends nothing to the receiver and fails if another program holds it (Q9).
- Serials of receivers fresh from power-on come from `MIRISDR_LIST_PROBE_SERIAL` [4.5]. Receivers without one are numbered by USB port, counting those in use, so a number does not move when another program takes one [4.6].
- `SelectDevice` loads the firmware if needed, which takes about a second after power-on.

## 8. Changes to the core

Each is a commit of its own with a test, in a form the core's author could take:

1. `getentropy` on macOS, so that it builds. Done.
2. Change reports settle at once after a loss when one flip is outstanding (4.4). Done.
3. RSPdx: amplifier off while the filter bank switches, and for 600 µs after [9]. Done, after the tester's report: the core switched both in one go, the amplifier first. The amplifier is on again before the tuner's words go out, as the core already waits 200 µs between the two. The tester's own trial switched it on 2 ms after the tune instead, so this order still has to be shown on a receiver.

## 9. Testing without a receiver

The null device cannot run `mirisdr_read_async()`. So the stream code sees the receiver through a small interface with two versions: the real one, and a test one that feeds made-up packets through `mirisdr_feed_bulk()` from a thread of its own. The test one can also lose packets, stall, vanish, and delay its answers, so sections 4 to 6 above are tested as they run. The test packets carry their own sample number as signal, so a test can see which raw sample came out where. For section 5 they carry tones, a DC offset and an imbalance instead, in the packet forms of 14, 12 and 10 bits, and the test looks at what the program gets. The processing has a test of its own on made-up signals as well (`test_samples.cpp`), which also checks every filter's response.

No test lists or opens a real receiver.

The workflow `.github/workflows/simplersp.yml` runs these tests on each push, on the systems of 2.2: macOS arm64 and x64, Linux x64 and arm64, Windows x64 with MSVC and with MSYS2. On macOS and Linux they also run under the address, undefined behaviour and thread sanitizers [11]. It also installs the library, builds a small program against the installed header, and checks that nothing is installed under SDRplay's names [3.5]. It never runs `simplersp_handback` beyond its help.

## 10. Known risks

- The core reads some counters across threads without locks. The thread sanitizer may report those. They would be fixed in the core, not hidden.
- The core prints its refusals and transfer errors to standard error, whatever `DebugEnable` says.
- The figures of 5.4 (DC spike, 50 dB of image rejection) rest on correction in software, and can only be shown on a receiver.
- At 10 MS/s in isochronous mode, the API's default, USB leaves 8 bits per sample. Bulk gives 12.
- With `SIMPLERSP_ROM_ON_CLOSE=1` a receiver goes back to its ROM when it is closed [4.17], and `ReleaseDevice` and `Close` may take 4 s longer before they give up waiting. The variable is read at `sdrplay_api_Open`. `simplersp_handback` sets it and selects and releases every idle receiver, one that is on its ROM already too.
