/**
 * @file HealthPanel.tsx
 * @brief Indicator, relay and module status; the full form adds controller details.
 */

import type { ComponentType } from 'preact';
import Box from '@mui/material/Box';
import Typography from '@mui/material/Typography';
import type { SvgIconProps } from '@mui/material/SvgIcon';
import { FAULT_STATE_ID } from '../config/dashboard';
import type { TelemetryData } from '../types/telemetry';
import * as sx from '../theme/styles';
import { CheckIcon, ErrorIcon, OffIcon, UnknownIcon, WarnIcon } from './icons';

// ─── Status items ─────────────────────────────────────────────────────────────

type Tone = 'ok' | 'off' | 'warn' | 'error' | 'unknown';

const ICONS: Record<Tone, ComponentType<SvgIconProps>> = {
  ok: CheckIcon, off: OffIcon, warn: WarnIcon, error: ErrorIcon, unknown: UnknownIcon,
};

interface Status {
  label: string;
  text:  string;
  tone:  Tone;
}

/** A 0/1 telemetry flag; unknown when there is no reading. */
function flag(label: string, value: number | undefined, on: string, off: string, onTone: Tone = 'ok'): Status {
  if (value === undefined) return { label, text: 'N/A', tone: 'unknown' };
  return value ? { label, text: on, tone: onTone } : { label, text: off, tone: 'off' };
}

function faultCount(label: string, value: number | undefined): Status {
  if (value === undefined) return { label, text: 'N/A', tone: 'unknown' };
  return { label, text: String(value), tone: value > 0 ? 'warn' : 'ok' };
}

/** A module's init and service status strings (include/module.h). */
function moduleStatus(label: string, init = '', service = ''): Status {
  const text = `${init || 'N/A'} / ${service || 'N/A'}`;
  if (init.includes('error') || init === 'timeout' || service === 'error') return { label, text, tone: 'error' };
  if (init === 'undervoltage') return { label, text, tone: 'warn' };
  if (init === 'success') return { label, text, tone: 'ok' };
  return { label, text, tone: init ? 'off' : 'unknown' };
}

function statusItems(data: TelemetryData): Status[] {
  // The FAULT lamp also flashes during a normal cooldown, so only the Fault state is an error.
  const lampTone: Tone = data.state?.id === FAULT_STATE_ID ? 'error' : 'warn';
  return [
    flag('Ready lamp', data.indicator?.ready, 'Lit', 'Dark'),
    flag('Fault lamp', data.indicator?.fault, 'Lit', 'Dark', lampTone),
    flag('Compressor relay', data.relay?.compressor_state, 'On', 'Off'),
    flag('Amplifier relay', data.relay?.amplifier_state, 'On', 'Off'),
    flag('Compressor', data.compressor?.status, 'Running', 'Stopped'),
    flag('Cooling', data.cooling?.status, 'Enabled', 'Disabled'),
    flag('Pump', data.cooling?.pump_on, 'On', 'Off'),
    flag('IMU motion', data.imu?.motion, 'Motion', 'Still', 'warn'),
    faultCount('Faults, 10 min', data.faults?.count_10m),
    faultCount('Faults, 30 min', data.faults?.count_30m),
    faultCount('Faults, 60 min', data.faults?.count_60m),
  ];
}

// ─── Layout ───────────────────────────────────────────────────────────────────

function StatusGrid({ items }: { items: Status[] }) {
  return (
    <Box sx={sx.healthGrid}>
      {items.map(({ label, text, tone }) => {
        const Icon = ICONS[tone];
        return (
          <Box key={label} sx={sx.healthItem}>
            <Icon fontSize="small" aria-hidden="true" sx={sx.healthIcon(tone)} />
            <Box>
              <Typography variant="caption" sx={sx.healthLabel}>{label}</Typography>
              <Typography sx={sx.healthValue}>{text}</Typography>
            </Box>
          </Box>
        );
      })}
    </Box>
  );
}

function Facts({ title, facts }: { title: string; facts: [string, string | undefined][] }) {
  return (
    <Box>
      <Typography variant="caption" sx={sx.sectionLabel}>{title}</Typography>
      <Box sx={sx.healthFacts}>
        {facts.map(([label, value]) => (
          <Box key={label} sx={sx.healthFact}>
            <Typography variant="caption" sx={sx.healthLabel}>{label}</Typography>
            <Typography sx={sx.healthValue}>{value || 'N/A'}</Typography>
          </Box>
        ))}
      </Box>
    </Box>
  );
}

/** `format(value)`, or undefined when there is no value. */
function optional(value: number | undefined, format: (v: number) => string): string | undefined {
  return value === undefined ? undefined : format(value);
}

function formatUptime(ms: number): string {
  const totalMin = Math.floor(ms / 60_000);
  return `${Math.floor(totalMin / 1440)} d ${Math.floor(totalMin / 60) % 24} h ${totalMin % 60} min`;
}

/** System health; `full` adds modules, cooling score, firmware and controller facts. */
export function HealthPanel({ data, full = false }: { data: TelemetryData; full?: boolean }) {
  if (!full) return <StatusGrid items={statusItems(data)} />;

  const { system, firmware } = data;
  const score = data.score?.cooling;
  const percent = (value: number | undefined) => optional(value, (v) => `${(v * 100).toFixed(0)} %`);
  const modules = Object.entries(data.mod ?? {}).map(([name, m]) => moduleStatus(name, m.init, m.service));

  return (
    <Box sx={sx.healthSections}>
      <StatusGrid items={statusItems(data)} />
      <Box>
        <Typography variant="caption" sx={sx.sectionLabel}>Modules (init / service)</Typography>
        {modules.length > 0
          ? <StatusGrid items={modules} />
          : <Typography sx={sx.healthValue}>N/A</Typography>}
      </Box>
      <Facts
        title="Cooling score"
        facts={[
          ['Worst', percent(score?.worst)],
          ['Fan', percent(score?.fan_speed)],
          ['Coolant temp', percent(score?.coolant_temp)],
          ['Coolant flow', percent(score?.coolant_flow)],
        ]}
      />
      <Facts
        title="Controller"
        facts={[
          ['Firmware', firmware?.version],
          ['Built', firmware?.build_date],
          ['Uptime', optional(system?.uptime_ms, formatUptime)],
          ['CPU', optional(system?.cpu_freq_mhz, (v) => `${v} MHz × ${system?.num_cores ?? 'N/A'}`)],
          ['Heap total', optional(system?.total_heap_bytes, (v) => `${(v / 1024).toFixed(0)} KiB`)],
          ['PSRAM total', optional(system?.total_psram_bytes, (v) => `${(v / 1_048_576).toFixed(1)} MiB`)],
        ]}
      />
    </Box>
  );
}
