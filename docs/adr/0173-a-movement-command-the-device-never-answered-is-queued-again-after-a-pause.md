# ADR 0173: A movement command the device never answered is queued again after a pause

<!-- doxygen-label: adr0173 -->

**Status:** Proposed · **Recorded:** 2026-12

## Context

A movement command (a position, a position with tilt, or a named command such as STOP) is one exchange: the hub sends
the start frame, and the device answers with a challenge that the hub answers in turn
([ADR 0043](0043-an-unconfirmed-movement-command-is-resent-once-to-a-device-that-normally-confirms.md)). The exchange
repeats the start frame as often as its attempt plan allows, inside the exchange budget
([ADR 0013](0013-blocking-exchange-on-the-esphome-loop.md),
[ADR 0075](0075-commands-and-the-key-pull-take-the-attempt-plan-and-early-attempts-listen-short.md)); a resting battery
device gets three attempts behind a long wake-up
([ADR 0095](0095-a-resting-battery-device-gets-a-2048-byte-wake-up-and-three-attempts.md)). All of those attempts of one
exchange fall within about 2.5 s.

A field log of four VELUX SSL solar roller shutters commanded together (28 commands) shows another failure. For 3 to
11 s at a time, none of the low-power receivers answers a start frame, and after that window every device answers
again. The attempts of one exchange land inside one such window, about 1 s apart. The exchange ends with no reply at
all, the command is dropped and that shutter never moves: the user sees that only two or three of the four covers
move. The status poll that follows a command does not repair it, because it is not a repeat of the command and the
hub never learns that the command was lost.

The cause of the windows is not known; the log shows only that they end by themselves. Listening longer inside the
exchange cannot help, because the budget bounds the exchange, and a budget of 12 s blocks the ESPHome loop for as
long ([ADR 0013](0013-blocking-exchange-on-the-esphome-loop.md)).

## Options considered

- **A longer exchange budget, or more attempts.** Rejected: it blocks the loop for the whole window on every command
  to a silent device, and it still fails when the window is longer than the budget.
- **Retry from the confirmation poll.** Rejected for the reason in [ADR 0043](0043-an-unconfirmed-movement-command-is-resent-once-to-a-device-that-normally-confirms.md):
  the poll is lost under the same conditions that lost the command.
- **Queue the command again after a pause** (chosen). The loop is free during the pause, and the pause can be longer
  than any budget.

## Decision

- **Only a silent exchange is queued again.** `process_pending_operation_()` re-queues a SET_POSITION,
  SET_POSITION_AND_TILT or DEVICE_COMMAND whose exchange ended `ExchangeOutcome::FAILED`: no reply to any attempt.
  A refusal, a capability rejection, a command the device challenged and never closed
  ([ADR 0043](0043-an-unconfirmed-movement-command-is-resent-once-to-a-device-that-normally-confirms.md)) and a
  command the hub did not send are not queued again, because they would end the same way.
- **Two re-queues, 4 s and then 10 s after the failed exchange ended.** `COMMAND_RETRY_DELAYS_MS` holds the pauses and
  `COMMAND_RETRY_MAX` their number; `PendingOperation::attempt` counts them. After the last one the hub logs that the
  command is still unanswered and gives it up.
- **A pause is a timer, not a queue entry.** The command waits under `decisions::command_retry_timer_id()`, keyed by the
  device like the other per-device timers. The operation queue and the radio are free until it fires, and the
  re-queued operation takes its place among the control operations.
- **A newer command for the device cancels the pending re-queue.** Every `queue_*` entry point of a cover calls
  `cancel_command_retry_()` first, so a position that waited for its pause never runs after the STOP that followed it.
- **The re-queue is the same operation.** It goes through the same guards, the same attempt plan and the same
  optimistic-state handling as a command from Home Assistant; nothing in the exchange engine changes.
- **A named command is reported once.** A command with a ticket reports its first try (`no answer from the device`);
  its re-queue carries no ticket, so the result of the action is not published twice.

## Consequences

- **A command lost to a silent window is delivered when the window has passed**, without the user repeating it. A
  window of up to about 14 s after the first exchange is covered (4 s and 10 s, each after a failed exchange of its own).
- **A command that was dropped before is acted on up to 14 s late.** A cover that sits in the open for that long
  moves later than the user expected; the entity shows the optimistic state meanwhile and the hub's own poll corrects
  it if the command never took effect. This is accepted in exchange for the command arriving at all.
- **A device that is really gone costs three exchanges instead of one**, each blocking the loop for up to the exchange
  budget, 4 s and 14 s apart. A device that does not answer for that long is already reported by the exchange-failure
  counters.
- **A re-queued command reaches a device that may have acted on the first copy.** Only a fully silent exchange is
  queued again, so the device sent no challenge to any copy; every movement command the hub sends names an absolute
  target or is a STOP, so a second delivery changes nothing.
- **A re-queue that succeeds is not published as a result.** The first try of a named command was reported as
  unanswered; the cover then moves and its status shows it.
- **Proposed until tested on hardware.** A first version of this change, on the installation of the log above,
  recovered every silent command on its first re-queue. The version recorded here has not been run on a device yet.

See also [ADR 0043](0043-an-unconfirmed-movement-command-is-resent-once-to-a-device-that-normally-confirms.md), which
covers the opposite case, a device that answered and then fell silent.
