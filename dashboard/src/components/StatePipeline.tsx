/**
 * @file StatePipeline.tsx
 * @brief The cooldown path as a stepper, with progress and time remaining.
 */

import Box from '@mui/material/Box';
import Chip from '@mui/material/Chip';
import LinearProgress from '@mui/material/LinearProgress';
import Step from '@mui/material/Step';
import StepLabel from '@mui/material/StepLabel';
import Stepper from '@mui/material/Stepper';
import Typography from '@mui/material/Typography';
import { FAULT_STATE_ID, STATE_PATH } from '../config/dashboard';
import type { TelemetryData } from '../types/telemetry';
import { stateLabel } from '../utils/events';
import * as sx from '../theme/styles';

/**
 * Minutes until the target temperature at the current rate, or null when the
 * rate is missing, zero or warming.
 *
 * @param coolingRate  °C per minute, positive = cooling (cold_head.cpp).
 */
function minutesToTarget(tempC?: number, targetC?: number, coolingRate?: number): number | null {
  if (tempC === undefined || targetC === undefined || coolingRate === undefined) return null;
  if (coolingRate <= 0 || tempC <= targetC) return null;
  return (tempC - targetC) / coolingRate;
}

function formatMinutes(minutes: number | null): string {
  if (minutes === null) return '-';
  if (minutes < 1) return '< 1 min';
  const whole = Math.round(minutes);
  return whole < 60 ? `${whole} min` : `${Math.floor(whole / 60)} h ${whole % 60} min`;
}

function Figure({ label, value }: { label: string; value: string }) {
  return (
    <Box sx={sx.pipelineFigure}>
      <Typography variant="caption" sx={sx.sectionLabel}>{label}</Typography>
      <Typography sx={sx.pipelineFigureValue}>{value}</Typography>
    </Box>
  );
}

/** Where the run is on the cooldown path. */
export function StatePipeline({ data }: { data: TelemetryData }) {
  const id = data.state?.id;
  const step = id === undefined ? -1 : STATE_PATH.indexOf(id);
  const offPath = id !== undefined && step < 0;
  const fault = id === FAULT_STATE_ID;
  const name = id === undefined ? 'N/A' : data.state?.name || stateLabel(id);
  const percent = data.cold_head?.cooldown_pct;
  const coldHead = data.cold_head;

  return (
    <Box>
      <Box sx={sx.pipelineSummary}>
        <Box sx={sx.pipelineFigure}>
          <Typography variant="caption" sx={sx.sectionLabel}>State</Typography>
          <Chip label={name} color={fault ? 'error' : offPath ? 'default' : 'primary'} />
        </Box>
        <Figure label="In state" value={data.status?.time_in_state || '-'} />
        <Figure label="To setpoint" value={percent === undefined ? '-' : `${percent.toFixed(0)} %`} />
        <Figure
          label="Time remaining"
          value={formatMinutes(minutesToTarget(coldHead?.temp_c, coldHead?.target_temp_c, coldHead?.cooling_rate))}
        />
        <Box sx={sx.pipelineStatus}>
          <Typography variant="caption" sx={sx.sectionLabel}>FSM status</Typography>
          <Typography sx={sx.pipelineStatusText(fault)}>{data.state?.status_text || '-'}</Typography>
        </Box>
      </Box>

      {/* Wide screens: the whole path. */}
      <Stepper activeStep={step} alternativeLabel sx={sx.pipelineStepper}>
        {STATE_PATH.map((stateId) => (
          <Step key={stateId}>
            <StepLabel>{stateLabel(stateId)}</StepLabel>
          </Step>
        ))}
      </Stepper>

      {/* Narrow screens: position only. */}
      <Box sx={sx.pipelineCompact}>
        <Typography variant="caption">
          {step < 0 ? 'Not on the cooldown path' : `Step ${step + 1} of ${STATE_PATH.length}`}
        </Typography>
        <LinearProgress variant="determinate" value={((step + 1) / STATE_PATH.length) * 100} />
      </Box>
    </Box>
  );
}
