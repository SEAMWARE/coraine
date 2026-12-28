### Fixed

- corDB: a broker that took writes at full speed into a store of millions of entities stood still for up to 1.5 s while a snapshot was written, and a write could wait 5 s or more for room in the log. A snapshot is now written and synced 4 MiB at a time, with the disk left to the log in between, and the room kept ahead in the log follows the write rate: 0.16 s at most in the same test, at a higher and steadier rate ([Writers during a snapshot](doc/performance.md#writers-during-a-snapshot)).
