---
paths:
  - "src/commands.cpp"
  - "src/serial_commands.cpp"
  - "src/mock_commands.cpp"
  - "include/*commands.h"
  - "test/test_native/test_commands_*.cpp"
---

# Console commands

One table, `commandMap[]` in `src/commands.cpp`, serves the USB serial console,
ESP-NOW, the dashboard console and the display's CTRL page. To add a command, use
the `add-command` skill.

- **Names start with a verb** from `verbs[]` (`show`, `set`, `enable`, `disable`,
  `clear`, `run`, ...). `help` is the only exception. Add a verb only when none fits.
- **Replies start with `[OK]` or `[ERR]`.** A refused or malformed command prints
  `[ERR]` and changes nothing.
- **Validate every argument in full:** range, and no trailing text. Never cast a
  parsed number to a narrower type before checking it.
- **Help text fits a log line** (127 characters with the name column). The native
  tests check this.
- **Handlers never block** (`firmware-cpp.md`). Work that takes time is started here
  and finished in a module's `service()`.
- **Secrets:** a command never prints a password, passphrase or network name
  (`general.md`). A command that asks for a secret or a confirmation on the next line
  is serial-only: add its handler to `isSerialOnly()`, which also keeps it out of
  `GET /api/commands`.
- **Safety:** a command must not set a value past a limit in `include/config/` or
  skip an interlock (`safety-limits.md`). Anyone who can open the dashboard can run
  every command that is not serial-only.
- **Keep handlers out of `#ifdef ARDUINO` where a stub can stand in**, so the native
  tests can run them.
- **Every command has native tests** in the `test/test_native/test_commands_*.cpp`
  file for its group, and a row in the README command table.
