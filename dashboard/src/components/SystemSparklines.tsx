import Box from '@mui/material/Box';
import { SparkCard } from './SparkCard';
import type { SystemSparklinesProps } from '../types/components';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';
import { PERCENT_SCALE } from '../utils/axisScale';

export function SystemSparklines({ cpuUsage, heapUsage, psramUsage }: SystemSparklinesProps) {
  return (
    <Box>
      <Box sx={sx.sparkWrapRow}>
        <SparkCard label="CPU"   data={cpuUsage}   color={colors.chart.violet} unit="%" scale={PERCENT_SCALE} gauge={{ warnAbove: 80  }} />
        <SparkCard label="Heap"  data={heapUsage}  color={colors.chart.aqua} unit="%" scale={PERCENT_SCALE} gauge={{ warnAbove: 85  }} />
        <SparkCard label="PSRAM" data={psramUsage} color={colors.chart.green} unit="%" scale={PERCENT_SCALE} gauge={{ warnAbove: 90  }} />
      </Box>
    </Box>
  );
}
