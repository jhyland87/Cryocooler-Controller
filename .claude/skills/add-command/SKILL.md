---
name: add-command
description: Add a console command to the ESP32 firmware end-to-end (handler, command table, native tests, README row, optional dashboard button). Use when adding, renaming or removing a serial / dashboard console command such as "show x", "set x <value>" or "run x".
---

# Add a console command

Every command lives in one table, `commandMap[]` in
[`src/commands.cpp`](../../../src/commands.cpp). The USB serial console, ESP-NOW,
the dashboard console and the display's CTRL page all run lines through it, so one
entry reaches all four. The constraints are in
[`.claude/rules/firmware-commands.md`](../../rules/firmware-commands.md); read it
first.

## Steps

1. **Name it.** `<verb> <item>` with a verb from `verbs[]`. The longest matching
   name wins, so `show fsm history` can sit beside `show fsm`. Check `help <verb>`
   for the existing items and match their wording.

2. **Handler** in `src/commands.cpp`, next to its relatives:
   ```cpp
   static void handleThing(const char* args, Print& out) {
       // args: the rest of the line, leading whitespace stripped, "" if none.
       // Guard clauses first; print [ERR] and return without changing anything.
       out.println(F("[OK] ..."));
   }
   ```
   - Parse numbers with `strtoul(args, &end, 10)`, then reject trailing text and
     out-of-range values before any cast (see `handleCoolingPump`,
     `handleFaultPush`).
   - Keep it outside `#ifdef ARDUINO` when a stub in `test/test_native/stubs/` can
     stand in for what it calls. Guard only the lines that need the device.

3. **Table entry** in `commandMap[]`: `{"verb item", handleThing, "Help text"}`,
   grouped with its verb. Help text plus the name column must fit a 127-character
   log line.

4. **Serial-only?** If the command opens a prompt (a secret or a confirmation on the
   next line) or prints only to the port, add its handler to `isSerialOnly()`. That
   refuses it from the dashboard and drops it from `GET /api/commands`.

5. **Native tests** in the group's file under `test/test_native/`
   (`test_commands_show.cpp`, `_fault`, `_cooling`, `_telemetry`, `_wifi`,
   `_passwords`, `_run`, `_dispatch`, `_console`):
   - Start each test with `resetAll()` from `commands_test_helpers.h`, call
     `serial_commands::processLine("...", output)` on a stub `Print`, then assert on
     the output text and on the state it changed.
   - Cover the happy path, no argument, a bad argument, an out-of-range value, and
     any state in which the command is refused.
   - Add a `RUN_TEST` line in that file's `run_commands_<group>_tests()`.
   - A new group gets a new `test_commands_<group>.cpp` whose run function is
     declared and called in `test_state_machine.cpp` (the shared `main()`).
   - If a stub records too little to assert on, extend the stub, not the firmware.

6. **Docs:** add a row to the command table in `README.md` (the `commands` section).
   Update `docs/display.md` if the CTRL page uses the command.

7. **Dashboard (optional).** Autocomplete needs nothing: the list comes from the
   board. For a title-bar button, add a `CommandAction` to the list the panel's view
   passes to `CommandButtons` (`dashboard/src/views/OverviewView.tsx`,
   `SystemView.tsx`), with `confirm` set for anything that starts, stops or restarts hardware.

8. **Verify:**
   ```bash
   pio test -e native
   SKIP_DASHBOARD_BUILD=1 SKIP_PROTO_BUILD=1 pio run
   ```
   Neither needs a board attached. Say what was not tried on real hardware.

## Removing or renaming

Remove the handler, the table entry, its tests and its README row together, and
grep `dashboard/src` and `src/display` for the old name: buttons and the CTRL page
send command text verbatim.
