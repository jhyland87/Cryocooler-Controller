import Box from '@mui/material/Box';
import { SparkCard } from './SparkCard';
import type { SystemSparklinesProps } from '../types/components';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';

export function SystemSparklines({ cpuUsage, heapUsage, psramUsage }: SystemSparklinesProps) {
  return (
    <Box>
      <Box sx={sx.sparkWrapRow}>
        <SparkCard label="CPU"   data={cpuUsage}   color={colors.chart.violet} unit="%" gauge={{ warnAbove: 80  }} />
        <SparkCard label="Heap"  data={heapUsage}  color={colors.chart.aqua} unit="%" gauge={{ warnAbove: 85  }} />
        <SparkCard label="PSRAM" data={psramUsage} color={colors.chart.green} unit="%" gauge={{ warnAbove: 90  }} />
      </Box>
    </Box>
  );
}
