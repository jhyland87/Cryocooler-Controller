/**
 * @file mock_commands.h
 * @brief Serial command handler for sensor mock mode.
 *
 * Provides a single entry point — handleMock() — that is registered in the
 * command table in commands.cpp as 'set mock'.  All subcommand
 * parsing lives in mock_commands.cpp so that the mock-related code stays
 * out of the main command dispatcher.
 *
 * Only compiled for the embedded target; the native test build does not
 * include sensor_mock or mock_commands.
 */

#ifndef MOCK_COMMANDS_H
#define MOCK_COMMANDS_H

#ifdef ARDUINO

// Forward declaration — resolved by <Arduino.h> on target.
class Print;

namespace mock_commands {

/**
 * Dispatch a mock subcommand.
 *
 * @param args  Everything after 'set mock' (leading whitespace stripped).
 * @param out   Response sink (Serial, test stub, etc.).
 *
 * Subcommands, typed as 'set mock <subcommand>' unless noted:
 *   (empty) / status                   ('show mock') Print current override values and active state
 *   enable                             ('enable mock') Activate mock mode
 *   disable                            ('disable mock') Deactivate mock mode, return to real hardware
 *   temp   \<C\>                         Cold-stage temperature (Celsius)
 *   rate   \<C/min\>                     Cooling rate (negative = getting colder)
 *   rms    \<V\>                         Back-EMF RMS voltage
 *   current \<A\>                        INA239 current
 *   voltage \<V\>                        INA239 bus voltage
 *   stall  <0|1>                       Temperature-stall flag
 *   relay                              Print compressor and amplifier relay states
 *   relay <amplifier|compressor> on    Energise the named relay (SM may override next tick)
 *   relay <amplifier|compressor> off   De-energise the named relay
 */
void handleMock(const char* args, Print& out);

} // namespace mock_commands

#endif // ARDUINO
#endif // MOCK_COMMANDS_H
