/**
 * Assembles `bdk.resolved.json` (configuration.md section 7) from a validated bdk.toml and the
 * project directory. Every default is written out, because the engine has none of its own.
 */
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { join } from "node:path";
import { deriveScheme } from "./checks.js";
import { directoryDigest, fileDigest, sha256 } from "./digest.js";
import type { BundleFacts } from "./index.js";
import { isInsideProject, nestedLinkProblem } from "./links.js";
import { buildRouteTable } from "./pages.js";
import { normaliseProjectPath } from "./paths.js";
import { isRecord, type Reporter } from "./reporter.js";

/** The `schema` field of the resolved file. */
export const RESOLVED_SCHEMA_VERSION = 1;

export const DEFAULT_BDK_VERSION = "0.0.0";

type Doc = Record<string, unknown>;

function table(value: unknown, key: string): Doc {
  const child = isRecord(value) ? value[key] : undefined;
  return isRecord(child) ? child : {};
}

function pick<T>(value: unknown, fallback: T): T {
  return value === undefined ? fallback : (value as T);
}

/** The property names of a table in the schema, in schema order. */
function schemaKeys(schema: unknown, path: string[]): string[] {
  let node: unknown = schema;
  for (const key of path) node = isRecord(node) ? node[key] : undefined;
  return isRecord(node) ? Object.keys(node) : [];
}

function surfaceModes(
  schema: unknown,
  path: string[],
  configured: Doc,
  fallback: string,
): Record<string, string> {
  const out: Record<string, string> = {};
  for (const key of schemaKeys(schema, path)) out[key] = pick(configured[key], fallback);
  return out;
}

function optional<T extends Record<string, unknown>>(
  extra: Doc,
  key: string,
): T | Record<string, never> {
  return extra[key] === undefined ? {} : ({ [key]: extra[key] } as T);
}

function discoverScripts(
  projectDir: string,
  directory: string,
  reporter: Reporter,
): Record<string, { path: string; digest: string }> {
  // A Map, not an object: a script may be called `__proto__`.
  const scripts = new Map<string, { path: string; digest: string }>();
  const root = join(projectDir, directory);
  if (!existsSync(root) || !statSync(root).isDirectory()) return {};
  const owners = new Map<string, string[]>();
  for (const name of readdirSync(root).sort((a, b) => (a < b ? -1 : a > b ? 1 : 0))) {
    const match = /^(.+?)(?<!\.d)\.(ts|js)$/.exec(name);
    if (!match || !statSync(join(root, name)).isFile()) continue;
    owners.set(match[1] as string, [...(owners.get(match[1] as string) ?? []), name]);
  }
  for (const [script, names] of owners) {
    const [first = ""] = names;
    if (names.length > 1) {
      reporter.errorAt(
        "automation.collision",
        `${names.map((n) => `"${directory}/${n}"`).join(" and ")} are both the script "${script}".`,
        `${directory}/${first}`,
        "Keep one file per script name.",
      );
    } else if (!isInsideProject(projectDir, join(root, first))) {
      reporter.errorAt(
        "config.path_escape",
        `"${directory}/${first}" resolves to a place outside the project.`,
        `${directory}/${first}`,
        "Remove the link, or copy the script into the project.",
      );
    } else {
      scripts.set(script, {
        path: `${directory}/${first}`,
        digest: fileDigest(join(root, first)),
      });
    }
  }
  // fromEntries defines own properties, so `__proto__` stays a key instead of a prototype.
  return Object.fromEntries(scripts);
}

interface BundledExtension {
  path: string;
  required: boolean;
  digest: string;
}

/** Whether the text is a manifest Chromium could load: an object with a name, a version and a numeric manifest_version. */
function manifestProblem(text: string): string | undefined {
  let manifest: unknown;
  try {
    manifest = JSON.parse(text);
  } catch {
    return "its manifest.json is not JSON";
  }
  if (!isRecord(manifest)) return "its manifest.json is not an object";
  for (const key of ["name", "version"]) {
    if (typeof manifest[key] !== "string" || manifest[key] === "")
      return `its manifest.json has no "${key}"`;
  }
  if (typeof manifest.manifest_version !== "number")
    return 'its manifest.json has no numeric "manifest_version"';
  return undefined;
}

