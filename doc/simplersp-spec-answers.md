Answers to QUESTIONS.md, approved by Chris. They are an addendum to the
specification, version 1, and win where the two differ. Commit this text
unchanged as doc/simplersp-spec-answers.md, and move the questions to
"Answered" in QUESTIONS.md. "Default" means: build the default you wrote.

Q1.  Default. 6.9 gets this one exception.

Q2.  Split by kind of change.
     Frequency change, alone or with others: default. The settling samples
     are left out and firstSampleNum jumps.
     Change of gain only: nothing is left out. The samples taken while the
     gain settles are delivered before the block with grChanged, and
     firstSampleNum runs on without a jump. 5.7 is relaxed for this case:
     those samples may belong to neither setting. The filters are not
     emptied. Reason: programs step the gain while a station is being
     heard, and a hole each time may be audible.
     Make it one internal switch, so the tester can compare both ways.

Q3.  Default.

Q4.  Default, with an addition. If the receiver refuses or fails a change
     that Update has accepted, try again. If that fails too, treat it as a
     failure under 10.2 and 10.3 and record it for GetLastError. Never drop
     it silently: programs hold back all samples until they see rfChanged.

Q5.  Default, with an addition: after 2 s of waiting for the callback,
     write one line to the log.

Q6.  Default.
Q7.  Default.
Q8.  Default.

Q9.  Default, with a limit. The check must not detach a kernel driver, set
     a configuration or reset the device. If the tester finds that it
     disturbs a running program, it will be taken out.

Q10. Default.
Q11. Default.
Q12. Default.
Q13. Default.
Q14. Default.
Q15. Default. To be looked at again before step 8.

S1 to S22. Default.

S23. Default, with an addition: the reason is also given by
     GetLastError(NULL), so that missing USB permissions on Linux can be
     found without DebugEnable.

S24. Default.
S25. Default.

S26. Default, with three additions. Systems clean up old files in /tmp, so
     after taking a lock, check that the path still names the file you
     locked, and if not, try again. The files must be usable by every user
     of the computer. Do not follow symbolic links when opening them.

Also:
- The core change for packets lost during a retune (design 4.4) is
  approved, as a commit of its own with its test.
- 8 bits per sample at 10 MS/s in isochronous mode is accepted.

Now start step 4 of the brief. Before that, bring what is already built in
line with S23 and S26. Hand over a build after the step, and say what was
checked and what was not.
