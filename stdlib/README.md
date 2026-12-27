# asyncio for ZYRON

Build the compiler from this branch with GNU Make on Linux. The older VS Code
binary lacks the timer builtins. From the repository root run

    make -j2
    build/zyron run tests/asyncio/main.zy -I stdlib
    bash tests/asyncio/run.sh build/zyron

Example

```zy
use asyncio
async func worker(x):
    await asyncio.sleep(10)
    give x + 1
show(await asyncio.gather([worker(1), worker(2)]))
```

ZYRON schedules an async call immediately. create_task(task) and run(task)
validate and return the same handle. Use await at module level. No nested loop.
sleep(ms) uses a monotonic timer (whole milliseconds, 0 through 2147483647).
cancel(task) requests cooperative cancellation. timeout(task, ms) cancels
the task on expiry, so rescue can intercept CancelledError. No preemption.
Cancellation does not propagate to other independently scheduled tasks.
The VM drains remaining work before exit.

gather(list) returns results in input order, wait(list) returns the handles.
Both snapshot the list at first execution and propagate the first error
encountered in input order. Other jobs keep running. Observe their errors too.

Queue() is unbounded FIFO with await put(x), await get() and qsize().
Lock() and Semaphore(n) have await acquire() and synchronous release().
Use ensure to release a held permit. Event() has set(), clear(), is_set()
and await wait(). Contended primitives retry on a 1 ms timer, without fairness
guarantees. Use timeout for waits that may never be signalled.