/**
 * [extensions.bundled] (extensions.md section 9): each entry is an unpacked extension in the
 * project, which the build copies into Contents/Resources at the same path. The resolved file
 * keeps the long form with the directory's digest.
 */
function bundledExtensions(
  projectDir: string,
  bundled: Doc,
  reporter: Reporter,
): Record<string, BundledExtension> {
  const out = new Map<string, BundledExtension>();
  for (const [name, entry] of Object.entries(bundled)) {
    const long = isRecord(entry) ? entry : { path: entry };
    const path = normaliseProjectPath(String(long.path));
    const keyPath = ["extensions", "bundled", name, ...(isRecord(entry) ? ["path"] : [])];
    const directory = join(projectDir, path);
    const manifestFile = join(directory, "manifest.json");
    const problem = !existsSync(directory)
      ? "it does not exist"
      : !statSync(directory).isDirectory()
        ? "it is not a directory"
        : !existsSync(manifestFile)
          ? "it has no manifest.json"
          : manifestProblem(readFileSync(manifestFile, "utf8"));
    if (problem === undefined && !isInsideProject(projectDir, directory)) {
      reporter.error(
        "config.path_escape",
        `"extensions.bundled.${name}" resolves to a place outside the project.`,
        keyPath,
        "Remove the link, or copy the extension into the project.",
      );
      continue;
    }
    if (problem !== undefined) {
      reporter.error(
        "extensions.bundled_invalid",
        `The bundled extension "${name}" at "${path}" has no valid manifest: ${problem}.`,
        keyPath,
        "Point it at an unpacked extension directory with a manifest.json.",
      );
      continue;
    }
    // Hashing follows links, so one that loops or leaves the extension is reported, not followed.
    const link = nestedLinkProblem(directory, directory);
    if (link !== undefined) {
      if (link.kind === "outside") {
        reporter.error(
          "config.path_escape",
          `"${path}/${link.path}" in the bundled extension "${name}" is a link that leaves the extension's directory.`,
          keyPath,
          "Remove the link, or copy the extension into the project.",
        );
      } else {
        reporter.error(
          "extensions.bad_link",
          link.kind === "broken"
            ? `"${path}/${link.path}" in the bundled extension "${name}" is a link to nothing.`
            : `"${path}/${link.path}" in the bundled extension "${name}" links back to a directory it is inside.`,
          keyPath,
          "Remove the link, or replace it with the files it should contain.",
        );
      }
      continue;
    }
    out.set(name, {
      path,
      required: long.required === true,
      digest: directoryDigest(directory),
    });
  }
  return sortedObject(Object.fromEntries(out));
}

const PNG_SIGNATURE = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

/**
 * [browser] logo (configuration.md 3.1.1): the project path of an SVG or PNG file, or "app-icon"
 * for the application icon. The document check has seen the name; this checks the file.
 */
function resolvedLogo(projectDir: string, logo: unknown, reporter: Reporter): string {
  if (typeof logo !== "string") return "app-icon";
  const path = normaliseProjectPath(logo);
  const file = join(projectDir, path);
  const key = ["browser", "logo"];
  const fix =
    "Point it at an .svg or .png file inside the project, or remove the key to show the application icon.";
  if (!existsSync(file) || !statSync(file).isFile()) {
    reporter.error(
      "browser.logo_invalid",
      `"browser.logo" points at "${path}", which ${existsSync(file) ? "is not a file" : "does not exist"}.`,
      key,
      fix,
    );
  } else if (!isInsideProject(projectDir, file)) {
    reporter.error(
      "config.path_escape",
      `"browser.logo" resolves to a place outside the project: "${path}".`,
      key,
      "Remove the link, or copy the logo into the project.",
    );
  } else {
    const png = /\.png$/i.test(path);
    const bytes = readFileSync(file);
    const image = png
      ? bytes.subarray(0, PNG_SIGNATURE.length).equals(PNG_SIGNATURE)
      : /<svg[\s>]/.test(bytes.toString("utf8"));
    if (!image) {
      reporter.error(
        "browser.logo_invalid",
        `"browser.logo" points at "${path}", which is not ${png ? "a PNG" : "an SVG"} image.`,
        key,
        fix,
      );
    }
  }
  return path;
}

