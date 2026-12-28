import Box from '@mui/material/Box';
import Chip from '@mui/material/Chip';
import { SparkCard } from './SparkCard';
import { MultiSparkCard } from './MultiSparkCard';
import { VibrationWave } from './VibrationWave';
import type { AccelSparklinesProps } from '../types/components';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';
import { ACCEL_SCALE, FREQUENCY_SCALE } from '../utils/axisScale';

export function AccelSparklines({ accelX, accelY, accelZ, accelMag, freqHz, motion }: AccelSparklinesProps) {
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
        <Box sx={sx.gridCell}>
          <MultiSparkCard
            label="Accel X / Y / Z"
            series={[
              { label: 'X', data: accelX, color: colors.chart.red },
              { label: 'Y', data: accelY, color: colors.chart.blue },
              { label: 'Z', data: accelZ, color: colors.chart.green },
            ]}
            scale={ACCEL_SCALE}
            unit="m/s²"
            dp={3}
          />
        </Box>
        <Box sx={sx.gridCell}><SparkCard label="Magnitude" data={accelMag} color={colors.chart.orange} unit="m/s²" dp={3} scale={ACCEL_SCALE} /></Box>
        <Box sx={sx.gridCell}><SparkCard label="Vibration" data={freqHz} color={colors.chart.violet} unit="Hz" dp={1} scale={FREQUENCY_SCALE} /></Box>
        <Box sx={sx.gridCell}><VibrationWave accelMag={accelMag} freqHz={freqHz} /></Box>
      </Box>
    </Box>
  );
}
