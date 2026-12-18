# Where simplersp's content comes from

Kept by the writer, for each file of simplersp. "Spec" is `doc/simplersp-spec.md` with its section, "PDF" is SDRplay's *Software Defined Radio API* revision 3.15 with its section, "core" is libmirisdr-6 at commit `154ff16`. Everything not named here is libmirisdr-6's own.

## The writer

Claude (Fable 5.2, `claude-fable-5-2`, later Opus 5.5, `claude-opus-5-5`), in a separate Claude Code session in `~/src/simplersp`, started on 2026-12-17.

Checked at the start: the session's context held no instructions from a `CLAUDE.md`, an `AGENTS.md` or memory files. It held the task from the session that started this one, Claude Code's own instructions, the Git status of this folder and account details.

## Sources read

| Date | Source | How much |
|---|---|---|
| 2026-12-17 | `BRIEF.md`, the writer's task | whole |
| 2026-12-17 | `SPEC.md`, version 1 | whole |
| 2026-12-17 | `SDRplay_API_Specification_v3.15.pdf`, SHA-256 `b6a8d7f7…07eee9`, as the specification names it | whole, as text made by `pdftotext` |
| 2026-12-17 | core: `README.md`, `doc/c-api.md`, `include/mirisdr.h` | whole |
| 2026-12-17 | core: `src/async.c`, `src/events.c`, `src/null.c`, `src/streaming.c`, `src/async.h`, `src/structs.h`, the two `CMakeLists.txt` | whole |
| 2026-12-17 | core: `src/libmirisdr.c`, `src/soft.c`, `src/reg.c`, `src/gain.c`, `src/miri_test.c` (the test of the change reports), `src/miri_eeprom.c` | in part |
| 2026-12-17 | core: `src/hard.c`, `src/sdrplay.c`, `src/devices.c`, `doc/eeprom.md` | searched, single lines seen |
| 2026-12-17 | core, for step 3: `src/devices.c`, `src/null.c` | whole |
| 2026-12-17 | core, for step 3: opening and closing in `src/libmirisdr.c` and `src/firmware.c`, the bias-T in `src/soft.c` and `src/sdrplay.c` | in part |
| 2026-12-17 | libusb 1.0.30's `libusb.h` | searched |
| 2026-12-17 | macOS SDK: `sys/random.h`, `unistd.h` | searched for `getentropy` |

## Material not allowed

None was opened or read.

The writer is a language model and cannot list what its training held. No code was knowingly recalled from SDRplay's software or from another driver or plug-in for these receivers.

## Files

