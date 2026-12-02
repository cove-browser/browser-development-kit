// Stable-version detection for the Chromium roll bot (repository and tooling plan, section 6.1, step 1).

/**
 * Mac stable releases served to every user (`fraction` 1), newest first. Early stable and staged rollouts serve
 * a fraction below 1, so they are never listed. 100 releases reach back about a year.
 */
export const VERSION_HISTORY_URL =
  "https://versionhistory.googleapis.com/v1/chrome/platforms/mac/channels/stable/versions/all/releases?filter=fraction%3E%3D1&orderBy=starttime%20desc&pageSize=100";
export const CHROMIUM_DASH_URL =
  "https://chromiumdash.appspot.com/fetch_releases?channel=Stable&platform=Mac&num=50";

/** Chromium Dash's schedule for one milestone; its `stable_date` is when the milestone is fully stable. */
export function dashScheduleUrl(milestone: number): string {
  return `https://chromiumdash.appspot.com/fetch_milestone_schedule?mstone=${milestone}`;
}

export type FetchLike = (url: string) => Promise<Response>;

/** One stable release. `time` is the release date in epoch milliseconds when the source gives one. */
export interface Release {
  readonly version: string;
  readonly time: number | null;
}

export interface StableInfo {
  /** The stable version for Mac that every user is served: the roll target. */
  readonly version: string;
  /**
   * Dated releases that were stable in the same sense as `version`, used to work out how long the pin has
   * been behind: from VersionHistory, each fully rolled-out release dated by when it reached every user; from
   * Chromium Dash, the releases no newer than `version`.
   */
  readonly releases: readonly Release[];
  readonly source: "versionhistory" | "chromiumdash";
}

export class VersionError extends Error {
  override readonly name = "VersionError";
}

/** Splits `a.b.c.d` into numbers. Throws on anything that is not dotted decimal. */
export function parseVersion(v: string): number[] {
  if (!/^\d+(\.\d+)*$/.test(v)) throw new VersionError(`"${v}" is not a dotted numeric version.`);
  return v.split(".").map(Number);
}

/** Numeric, component-wise comparison: negative when a < b, 0 when equal, positive when a > b. */
export function compareVersions(a: string, b: string): number {
  const x = parseVersion(a);
  const y = parseVersion(b);
  for (let i = 0; i < Math.max(x.length, y.length); i++) {
    const d = (x[i] ?? 0) - (y[i] ?? 0);
    if (d !== 0) return d;
  }
  return 0;
}

/** The first dotted component: the Chromium milestone. */
export function milestone(v: string): number {
  return parseVersion(v)[0] as number;
}

function highest(versions: readonly string[]): string {
  const valid = versions.filter((v) => /^\d+(\.\d+)*$/.test(v));
  const top = valid.reduce<string | undefined>(
    (best, v) => (best === undefined || compareVersions(v, best) > 0 ? v : best),
    undefined,
  );
  if (top === undefined) throw new VersionError("the response lists no versions");
  return top;
}

async function getJson(f: FetchLike, url: string): Promise<unknown> {
  const res = await f(url);
  if (!res.ok) throw new VersionError(`${url} answered ${res.status}`);
  return res.json();
}

/** Epoch milliseconds of an ISO 8601 time; a time without a zone is read as UTC. Null when unparsable. */
function isoTime(value: unknown): number | null {
  if (typeof value !== "string") return null;
  const zoned = /(Z|[+-]\d\d:?\d\d)$/.test(value) ? value : `${value}Z`;
  const t = Date.parse(zoned);
  return Number.isNaN(t) ? null : t;
}

/**
 * VersionHistory releases: `{ releases: [{ version, fraction, serving: { startTime, endTime? } }] }`. Only
 * releases with `fraction` 1 count. The target is the highest of those serving at `now` (no end time yet);
 * every one of them is returned, dated by its start, for days behind.
 */
export function parseVersionHistory(
  raw: unknown,
  now: Date,
): { version: string; releases: Release[] } {
  const list = (raw as { releases?: unknown } | null)?.releases;
  if (!Array.isArray(list)) throw new VersionError("VersionHistory: no `releases` array");
  const releases: Release[] = [];
  const serving: string[] = [];
  for (const e of list) {
    const o = e as {
      version?: unknown;
      fraction?: unknown;
      serving?: { startTime?: unknown; endTime?: unknown } | null;
    } | null;
    if (typeof o?.version !== "string" || !/^\d+(\.\d+)*$/.test(o.version)) continue;
    if (typeof o.fraction !== "number" || o.fraction < 1) continue;
    const start = isoTime(o.serving?.startTime);
    const end = isoTime(o.serving?.endTime);
    releases.push({ version: o.version, time: start });
    if ((start === null || start <= now.getTime()) && (end === null || end > now.getTime()))
      serving.push(o.version);
  }
  if (serving.length === 0)
    throw new VersionError("VersionHistory: no release is rolled out to every user (fraction 1)");
  return { version: highest(serving), releases };
}

