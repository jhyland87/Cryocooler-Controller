/**
 * @file linePath.ts
 * @brief SVG path data for one unbroken run of points, straight or smooth.
 */

/** A point in SVG units. */
export interface PathPoint {
  x: number;
  y: number;
}

function coord(value: number): string {
  return value.toFixed(2);
}

/**
 * Tangent at each point for a monotone cubic (Fritsch-Carlson), so the curve
 * passes through every point and never overshoots between two of them.
 */
function monotoneTangents(points: PathPoint[]): number[] {
  const last = points.length - 1;
  const slopes = points.slice(0, last).map(
    (point, i) => (points[i + 1].y - point.y) / (points[i + 1].x - point.x),
  );
  return points.map((point, i) => {
    if (i === 0) return slopes[0];
    if (i === last) return slopes[last - 1];
    const before = slopes[i - 1];
    const after = slopes[i];
    if (before * after <= 0) return 0;  // local peak or flat: level tangent
    const widthBefore = point.x - points[i - 1].x;
    const widthAfter = points[i + 1].x - point.x;
    const total = widthBefore + widthAfter;
    return (3 * total) / ((total + widthAfter) / before + (total + widthBefore) / after);
  });
}

/**
 * Path data through @p run, which must have rising x. Call once per unbroken
 * run so gaps in the data stay gaps.
 *
 * @param run     Points in x order.
 * @param smooth  True for a monotone cubic through the points, false for straight segments.
 */
export function linePath(run: PathPoint[], smooth: boolean): string {
  // Equal x would divide by zero in the slopes; keep the first of each.
  const points = run.filter((point, i) => i === 0 || point.x > run[i - 1].x);
  if (points.length === 0) return '';

  let path = `M${coord(points[0].x)} ${coord(points[0].y)}`;
  if (!smooth || points.length < 3) {
    for (const point of points.slice(1)) path += `L${coord(point.x)} ${coord(point.y)}`;
    return path;
  }

  const tangents = monotoneTangents(points);
  for (let i = 0; i < points.length - 1; i++) {
    const from = points[i];
    const to = points[i + 1];
    const third = (to.x - from.x) / 3;
    path += `C${coord(from.x + third)} ${coord(from.y + tangents[i] * third)}`
          + ` ${coord(to.x - third)} ${coord(to.y - tangents[i + 1] * third)}`
          + ` ${coord(to.x)} ${coord(to.y)}`;
  }
  return path;
}
