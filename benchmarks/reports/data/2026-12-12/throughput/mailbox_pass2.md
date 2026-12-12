# protoST mailbox send-cost benchmark

- binary: `/home/gamarino/.claude/jobs/b75953a8/tmp/st/tp/run.kPWOJE/protost`
- runs per case: 5 (median reported)
- load before: ` 17:58:35 up 14 days,  7:59,  1 user,  load average: 3,37, 1,98, 1,53`

## Uncontended enqueue (worker pool stopped, one producer)

| Case | Sends | Enqueue median (us) | ns / send | Drain median (us) |
|---|---|---|---|---|
| single producer | 2000 | 1377 | 688 | 3234 |
| single producer, 200k backlog | 200000 | 486247 | 2431 | 857867 |

## Contended enqueue (8 producer actors into one sink)

| PROTOST_WORKERS | Sends | Enqueue median (us) | ns / send | Full drain median (us) |
|---|---|---|---|---|
| 1 | 2000 | 4577 | 2288 | 4821 |
| 2 | 2000 | 2575 | 1287 | 3176 |
| 4 | 2000 | 1448 | 724 | 3079 |
| 6 | 2000 | 1222 | 611 | 3399 |

- load after: ` 17:58:44 up 14 days,  7:59,  1 user,  load average: 3,09, 1,97, 1,53`
- contended: no competing proto* benchmark was seen before, during or after the run.