function sortedObject<T>(value: Record<string, T>): Record<string, T> {
  return Object.fromEntries(Object.entries(value).sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0)));
}

/** Checks `Info.plist` and entitlements facts the build step passes in. */
export function checkBundleFacts(
  facts: BundleFacts | undefined,
  scheme: string,
  schemeKey: string[],
  phones: boolean,
  reporter: Reporter,
): void {
  if (!facts) return;
  const { infoPlist, entitlements } = facts;
  if (infoPlist) {
    const types = Array.isArray(infoPlist.CFBundleURLTypes) ? infoPlist.CFBundleURLTypes : [];
    const declared = types.some(
      (entry) =>
        isRecord(entry) &&
        Array.isArray(entry.CFBundleURLSchemes) &&
        entry.CFBundleURLSchemes.includes(scheme),
    );
    if (declared) {
      reporter.error(
        "browser.scheme_conflict",
        `The internal scheme "${scheme}" is also declared in Info.plist (CFBundleURLTypes).`,
        schemeKey,
        "Choose another internal scheme, or remove the URL type from Info.plist.",
      );
    }
    const principal = infoPlist.NSPrincipalClass;
    if (typeof principal !== "string" || principal === "") {
      reporter.errorAt(
        "plist.principal_class",
        "Info.plist has no NSPrincipalClass. It must be BDKApplication or a subclass.",
        "Info.plist",
        "Set NSPrincipalClass to BDKApplication.",
      );
    } else if (principal !== "BDKApplication") {
      reporter.diagnostics.push({
        code: "plist.principal_class",
        severity: "warning",
        message: `Info.plist sets NSPrincipalClass to "${principal}". It must be BDKApplication or a subclass, which cannot be checked from the plist.`,
        file: "Info.plist",
      });
    }
  }
  if (infoPlist && phones) checkPasskeyFacts(infoPlist, entitlements, reporter);
  if (entitlements?.["com.apple.security.app-sandbox"] === true) {
    reporter.errorAt(
      "plist.app_sandbox",
      "The App Sandbox entitlement (com.apple.security.app-sandbox) is set on the application.",
      "entitlements",
      "Remove it. The browser process is not expected to run under the App Sandbox.",
    );
  }
}

/**
 * Passkeys on a phone (hybrid, ui-requests.md 5.18), checked only with [services.webauthn]
 * phones = true: Chromium offers them only to an application that may use Bluetooth. A note, not a
 * warning: security keys work either way.
 */
function checkPasskeyFacts(
  infoPlist: Record<string, unknown>,
  entitlements: Record<string, unknown> | undefined,
  reporter: Reporter,
): void {
  const usage = infoPlist.NSBluetoothAlwaysUsageDescription;
  if (typeof usage !== "string" || usage === "") {
    reporter.diagnostics.push({
      code: "plist.passkeys_phone",
      severity: "note",
      message:
        "[services.webauthn] phones is true, but Info.plist has no NSBluetoothAlwaysUsageDescription, so passkeys on a phone are not offered. Security keys still work.",
      file: "Info.plist",
      fix: "To offer them, add NSBluetoothAlwaysUsageDescription and, for a hardened-runtime build, the com.apple.security.device.bluetooth entitlement. Otherwise set phones = false.",
    });
  } else if (entitlements && entitlements["com.apple.security.device.bluetooth"] !== true) {
    reporter.diagnostics.push({
      code: "plist.passkeys_phone",
      severity: "note",
      message:
        "The entitlements have no com.apple.security.device.bluetooth, so a hardened-runtime build cannot use Bluetooth for Web Bluetooth or passkeys on a phone.",
      file: "entitlements",
      fix: "Add com.apple.security.device.bluetooth to the entitlements.",
    });
  }
}

/**
 * What `bdk build` and `bdk doctor` say about web apps and push (web-apps.md section 7): a warning
 * whenever push goes through Google, and a note when web apps are on with no push provider.
 */
