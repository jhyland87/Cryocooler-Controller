/**
 * @file commands.h
 * @brief Generic command handler — dispatches text commands from any source.
 *
 * Commands can arrive from:
 *   - Serial (USB CDC): via service(), which feeds bytes to the line editor without blocking.
 *   - ESP-NOW: queued by the receive callback and run from espnow::service().
 *   - Dashboard console: queued by the WebSocket handler and run from
 *     dashboard::service() through processWebLine(), which refuses the
 *     serial-only commands.
 *
 * Available commands (verb first: <verb> <item> [value]):
 *   start                       - Begin the cooldown process (from Off or Idle)
 *   start compressor \<dur\>      - Start a timed compressor run (e.g. 1h30m, 45s)
 *   stop                        - Abort the process and return to Idle
 *   stop compressor             - Stop the compressor immediately
 *   off                         - Power off the system entirely
 *   reboot                      - Reboot the MCU
 *   shutdown                    - Shut the system down
 *   help                        - List available commands
 *
 *   show status                 - Print current state and running flag
 *   show summary                - Print a full snapshot of all system values
 *   show board                  - Print compile-time board/platform info
 *   show fsm                    - Print current FSM state with time-in-state and status text
 *   show fsm history            - Print recent FSM state transitions (newest first, up to FSM_HISTORY_LIMIT)
 *   show fault history          - Print fault log with reason and clear method (newest first, up to FAULT_HISTORY_LIMIT)
 *   show wifi                   - Print WiFi state, saved settings, signal and last disconnect reason
 *   show wifi networks          - List visible networks (serial port only)
 *   show passwords              - Show whether the dashboard and OTA passwords are set
 *   show vout                   - Print the DAC output voltage
 *   show bemf                   - Show the back-EMF estimate and the limit in force
 *   show relay                  - Show the state of both relays
 *   show compressor             - Show compressor state and run time
 *   show ota                    - Print OTA partition info, firmware version, and upload URL
 *   show mock                   - Print current mock sensor values and active state
 *
 *   set fault \<reason\>          - Push a fault record
 *   set cooling fan \<0-255|%\>   - Set cooling fan duty or speed
 *   set cooling pump \<0-255|%\>  - Set cooling pump duty or speed
 *   set wifi network \<ssid\>     - Save a network; the passphrase is asked for on the next line
 *   set wifi onboot [on|off]    - Save whether WiFi starts at boot (also true/false/1/0)
 *   set wifi txpower \<dBm\>      - Set max WiFi TX power until reboot
 *   set dashboard password      - Set or remove the dashboard password (asked for on the next line)
 *   set ota password            - Set the OTA update password (asked for on the next line)
 *   set vout \<V|%|auto\>         - Set DAC output voltage, or resume FSM control
 *   set bemf limit \<V\>          - Temporary back-EMF overstroke limit (can only tighten)
 *   set relay amplifier \<on|off\>  - Energise or de-energise the amplifier relay
 *   set relay compressor \<on|off\> - Energise or de-energise the compressor relay
 *   set log level \<0-5|name\>    - Set runtime log level (0=off, 1=error ... 5=verbose)
 *   set dac raw \<0-16383\>       - Raw SPI write to the DAC
 *   set mock \<sub\> ...          - Sensor mock value: temp|rate|rms|current|voltage|stall|coldhead|ramp|relay
 *
 *   enable telemetry            - Enable telemetry
 *   enable telemetry serial     - Enable the Serial frame dump
 *   enable telemetry delta      - Emit only changed values
 *   enable cooling              - Enable cooling system
 *   enable wifi                 - Turn WiFi on until reboot
 *   enable dashboard            - Enable dashboard WebSocket broadcasts
 *   enable mock                 - Activate sensor mock mode (bypass real hardware)
 *
 *   disable telemetry           - Disable telemetry
 *   disable telemetry serial    - Disable the Serial frame dump (default)
 *   disable telemetry delta     - Emit a full frame each tick (default)
 *   disable cooling             - Disable cooling system
 *   disable wifi                - Turn WiFi off until reboot
 *   disable dashboard           - Disable dashboard WebSocket broadcasts
 *   disable mock                - Deactivate sensor mock mode (return to hardware)
 *
 *   clear fault                 - Clear an active fault and return to Idle
 *   clear wifi network          - Erase the saved network and disconnect
 *   clear dashboard logins      - End every dashboard login, including remembered ones
 *
 *   run reinit [name...]        - Re-initialise all or named modules
 *   run wifi retry              - Start a new WiFi connection attempt now
 *   run ota update              - Flash new firmware via browser upload (prompts for confirmation)
 *
 * Usage:
 *   Call commands::init() once in setup() after Serial.begin().
 *   Call commands::service() every loop() iteration for serial input.
 *   Call commands::processLine() from the loop task only, with any Print sink.
 *   Commands reach the shared SPI bus, so other tasks must hand lines to loop().
 *
 * Testing:
 *   Call commands::processLine() directly with a stub Print to verify
 *   command dispatch and responses without hardware.
 */

#ifndef COMMANDS_H
#define COMMANDS_H

#include <stdint.h>

// Forward declaration — resolved by <Arduino.h> on target, Print.h stub on native.
class Print;

namespace commands {

/** Longest command line, not counting the terminator. */
constexpr uint8_t LINE_MAX_CHARS = 80;

/** Initialise the line editor and prompt state.  Call after Serial.begin(). */
void init();

/**
 * Non-blocking serial service call.  Reads available bytes from Serial and
 * passes each to consoleInput().  Call every loop() iteration.
 */
void service();

/**
 * Choose where the console writes.  init() sets Serial and Log on target.
 *
 * @param terminal  Gets the typed-character echo and the prompt.
 * @param out       Gets command responses.
 */
void setConsoleSinks(Print& terminal, Print& out);

/**
 * Feed one console byte to the line editor (embedded-cli), which runs the
 * command on Enter.  While a hidden or confirmation prompt is open the byte
 * skips the editor, so it is neither echoed nor kept in history.
 *
 * @param incomingChar  Byte received from the console.
 */
void consoleInput(char incomingChar);

/**
 * Parse and dispatch one null-terminated command line.
 * Exposed for unit testing: inject any Print to capture the response.
 *
 * On target this only runs on the task that called init() (setup() and loop()
 * share it); a call from any other task gets an [ERR] reply and does nothing.
 *
 * @param line  Null-terminated string (will not be modified).
 * @param out   Output stream for the response (Serial, stub…).
 */
void processLine(const char* line, Print& out);

/**
 * Run one line typed into the dashboard console.  Same as processLine(), but
 * refuses the commands that ask for a secret or a confirmation on the next
 * line ('set wifi network', 'set dashboard password', 'set ota password',
 * 'run ota update'), 'show wifi networks', and any line sent while the serial
 * console has such a prompt open.  Loop task only.
 *
 * @param line  Null-terminated string (will not be modified).
 * @param out   Output stream for the response.
 */
void processWebLine(const char* line, Print& out);

/**
 * Print the commands processWebLine() accepts as a JSON array of
 * {"name", "help"} objects, for the dashboard console's autocomplete.
 * Reads only the constant command table, so any task may call it.
 */
void printWebCommandsJson(Print& out);

} // namespace commands

#endif // COMMANDS_H
