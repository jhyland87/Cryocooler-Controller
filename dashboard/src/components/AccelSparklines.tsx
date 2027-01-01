import Box from '@mui/material/Box';
import Chip from '@mui/material/Chip';
import { SparkCard } from './SparkCard';
import { MultiSparkCard } from './MultiSparkCard';
import type { AccelSparklinesProps } from '../types/components';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';
import { ACCEL_SCALE, FREQUENCY_SCALE, VIBRATION_RMS_SCALE } from '../utils/axisScale';

export function AccelSparklines({ vibX, vibY, vibZ, accelMag, freqHz, motion }: AccelSparklinesProps) {
  return (
    <Box>
      {/* Motion chip */}
      <Box sx={sx.motionChipWrapper}>
        <Chip
          label={motion === undefined ? 'MOTION N/A' : motion ? 'MOTION' : 'STILL'}
          size="small"
          sx={sx.motionChip(Boolean(motion))}
        />
      </Box>

      <Box sx={sx.accelGrid}>
        <Box sx={sx.accelTallCell}>
          <MultiSparkCard
            label="Vibration X / Y / Z"
            series={[
              { label: 'X', data: vibX, color: colors.chart.red },
              { label: 'Y', data: vibY, color: colors.chart.blue },
              { label: 'Z', data: vibZ, color: colors.chart.green },
            ]}
            scale={VIBRATION_RMS_SCALE}
            unit="m/s² RMS"
            dp={3}
          />
        </Box>
        <Box sx={sx.gridCell}><SparkCard label="Magnitude" data={accelMag} color={colors.chart.orange} unit="m/s²" dp={3} scale={ACCEL_SCALE} /></Box>
        <Box sx={sx.gridCell}><SparkCard label="Vibration" data={freqHz} color={colors.chart.violet} unit="Hz" dp={1} scale={FREQUENCY_SCALE} /></Box>
      </Box>
    </Box>
  );
}
