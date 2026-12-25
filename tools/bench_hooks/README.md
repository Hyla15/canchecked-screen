# Bench hooks

Measuring and trial code for the bench. It is **never part of the firmware**: `apply.py` puts it into a worktree of its
own, and that build goes on the board for as long as the measurement takes.

```
git worktree add --detach C:/repo/canchecked-bench HEAD
python tools/bench_hooks/apply.py C:/repo/canchecked-bench
cd C:/repo/canchecked-bench && pio run -e dash -t upload --upload-port <the dashboard's port>
```

After that the console knows, besides its own commands:

| Command | Effect |
|---|---|
| `bclear`, `b+ <hex>` | empties the buffer / adds bytes to it (at most 190 a line) |
| `btrial on\|off` | the buffer is the display.json now and `me442` the active profile; nothing of it is saved, also not from the web page |
| `brounds` | the display task's updates since the last time: how many a second, how long they took, how far apart |
| `bload <s>`, `bload last` | how busy both cores are, by task, and the chip's temperature / the last answer again |
| `bcontact <open us> <closed us>` | the dashboard's own contact is bad for five seconds: for about so long at a time it does not see the bus, while its error frames do get there (`bench.py contact`) |
| `bblock <us> <times>` | keeps the interrupts of the CAN task's core off for 1 ms to `<us>`, over and over, as an erase of the flash does (`bench.py buffer`) |
| `bpins` | the CAN transceiver's lines: how much of the time they are low (dominant) |
| `bext <bytes>` | from the next restart on `malloc()` takes what is larger than that from PSRAM (0: as built, 512; 4096 is how it was before) |
| `bsay on\|off` | tells at once when an alarm begins, and when the RPM is gone or there again; also after a restart, until `off` |
| `bheap` | what is in use of the internal memory, by the size of the blocks: how many, and bytes |
| `bboot`, `bboot me442`, `btimes` | restarts (the second: with the profile of the ECU that the simulator plays, as in a trial) / the time from that restart to the first picture, page and values |
| `bget`, `bhex`, `btime`, `bdel`, `bpost`, `bput <path>` | a request to the board's own web server, with the buffer as its content |
| `bcut <path> <KB>` | a `PUT` that breaks off after so many KB of the buffer |
| `bloop <path> <s>` | the same `GET` over and over |
| `bkeep <path>`, `bfill <KB>` | an answer, or so many letters, into the buffer |
| `bspoil <path>` | leaves half of a stored file, as a bad block can / the second time: puts it back as it was |
| `brecord on\|off` | starts and stops a recording, as a finger on the screen does |
| `bsize <path>` | how many bytes a stored file has (-1: there is none) |
| `btake <KB>\|-1` | the storage says it has only so much free / the truth again |
| `bpage <password>` | opens the web page on the home network with this password (saved in wifi.json) |
| `bopen <address>`, `bopen off` | the web page is open for that PC as it is on the dashboard's own Wi-Fi, also after a restart / for nobody: always do this at the end |
| `bshadow`, `bshot` | keeps a copy of what goes to the panel (slow) / gives it, as rows of hex |

`tools/bench_speed.py` uses them to measure pages and the start.
