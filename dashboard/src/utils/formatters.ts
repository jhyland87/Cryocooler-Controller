import { AxisValueFormatterContext } from '@mui/x-charts/models/axis';

/**
 * Creates a stateful formatter that shows HH:mm:ss for the first tick
 * and when the hour changes, otherwise shows mm:ss.
 *
 * @param showSeconds  false for long spans: ticks show HH:mm only.
 */
export const createTimeFormatter = (showSeconds = true) => {
  let lastHourShown: number | null = null;

  return (ms: number, context: AxisValueFormatterContext) => {
    const date = new Date(ms);
    const currentHour = date.getHours();

    // Always show full time for tooltips/legends
    if (context.location !== 'tick') {
      return date.toLocaleTimeString([], {
        hour: '2-digit',
        minute: '2-digit',
        second: '2-digit',
        hour12: false
      });
    }

    // Logic for axis ticks
    if (!showSeconds) {
      return date.toLocaleTimeString([], {
        hour: '2-digit',
        minute: '2-digit',
        hour12: false
      });
    }
    if (lastHourShown === null || currentHour !== lastHourShown) {
      lastHourShown = currentHour;
      return date.toLocaleTimeString([], {
        hour: '2-digit',
        minute: '2-digit',
        second: '2-digit',
        hour12: false
      });
    }

    return date.toLocaleTimeString([], {
      minute: '2-digit',
      second: '2-digit',
      hour12: false
    });
  };
};