export function checkWebAppsAndPush(
  webAppsEnabled: boolean,
  pushProvider: string,
  reporter: Reporter,
): void {
  if (pushProvider === "google") {
    reporter.warning(
      "services.push_google",
      "[services.push] provider = \"google\" sends every push subscription through Google's messaging service (FCM): Chromium's push client registers the device with Google as Chrome does, so Google sees every subscription and Google's terms apply. It needs no Google project or key. Messages arrive only while the browser runs.",
      ["services", "push", "provider"],
      'See docs/planning/sdk/web-apps.md section 7. To send nothing to Google, use provider = "none".',
    );
  }
  if (webAppsEnabled && pushProvider === "none") {
    reporter.note(
      "web_apps.push_unconfigured",
      'Installable web apps are on and [services.push] provider is "none": installed apps work, and receive no push messages.',
      ["web_apps", "enabled"],
      'To deliver push messages, set [services.push] provider = "google" (see docs/planning/sdk/web-apps.md section 7).',
    );
  }
}

/**
 * [search] as the runtime reads it (configuration.md 3.9 and 9), only when the table exists: with
 * none, no engine is added. Engines are sorted by identifier; a missing keyword is the identifier.
 */
function resolvedSearch(search: Record<string, unknown>): Record<string, unknown> {
  if (Object.keys(search).length === 0) return {};
  const engines: Record<string, unknown> = {};
  const given = isRecord(search.engines) ? search.engines : {};
  for (const id of Object.keys(given).sort()) {
    const e = isRecord(given[id]) ? given[id] : {};
    engines[id] = {
      name: e.name,
      keyword: pick(e.keyword, id),
      search_url: e.search_url,
      ...optional(e, "suggest_url"),
      ...optional(e, "favicon_url"),
    };
  }
  return {
    search: { default: search.default, suggestions: pick(search.suggestions, false), engines },
  };
}

export interface AssembleInput {
  doc: Doc;
  projectDir: string;
  schema: unknown;
  bundleFacts: BundleFacts | undefined;
  bdkVersion: string;
  reporter: Reporter;
  schemeKey: string[];
}

