/**
 * @file VibrationView.tsx
 * @brief Accelerometer sparklines and vibration wave.
 */

import { AccelSparklines } from '../components/AccelSparklines';
import { CollapsiblePanel } from '../components/CollapsiblePanel';
import type { ViewProps } from '../types/components';

/** Accelerometer view. */
export function VibrationView({ data, recent }: ViewProps) {
  return (
    <CollapsiblePanel title="Accelerometer">
      <AccelSparklines
        vibX={recent('imu.vib_x_rms')}
        vibY={recent('imu.vib_y_rms')}
        vibZ={recent('imu.vib_z_rms')}
        accelMag={recent('imu.accel_mag')}
        freqHz={recent('imu.freq_hz')}
        motion={typeof data.imu?.motion === 'number' ? data.imu.motion : undefined}
      />
    </CollapsiblePanel>
  );
}