| File | Content from |
|---|---|
| `doc/simplersp-spec.md` | copy of `SPEC.md`, with the changes dated in its section 12. Not the writer's work |
| `doc/simplersp-spec-answers.md` | the answers to `QUESTIONS.md`, given by Chris on 2026-12-17, unchanged. Not the writer's work |
| `doc/simplersp-design.md` | own design, from the spec. The behaviour of the core from the files above. The 250 ms of 4.4 and the sample formats in 10 were measured on the core's null device |
| `QUESTIONS.md` | own |
| `PROVENANCE.md` | own |
| `simplersp/include/sdrplay_api.h` | names, values, types and defaults from PDF 2.1 to 2.10 and 3, typed anew, with the corrections of spec 3.1. Layout checked against spec 3.3. Comments own |
| `simplersp/src/abi_checks.inc` | made by `tests/make_abi_checks.py` from spec 3.3 and the PDF's text, not from the header |
| `simplersp/src/abi_checks.h`, `simplersp/tests/make_abi_checks.py` | own |
| `simplersp/src/api.cpp` | spec 3.1, 4 and 10.6, PDF 3 |
| `simplersp/src/library.h`, `library.cpp` | spec 2.4, 2.5, 4.1 to 4.10, design 3, 6.2, 6.3 and 7. The documentation of `dlopen`, `dladdr`, `atexit` and Windows' `GetModuleHandleEx` |
| `simplersp/src/receiver.h`, `receiver.cpp` | design 2 to 4 and 6, spec 4.11 to 4.13, 6 and 10. The rules for threads, cancelling and buffers from the core's `doc/c-api.md` and `src/async.c` |
| `simplersp/src/stream.h`, `stream.cpp` | design 4, spec 5. When reports on changes come from the core's `src/events.c` |
| `simplersp/src/settings.h`, `settings.cpp` | spec 2.6, 5.1, 6.1 to 6.4, 6.10 and 7.1 to 7.4, the reasons and fields of P 3.17, the core's `include/mirisdr.h`. The LNA state tables are copied from spec 7.2, the filter losses from spec 7.4.5. How a state is made of stages is own: the stage gains are asked of the core at run time |
| `simplersp/src/agc.h`, `agc.cpp` | spec 7.5 and 7.6, design 5, P 2.5.3 for the set point's limits. The loop is own |
| `simplersp/tests/test_agc.cpp` | own, from spec 7.5 and 7.6 |
| `simplersp/src/samples.h`, `samples.cpp` | spec 5.2 to 5.4, design 5. The filter is a windowed sinc with Kaiser's window and his rule of thumb for its length, the IQ correction the textbook one from the mean of the squared signal; both written from memory of the mathematics, not of any program |
| `simplersp/tests/test_samples.cpp` | own, from spec 5.2 to 5.4 and the tester's report 3 (T11) |
| `simplersp/tests/test_handback.cpp`, `handback_main.c` | own, from spec 4.17 and the tester's reports 2 and 3 (T8, T8a) |
| `simplersp/src/parameters.h`, `parameters.cpp` | spec 3.4 and the PDF sections it names |
| `simplersp/src/usb.h`, `refused.h` | own, design 9 |
| `simplersp/src/real_usb.cpp` | spec 2.1, 4.4, 4.5, 8 (bias-T) and 9 (libusb on macOS), the core's `include/mirisdr.h`, libusb's header. The names of the boards and the form of a port's name from the core's `src/devices.c` |
| `simplersp/src/locks.h`, `locks.cpp` | spec 4.3, design 7. The documentation of `flock`, `open` and Windows' `CreateEvent` |
| `simplersp/src/errors.h`, `errors.cpp` | spec 4.14 to 4.16. The error texts are own, from the names of the codes |
| `simplersp/CMakeLists.txt`, `tests/check_exports.cmake` | own, with CMake's, Apple's and GNU's documented linker options |
| `simplersp/tests/test_header.c`, `test_wrong_use.cpp`, `from_c.c`, `from_c.h`, `check.h` | own, from spec 3, 4 and 10.6 |
| `simplersp/tests/defaults.inc` | made by `tests/make_abi_checks.py` from the PDF's text, not from the code |
| `simplersp/tests/fake_usb.h`, `test_receivers.cpp` | own, from spec 2.4, 2.5, 3.4, 4 and 10.6 |
| `simplersp/tools/simplersp_handback.c` | spec 4.17 and the tester's report 1 (T2), simplersp's own header. `MIRISDR_OPEN_ROM_ON_CLOSE` from the core's `doc/c-api.md` |
| `simplersp/tests/pace.h` | own. Windows' waitable timers from general knowledge of its documented functions, checked against MinGW's headers |
| `simplersp/tests/fake_stream.h` | own. The form of a USB packet from the core's `src/events.c`, `src/async.c`, `src/convert/` and its test `src/miri_test.c` |
| `simplersp/tests/test_stream.cpp` | own, from spec 4 to 6 and 10, and 5.2 to 5.4 with Q6 to Q8 |
| `.github/workflows/simplersp.yml` | own, from spec 2.2 and 11. How libusb and pthreads4w are set up on Windows is taken from the core's `.github/workflows/windows.yml`. The workflow syntax and the runner names are from general knowledge of GitHub Actions, not looked up |

## Changes to libmirisdr-6's files

| File | Change | From |
|---|---|---|
| `src/miri_eeprom.c` | includes `sys/random.h` on macOS | the macOS SDK's header, which declares `getentropy` there |
| `src/events.c`, `src/miri_test.c` | a change is confirmed at once after lost packets when only one is on its way, with a test | own, after the approved design 4.4 |
| `src/soft.c`, `src/scan.c`, `src/miri_test.c` | RSPdx-R2: the amplifier is off while the filter bank switches, with a test | spec 9 and the tester's report 1 (T1): what was measured, no code. The pins from the core's `src/sdrplay.c` |
| `src/miri_test.c` | a bound on the number of hops in that RSPdx-R2 test, where GCC warned | own |
| `README.md` | a section on simplersp: building, what it does and does not do, using it with a program, handing back, build options | own, from the spec and design |
| `CMakeLists.txt` | option `ENABLE_SIMPLERSP`, off by default, adds the folder `simplersp/` | own |