/** Chromium Dash: `[{ version, time (epoch ms), milestone, hashes, ... }]`. */
export function parseDash(raw: unknown): Release[] {
  if (!Array.isArray(raw)) throw new VersionError("Chromium Dash: expected an array");
  return raw.flatMap((e) => {
    const o = e as { version?: unknown; time?: unknown } | null;
    if (typeof o?.version !== "string" || !/^\d+(\.\d+)*$/.test(o.version)) return [];
    return [{ version: o.version, time: typeof o.time === "number" ? o.time : null }];
  });
}

/** Chromium Dash `fetch_milestone_schedule`: `{ mstones: [{ mstone, stable_date }] }`. */
export function parseDashStableDate(raw: unknown): number | null {
  const list = (raw as { mstones?: unknown } | null)?.mstones;
  if (!Array.isArray(list)) throw new VersionError("Chromium Dash schedule: no `mstones` array");
  return isoTime((list[0] as { stable_date?: unknown } | null)?.stable_date);
}

/**
 * The Chromium Dash fallback. Dash lists early-stable builds of the next milestone on the stable channel and
 * gives no rollout fraction, so a milestone counts only once its scheduled `stable_date` has passed; the
 * target is the highest release of the newest such milestone. A schedule that cannot be read leaves its
 * milestone out: rolling late is safe, rolling to early stable is not.
 */
async function dashStable(
  f: FetchLike,
  dash: readonly Release[],
  now: Date,
  log: (line: string) => void,
): Promise<string> {
  const milestones = [...new Set(dash.map((r) => milestone(r.version)))].sort((a, b) => b - a);
  for (const m of milestones) {
    let stableDate: number | null;
    try {
      stableDate = parseDashStableDate(await getJson(f, dashScheduleUrl(m)));
    } catch (e) {
      log(`roll: Chromium Dash: no schedule for M${m} (${(e as Error).message}); leaving it out`);
      continue;
    }
    if (stableDate === null || stableDate > now.getTime()) {
      log(
        `roll: Chromium Dash: M${m} is not fully stable until ${stableDate === null ? "an unknown date" : new Date(stableDate).toISOString().slice(0, 10)}; leaving it out`,
      );
      continue;
    }
    return highest(dash.filter((r) => milestone(r.version) === m).map((r) => r.version));
  }
  throw new VersionError("Chromium Dash lists no milestone whose stable date has passed");
}

/**
 * The stable version for Mac that every user is served. VersionHistory is asked first, for the newest release
 * with a rollout fraction of 1; Chromium Dash is the fallback, gated on each milestone's stable date.
 */
export async function detectStable(
  f: FetchLike,
  now: Date,
  log: (line: string) => void = () => {},
): Promise<StableInfo> {
  let historyError: Error;
  try {
    const vh = parseVersionHistory(await getJson(f, VERSION_HISTORY_URL), now);
    return { ...vh, source: "versionhistory" };
  } catch (e) {
    historyError = e as Error;
    log(`roll: VersionHistory failed (${historyError.message}); falling back to Chromium Dash`);
  }
  let version: string;
  let dash: Release[];
  try {
    dash = parseDash(await getJson(f, CHROMIUM_DASH_URL));
    if (dash.length === 0) throw new VersionError("it listed no releases");
    version = await dashStable(f, dash, now, log);
  } catch (e) {
    throw new VersionError(
      `could not detect the stable version: VersionHistory failed (${historyError.message}) and Chromium Dash failed (${(e as Error).message})`,
    );
  }
  return {
    version,
    releases: dash.filter((r) => compareVersions(r.version, version) <= 0),
    source: "chromiumdash",
  };
}

/**
 * Whole days the pin has been behind stable: now minus the date of the oldest of `releases` (see
 * `StableInfo.releases`) newer than the pin. Null when no dated release newer than the pin is known.
 */
export function daysBehind(pinTag: string, releases: readonly Release[], now: Date): number | null {
  const times = releases
    .filter((r) => r.time !== null && compareVersions(r.version, pinTag) > 0)
    .map((r) => r.time as number);
  if (times.length === 0) return null;
  return Math.max(0, Math.floor((now.getTime() - Math.min(...times)) / 86_400_000));
}