/** Returns the resolved object without `config_digest` filled in, or `undefined` after errors. */
export function assemble(input: AssembleInput): Record<string, unknown> | undefined {
  const { doc, projectDir, schema, bundleFacts, reporter } = input;
  const browser = table(doc, "browser");
  const storage = table(doc, "storage");
  const pages = table(doc, "pages");
  const ui = table(doc, "ui");
  const extensions = table(doc, "extensions");
  const install = table(extensions, "install");
  const services = table(doc, "services");
  const automation = table(doc, "automation");
  const devtools = table(doc, "devtools");

  const name = String(browser.name);
  const scheme = pick(browser.internal_scheme as string | undefined, deriveScheme(name));
  const phones = table(services, "webauthn").phones === true;
  checkBundleFacts(bundleFacts, scheme, input.schemeKey, phones, reporter);
  const bundled = bundledExtensions(projectDir, table(extensions, "bundled"), reporter);
  const logo = resolvedLogo(projectDir, browser.logo, reporter);

  const routeTable = buildRouteTable(
    { projectDir, pages, extensionsEnabled: pick(extensions.enabled, true) },
    reporter,
  );

  const automationEnabled = pick(automation.enabled, false);
  const automationDirectory = normaliseProjectPath(
    String(pick(automation.directory, "Automation")),
  );
  const scripts = automationEnabled
    ? discoverScripts(projectDir, automationDirectory, reporter)
    : {};

  if (reporter.hasErrors) return undefined;

  const surfaceDefault = pick(ui.default_browser_surfaces, true) ? "default" : "custom";
  const userAgent = table(browser, "user_agent");
  const brandVersion = pick(
    userAgent.brand_version,
    bundleFacts?.infoPlist?.CFBundleShortVersionString,
  );
  const translation = table(services, "translation");
  const reputation = table(services, "reputation");
  const geolocation = table(services, "geolocation");
  const frontend = pick(devtools.frontend, "default");
  const webAppsEnabled = pick(table(doc, "web_apps").enabled, false);
  const pushProvider = pick(table(services, "push").provider, "none");
  checkWebAppsAndPush(webAppsEnabled, pushProvider, reporter);

  return {
    schema: RESOLVED_SCHEMA_VERSION,
    bdk_version: input.bdkVersion,
    browser: {
      name,
      internal_scheme: scheme,
      logo,
      user_agent: {
        ...optional(userAgent, "brand"),
        ...(typeof brandVersion === "string" ? { brand_version: brandVersion } : {}),
      },
    },
    storage: {
      directory: pick(storage.directory, name),
      keychain_item: pick(storage.keychain_item, `${name} Safe Storage`),
    },
    runtime: {
      mode: pick(table(doc, "runtime").mode, "prebuilt"),
      downgrade: pick(table(doc, "runtime").downgrade, "refuse"),
      snapshot_on_upgrade: pick(table(doc, "runtime").snapshot_on_upgrade, true),
    },
    routes: routeTable.routes,
    aliases: routeTable.aliases,
    surfaces: surfaceModes(
      schema,
      ["$defs", "ui", "properties", "surfaces", "properties"],
      table(ui, "surfaces"),
      surfaceDefault,
    ),
    ui: { picture_in_picture_size: pick(ui.picture_in_picture_size, 0.2) },
    extensions: {
      enabled: pick(extensions.enabled, true),
      install_policy: pick(extensions.install_policy, "reject_known_incompatible"),
      allow_in_private: pick(extensions.allow_in_private, "user"),
      developer_mode: pick(extensions.developer_mode, "user"),
      install: {
        unpacked: pick(install.unpacked, true),
        crx: pick(install.crx, true),
        update_urls: pick(install.update_urls, "any"),
        stores: pick(install.stores, []),
        blocklist: pick(install.blocklist, []),
      },
      ui: surfaceModes(
        schema,
        ["$defs", "extensions", "properties", "ui", "properties"],
        table(extensions, "ui"),
        surfaceDefault,
      ),
      bundled,
    },
    web_apps: { enabled: webAppsEnabled },
    services: {
      translation: {
        provider: pick(translation.provider, "default"),
        ...optional(translation, "endpoint"),
        models: pick(translation.models, "on-demand"),
        bundled_languages: pick(translation.bundled_languages, []),
      },
      reputation: {
        provider: pick(reputation.provider, "default"),
        ...optional(reputation, "endpoint"),
        update_interval: pick(reputation.update_interval, "1h"),
      },
      geolocation: {
        provider: pick(geolocation.provider, "system"),
        ...optional(geolocation, "endpoint"),
      },
      webauthn: { phones },
      credentials: { provider: "chromium" },
      leak_check: { provider: "none" },
      push: { provider: pushProvider },
    },
    ...resolvedSearch(table(doc, "search")),
    settings_defaults: {},
    automation: {
      enabled: automationEnabled,
      scripts: sortedObject(scripts),
      cpu_budget_ms: pick(automation.cpu_budget_ms, 60000),
      external: { enabled: pick(table(automation, "external").enabled, false) },
    },
    devtools: {
      frontend:
        frontend === "default" || frontend === "disabled"
          ? frontend
          : normaliseProjectPath(String(frontend)),
      ...(devtools.overlay === undefined
        ? {}
        : { overlay: normaliseProjectPath(String(devtools.overlay)) }),
      protocol: pick(devtools.protocol, true),
    },
    diagnostics: { crash_reports: "local", log_level: "warning" },
    chromium_features: { enable: [], disable: [] },
  };
}

/** Digest of the configuration: the resolved object serialised without `config_digest`. */
export function configDigest(resolvedWithoutDigest: Record<string, unknown>): string {
  return sha256(serialiseResolved(resolvedWithoutDigest));
}

/** The exact bytes of `bdk.resolved.json`: two-space JSON, keys in the documented order, final newline. */
export function serialiseResolved(resolved: Record<string, unknown>): string {
  return `${JSON.stringify(resolved, null, 2)}\n`;
}
