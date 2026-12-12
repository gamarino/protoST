# protoST mailbox send-cost benchmark

- binary: `/home/gamarino/.claude/jobs/b75953a8/tmp/st/tp/run.b7Cz3Y/protost`
- runs per case: 5 (median reported)
- load before: ` 17:58:02 up 14 days,  7:58,  1 user,  load average: 2,66, 1,72, 1,43`

## Uncontended enqueue (worker pool stopped, one producer)

| Case | Sends | Enqueue median (us) | ns / send | Drain median (us) |
|---|---|---|---|---|
| single producer | 2000 | 1349 | 674 | 3155 |
| single producer, 200k backlog | 200000 | 449001 | 2245 | 806622 |

## Contended enqueue (8 producer actors into one sink)

| PROTOST_WORKERS | Sends | Enqueue median (us) | ns / send | Full drain median (us) |
|---|---|---|---|---|
| 1 | 2000 | 3713 | 1856 | 3938 |
| 2 | 2000 | 2164 | 1082 | 3316 |
| 4 | 2000 | 1245 | 622 | 3077 |
| 6 | 2000 | 1037 | 518 | 3052 |

- load after: ` 17:58:11 up 14 days,  7:58,  1 user,  load average: 2,78, 1,78, 1,45`
- contended: no competing proto* benchmark was seen before, during or after the run.
