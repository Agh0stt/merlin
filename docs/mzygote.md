# MZygote startup services

MZygote is MerlinOS's userspace startup service manager. Kestrel starts
`/bin/mzygote.xf` after the kernel subsystems and initial shell task are ready.
MZygote reads `/etc/startup_programs.conf`, starts each configured service as a
detached process, and remains resident.

Each non-comment line has this form:

```text
/bin/service.xf RUN_IN_BG_AS_PROC=1 LOG=/tmp/logs/service.log
```

Use `LOG=/dev/null` to discard output. If `LOG=` is omitted, MZygote derives a
log name under `/tmp/logs/` from the executable name. MerlinOS clears that log
directory during MZygote startup, and each service log is truncated before its
process starts. A detached service receives EOF from the shell line-input
syscall and its console writes go to its configured log destination.

The same behavior is available from the shell:

```text
RUN_IN_BG_AS_PROC=1 /bin/bg_heartbeat.xf
RUN_IN_BG_AS_PROC=1 /bin/quiet_service.xf LOG=/dev/null
```

The default image includes `bg_heartbeat.xf` as a working example. After boot,
inspect its output with `cat /tmp/logs/bg_heartbeat.log`.
