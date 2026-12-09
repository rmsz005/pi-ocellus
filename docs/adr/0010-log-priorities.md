# 0010. Log with sd-daemon priority prefixes

* Status: Accepted
* Date: 2026-10-10

## Context

ocellus wrote every line to stderr the same way, so under systemd the journal
stored them all at one priority (`info`): `journalctl -p err` found nothing
and a camera error looked like a routine message.

## Decision

* `src/log.h` is the only way to log: `LOG_ERR`, `LOG_WARN` and `LOG_INFO`.
  It writes `<3>` (error), `<4>` (warning) or `<6>` (info) at the start of
  every line (the sd-daemon stderr convention; journald reads it).
* Levels: error is a real failure (camera, encoder or I/O error, fatal
  start-up error); warning is something recovered from or caused by a client
  (a fallback, a retry, a bad command, a dropped client); info is the rest.
* Message text does not change, so existing greps keep working. Errors keep
  their `ERROR:` label; warnings and info have none.
* Prefixes are on only when stderr is not a terminal (`isatty`, decided once
  at start-up), so a manual run stays readable.
* The unit sets `SyslogLevelPrefix=true` (the default) explicitly; it must
  never be `false`.
* New code uses the helper, not `std::cerr`.

## Consequences

* `journalctl -u ocellus -p warning` shows what needs attention.
* A line piped through something other than journald (a log file) carries
  the `<n>` prefix; only a terminal is detected.
* No tool parses ocellus's stderr (ocellusctl talks over the socket).
