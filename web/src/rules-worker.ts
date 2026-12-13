import { RULES_BRIDGE_SCHEMA, canonical, sha256, verifyDeploymentBundle, verifyNativeIdentity } from "./rules-identity";
import { fetchContent, installContent, validateContentManifest, verifyInstalledContent } from "./rules-content";
import { deleteStoredArtifact, readStoredArtifacts, storeArtifact, type StoredArtifact } from "./rules-store";

// A persistent native rules session. Browser messages never supply module URLs.
declare const __QSAN_RULES_DEPLOYMENT_ID__: string;
const RULES_DEPLOYMENT_ID = typeof __QSAN_RULES_DEPLOYMENT_ID__ === "string" ? __QSAN_RULES_DEPLOYMENT_ID__ : "";

const INPUT_LIMIT = 4 * 1024 * 1024;
const OUTPUT_LIMIT = 8 * 1024 * 1024;
const MANIFEST_LIMIT = 65536;
const PREALLOCATE_LIMIT = 512 * 1024 * 1024;
const PROGRESS_INTERVAL_MS = 200;
const ARTIFACT_FILES: Record<StoredArtifact, string> = {
  wasm: "qsanguosha_client_wasm.wasm", mjs: "qsanguosha_client_wasm.mjs",
};
const decoder = new TextDecoder("utf-8", { fatal: true });
const encoder = new TextEncoder();

interface WasmFs {
  readFile(path: string): Uint8Array;
  writeFile(path: string, bytes: Uint8Array): void;
  mkdirTree(path: string): void;
  chdir(path: string): void;
  readdir(path: string): string[];
  lstat(path: string): { mode: number; size: number };
  isDir(mode: number): boolean;
  isFile(mode: number): boolean;
}

interface RulesModule {
  FS: WasmFs;
  ENV: Record<string, string>;
  _qsan_client_bridge_schema(): number;
  _qsan_client_code_identity(): number;
  _qsan_client_initialize(): number;
  _qsan_client_stream(): number;
  _qsan_client_shutdown(): number;
}

interface FactoryOptions {
  FS?: WasmFs;
  ENV?: Record<string, string>;
  noInitialRun: boolean;
  noExitRuntime: boolean;
  // Emscripten keeps this for the Worker's life and wraps it with new Uint8Array(),
  // which copies a typed array but only views an ArrayBuffer.
  wasmBinary: ArrayBuffer;
  locateFile(path: string): string;
  print(line: unknown): void;
  printErr(line: unknown): void;
  onAbort(reason: unknown): void;
  preInit: (() => void)[];
  preRun: ((module?: RulesModule) => void)[];
}

// The project also compiles DOM code. Keep this Worker surface narrow instead of
// mixing the conflicting DOM and WebWorker ambient libraries into tsconfig.
interface RulesWorkerScope {
  onmessage: ((event: MessageEvent<unknown>) => void) | null;
  postMessage(message: unknown, transfer?: Transferable[]): void;
  close(): void;
  location: { href: string; origin: string };
  window?: { setTimeout: typeof setTimeout; clearTimeout: typeof clearTimeout };
}
const worker = globalThis as unknown as RulesWorkerScope;
let phase: "new" | "initializing" | "ready" | "failed" | "disposed" = "new";
let generation: number | undefined;
let runtime: RulesModule | undefined;
let aborted = false;
// True while an initialize request is in stages that leave the prepared engine untouched.
let recoverable = false;
let errorStage = "new";
const logs: string[] = [];
let logSize = 0;

function log(line: unknown): void {
  const text = String(line).slice(0, 2048);
  while (logs.length && logSize + text.length > 16384) logSize -= logs.shift()!.length;
  logs.push(text);
  logSize += text.length;
}

function record(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}

function integer(value: unknown, minimum: number): value is number {
  return typeof value === "number" && Number.isSafeInteger(value) && value >= minimum;
}

function reportError(error: unknown, requestGeneration: number, id?: number, reusable = false): void {
  // Emscripten filesystem exceptions can be plain objects instead of Error.
  const fields = record(error) ? ["name", "message", "errno", "code"]
    .filter(key => typeof error[key] === "string" || typeof error[key] === "number")
    .map(key => `${key}=${String(error[key])}`).join(", ") : "";
  const detail = error instanceof Error ? error.message : fields || String(error);
  worker.postMessage({ schema_version: 1, type: "error", generation: requestGeneration,
    ...(id === undefined ? {} : { id }), ...(reusable ? { recoverable: true } : {}),
    error: detail.slice(0, 8192), stage: errorStage,
    logs: [...logs] });
}

function progress(stage: string, loaded?: number, total?: number, note?: string): void {
  worker.postMessage({ schema_version: 1, type: "progress", generation, stage,
    ...(loaded === undefined ? {} : { loaded }), ...(total === undefined ? {} : { total }),
    ...(note === undefined ? {} : { note }) });
}

function ownedBuffer(bytes: Uint8Array): ArrayBuffer {
  const buffer = new ArrayBuffer(bytes.byteLength);
  new Uint8Array(buffer).set(bytes);
  return buffer;
}

// The bytes' own buffer when the view spans all of it, so no copy is made.
function exactBuffer(bytes: Uint8Array): ArrayBuffer {
  return bytes.buffer instanceof ArrayBuffer && bytes.byteOffset === 0
    && bytes.byteLength === bytes.buffer.byteLength ? bytes.buffer : ownedBuffer(bytes);
}

function readOutput(fs: WasmFs, path: string): Uint8Array {
  errorStage = `read output ${path}`;
  const stat = fs.lstat(path);
  if (!fs.isFile(stat.mode) || stat.size <= 0 || stat.size > OUTPUT_LIMIT) {
    throw new Error("WASM result must be a nonempty file of at most 8 MiB");
  }
  const bytes = new Uint8Array(fs.readFile(path));
  if (bytes.byteLength !== stat.size) throw new Error("WASM result size changed while reading");
  return bytes;
}

// Decoded body size. Content-Length counts encoded bytes when Content-Encoding is set.
function decodedLength(response: Response): number | undefined {
  const header = response.headers.get("X-Uncompressed-Length")
    ?? (response.headers.get("Content-Encoding") ? null : response.headers.get("Content-Length"));
  const value = header !== null && /^\d+$/.test(header.trim()) ? Number(header) : NaN;
  return Number.isSafeInteger(value) && value > 0 && value <= PREALLOCATE_LIMIT ? value : undefined;
}

async function readBody(response: Response, report?: (loaded: number, total?: number) => void): Promise<Uint8Array> {
  const reader = report ? response.body?.getReader() : undefined;
  if (!report || !reader) return new Uint8Array(await response.arrayBuffer());
  const total = decodedLength(response);
  // One buffer of the announced size avoids holding every chunk plus their concatenation.
  const buffer = new Uint8Array(total ?? 0);
  let chunks: Uint8Array[] | null = total === undefined ? [] : null;
  let loaded = 0;
  let reported = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    if (chunks === null && loaded + value.length > buffer.length) chunks = [buffer.subarray(0, loaded)];
    if (chunks) chunks.push(value);
    else buffer.set(value, loaded);
    loaded += value.length;
    const now = Date.now();
    if (now - reported >= PROGRESS_INTERVAL_MS) {
      reported = now;
      report(loaded, total);
    }
  }
  report(loaded, total);
  if (!chunks) return buffer.subarray(0, loaded);
  const joined = new Uint8Array(loaded);
  let offset = 0;
  for (const chunk of chunks) {
    joined.set(chunk, offset);
    offset += chunk.length;
  }
  return joined;
}

async function download(url: URL, cache: RequestCache, limit?: number,
                        report?: (loaded: number, total?: number) => void): Promise<Uint8Array> {
  const response = await fetch(url, { cache, credentials: "omit", redirect: "error" });
  if (!response.ok) throw new Error(`WASM download failed: HTTP ${response.status}`);
  if (limit !== undefined && Number(response.headers.get("Content-Length")) > limit) {
    throw new Error("WASM manifest exceeds 64 KiB");
  }
  const bytes = await readBody(response, report);
  if (limit !== undefined && bytes.length > limit) throw new Error("WASM manifest exceeds 64 KiB");
  return bytes;
}

function deploymentFiles(artifacts: Record<StoredArtifact, Uint8Array>): Record<string, Uint8Array> {
  return { [ARTIFACT_FILES.mjs]: artifacts.mjs, [ARTIFACT_FILES.wasm]: artifacts.wasm };
}

// Artifacts that disagree with an authentic manifest. Empty when the manifest itself
// is wrong, since fetching artifacts again cannot repair that.
async function staleArtifacts(bundleBytes: Uint8Array,
                              artifacts: Record<StoredArtifact, Uint8Array>): Promise<StoredArtifact[]> {
  if (!RULES_DEPLOYMENT_ID || await sha256(bundleBytes) !== RULES_DEPLOYMENT_ID) return [];
  let manifest: unknown;
  try { manifest = JSON.parse(decoder.decode(bundleBytes)); } catch { return []; }
  if (!record(manifest) || !record(manifest.files)) return [];
  const stale: StoredArtifact[] = [];
  for (const name of ["wasm", "mjs"] as const)
    if (manifest.files[ARTIFACT_FILES[name]] !== await sha256(artifacts[name])) stale.push(name);
  return stale;
}

type ArtifactSource = "stored" | RequestCache;

// Stored bytes of this deployment where present, the network for the rest. Each artifact
// later moves at most from the store, to the network, to the network bypassing the HTTP cache.
async function loadArtifacts(fetchArtifact: (name: StoredArtifact, cache: RequestCache) => Promise<Uint8Array>)
    : Promise<{ artifacts: Record<StoredArtifact, Uint8Array>; source: Record<StoredArtifact, ArtifactSource> }> {
  const stored = await readStoredArtifacts(RULES_DEPLOYMENT_ID);
  if (stored.wasm && stored.mjs) progress("download", undefined, undefined, "stored");
  const [wasm, mjs] = await Promise.all([stored.wasm ?? fetchArtifact("wasm", "default"),
    stored.mjs ?? fetchArtifact("mjs", "default")]);
  return { artifacts: { wasm, mjs },
    source: { wasm: stored.wasm ? "stored" : "default", mjs: stored.mjs ? "stored" : "default" } };
}

async function prepare(requestGeneration: number): Promise<void> {
  errorStage = "prepare module";
  if (phase !== "new") throw new Error("WASM Worker has already been initialized");
  generation = requestGeneration;
  phase = "initializing";
  if (typeof document !== "undefined" || typeof worker.close !== "function"
      || worker.window !== undefined) {
    throw new Error("Native rules require an isolated Dedicated Worker");
  }
  // Versioned URLs never change under one deployment id, so an HTTP cache may keep them.
  const artifactUrl = (name: StoredArtifact) => new URL(
    `/rules/${ARTIFACT_FILES[name]}?v=${encodeURIComponent(RULES_DEPLOYMENT_ID)}`, worker.location.href);
  const bundleUrl = new URL("/rules/qsanguosha_client_wasm.bundle.json", worker.location.href);
  const fetchArtifact = (name: StoredArtifact, cache: RequestCache) => name === "wasm"
    ? download(artifactUrl(name), cache, undefined, (loaded, total) => progress("download", loaded, total))
    : download(artifactUrl(name), cache, 16 * 1024 * 1024);
  progress("download");
  // The 243-byte bundle is always fresh: it decides whether stored bytes are current.
  const [{ artifacts, source }, bundleBytes] = await Promise.all([loadArtifacts(fetchArtifact),
    download(bundleUrl, "no-store", MANIFEST_LIMIT)]);
  errorStage = "verify deployment";
  progress("verify");
  for (;;) {
    try {
      await verifyDeploymentBundle(bundleBytes, RULES_DEPLOYMENT_ID, deploymentFiles(artifacts));
      break;
    } catch (error) {
      const stale = await staleArtifacts(bundleBytes, artifacts);
      if (!stale.length || stale.some(name => source[name] === "reload")) throw error;
      errorStage = "prepare module";
      progress("download");
      await Promise.all(stale.map(async name => {
        if (source[name] === "stored") deleteStoredArtifact(name, RULES_DEPLOYMENT_ID);
        const cache = source[name] === "stored" ? "default" : "reload";
        source[name] = cache;
        // Release the rejected bytes before their replacement is allocated.
        artifacts[name] = new Uint8Array(0);
        artifacts[name] = await fetchArtifact(name, cache);
      }));
      errorStage = "verify deployment";
      progress("verify");
    }
  }
  const wasmBinary = exactBuffer(artifacts.wasm);
  const magic = new Uint8Array(wasmBinary, 0, Math.min(8, wasmBinary.byteLength));
  if (magic.length < 8 || ![0, 97, 115, 109, 1, 0, 0, 0].every((value, index) => magic[index] === value)) {
    throw new Error("Missing or invalid WebAssembly binary");
  }
  // Import precisely the bytes just verified, avoiding a second cached fetch.
  const verifiedUrl = URL.createObjectURL(new Blob([ownedBuffer(artifacts.mjs)], { type: "text/javascript" }));
  let factory;
  errorStage = "import module";
  progress("compile");
  try { ({ default: factory } = await import(/* @vite-ignore */ verifiedUrl)); }
  finally { URL.revokeObjectURL(verifiedUrl); }
  if (typeof factory !== "function") throw new Error("WASM module must export an Emscripten factory");
  // Qt's Worker timer implementation names window; provide only real timers.
  worker.window = Object.freeze({
    setTimeout: globalThis.setTimeout.bind(globalThis),
    clearTimeout: globalThis.clearTimeout.bind(globalThis),
  });
  const options: FactoryOptions = {
    noInitialRun: true, noExitRuntime: true, wasmBinary,
    locateFile(path) {
      if (!path.endsWith(".wasm")) throw new Error(`Unexpected WASM module dependency: ${path}`);
      return artifactUrl("wasm").href;
    },
    print: log, printErr: log,
    onAbort(reason) {
      aborted = true;
      log(`WASM abort: ${String(reason)}`);
      // Qt callbacks can abort while the main thread is displaying an earlier
      // result. Invalidate that result immediately, even without a new query.
      if (phase === "ready") {
        phase = "failed";
        reportError(new Error("WASM runtime aborted"), requestGeneration);
      }
    },
    preInit: [], preRun: [],
  };
  // Settings has static storage duration. Isolate ENV before native constructors.
  options.preInit.push(() => {
    if (!options.ENV) throw new Error("WASM module does not export ENV before initialization");
    Object.assign(options.ENV, { HOME: "/userdata", XDG_CONFIG_HOME: "/userdata/config",
      XDG_DATA_HOME: "/userdata/data", TMPDIR: "/tmp" });
    delete options.ENV.QT_HASH_SEED;
  });
  options.preRun.push(module => {
    const fs = (module ?? options).FS;
    if (!fs) throw new Error("WASM module does not export FS");
    for (const path of ["/work", "/userdata/config", "/userdata/data", "/tmp"]) fs.mkdirTree(path);
    fs.chdir("/work");
  });
  errorStage = "initialize module";
  runtime = await factory(options) as RulesModule;
  if (aborted || !runtime?.FS || typeof runtime._qsan_client_bridge_schema !== "function"
      || runtime._qsan_client_bridge_schema() !== RULES_BRIDGE_SCHEMA
      || typeof runtime._qsan_client_code_identity !== "function"
      || typeof runtime._qsan_client_initialize !== "function"
      || typeof runtime._qsan_client_stream !== "function"
      || typeof runtime._qsan_client_shutdown !== "function") {
    throw new Error("WASM initialization failed or client runtime exports are missing");
  }
  errorStage = "native code identity";
  const codeStatus = runtime._qsan_client_code_identity();
  if (aborted || codeStatus !== 0) throw new Error(`WASM code identity failed (${codeStatus})`);
  const code = JSON.parse(decoder.decode(readOutput(runtime.FS, "/work/code.json")));
  if (!record(code) || code.protocol_version !== 2 || code.bridge_schema !== RULES_BRIDGE_SCHEMA
      || typeof code.cpp_hash !== "string" || typeof code.bindings_abi !== "string"
      || !record(code.interaction_schemas) || typeof code.code_id !== "string")
    throw new Error("WASM returned an invalid code identity");
  const unsignedCode = { protocol_version: code.protocol_version, bridge_schema: code.bridge_schema,
    cpp_hash: code.cpp_hash, bindings_abi: code.bindings_abi,
    interaction_schemas: code.interaction_schemas };
  if (await sha256(encoder.encode(`qsan-rules-code-v1\0${canonical(unsignedCode)}`)) !== code.code_id)
    throw new Error("rules_identity_invalid");
  worker.postMessage({ schema_version: 1, type: "prepared", generation, code });
  // Keep downloads that verified and instantiated. The write's structured clone runs
  // here, while the page opens its socket, and the same buffer Emscripten holds is passed.
  if (source.wasm !== "stored") storeArtifact("wasm", RULES_DEPLOYMENT_ID, wasmBinary);
  if (source.mjs !== "stored") storeArtifact("mjs", RULES_DEPLOYMENT_ID, exactBuffer(artifacts.mjs));
}

async function initialize(requestGeneration: number, serverIdentity: unknown, contentValue: unknown): Promise<void> {
  errorStage = "verify server identity";
  if (phase !== "initializing" || !runtime || aborted) throw new Error("rules_reload_required");
  recoverable = true;
  const server = await verifyNativeIdentity(serverIdentity);
  const code = JSON.parse(decoder.decode(readOutput(runtime.FS, "/work/code.json")));
  if (!record(code) || code.code_id !== server.code_id) throw new Error("rules_version_mismatch");
  const content = validateContentManifest(contentValue);
  errorStage = "fetch content";
  const files = await fetchContent(content, fetch, false, (done, total) => progress("fetch_content", done, total));
  errorStage = "install content";
  progress("install_content");
  // installContent clears /assets first, so a retry after a failure here starts clean.
  installContent(runtime.FS, files, content.runtime_content);
  errorStage = "verify installed content";
  progress("verify_content");
  await verifyInstalledContent(runtime.FS, content);
  if (aborted) throw new Error("WASM initialization aborted");
  errorStage = "native client initialization";
  progress("engine");
  recoverable = false;
  const status = runtime._qsan_client_initialize();
  if (aborted || status !== 0) throw new Error(`WASM client initialization failed (${status})`);
  const info: unknown = JSON.parse(decoder.decode(readOutput(runtime.FS, "/work/init.json")));
  if (!record(info) || info.schema_version !== RULES_BRIDGE_SCHEMA || !integer(info.card_count, 1)
      || !Array.isArray(info.registry) || info.registry.length !== info.card_count) {
    throw new Error("WASM returned an invalid card registry");
  }
  const ids = new Set<number>();
  for (const entry of info.registry as unknown[]) {
    if (!record(entry) || !integer(entry.id, 0) || ids.has(entry.id)
        || typeof entry.object_name !== "string" || !entry.object_name
        || typeof entry.class_name !== "string" || !entry.class_name
        || typeof entry.package !== "string" || !integer(entry.suit, 0) || entry.suit > 6
        || !integer(entry.number, 0)) {
      throw new Error("WASM returned an invalid card registry entry");
    }
    ids.add(entry.id);
  }
  const declaredExtensions = content.files.filter(entry => entry.role === "rules"
    && entry.path.startsWith("extensions/")).map(entry => entry.path.slice("extensions/".length)).sort();
  if (canonical(info.extension_files) !== canonical(declaredExtensions))
    throw new Error("rules_content_unsupported");
  const native = await verifyNativeIdentity(info.rules_bundle);
  if (canonical(native) !== canonical(server)) {
    const fields = [...new Set([...Object.keys(native), ...Object.keys(server)])]
      .filter(key => canonical(native[key]) !== canonical(server[key]));
    throw new Error(`rules_version_mismatch: identity fields ${fields.join(", ")}`);
  }
  // Arm raw-frame ingress before the transport exists. This permanently locks
  // out the external-snapshot entry, so no browser state can replace the
  // native one for the rest of this Engine's life.
  errorStage = "reset native stream";
  const armed = runStream({ schema_version: 1, action: "reset", generation: requestGeneration });
  if (armed.success !== true) {
    throw new Error(`WASM stream reset rejected: ${String(armed.reason)}`);
  }
  phase = "ready";
  worker.postMessage({ schema_version: 1, type: "ready", generation, info });
}

// One operation per native call; the host reads and replaces fixed paths.
function runStream(operation: Record<string, unknown>): Record<string, unknown> {
  if (!runtime || aborted) throw new Error("WASM runtime is unavailable");
  const bytes = encoder.encode(JSON.stringify(operation));
  if (bytes.byteLength === 0 || bytes.byteLength > INPUT_LIMIT) {
    throw new Error("WASM stream operation must be 1 byte to 4 MiB of JSON");
  }
  runtime.FS.writeFile("/work/stream.json", bytes);
  const status = runtime._qsan_client_stream();
  if (aborted || status !== 0) throw new Error(`WASM stream operation failed (${status})`);
  const result: unknown = JSON.parse(decoder.decode(readOutput(runtime.FS, "/work/stream-result.json")));
  if (!record(result) || result.schema_version !== 1 || typeof result.success !== "boolean"
      || typeof result.reason !== "string" || !record(result.status)) {
    throw new Error("WASM returned an invalid stream result");
  }
  return result;
}

// Frames, queries and submissions. A reset belongs to initialization, never to a
// message: replaying it would silently discard committed native state.
function stream(message: Record<string, unknown>): void {
  if (phase !== "ready" || !runtime || aborted) throw new Error("WASM runtime is unavailable");
  if (!integer(message.id, 1) || !Array.isArray(message.ops) || message.ops.length === 0
      || message.ops.length > 256) {
    throw new Error("WASM stream request must contain an id and 1 to 256 operations");
  }
  // A query/submission has one correlated result. Never append a frame snapshot
  // over its evaluation or reserved wire in the same controller response.
  const frameBatch = message.ops.every(operation => record(operation) && operation.action === "frame");
  if (!frameBatch && message.ops.length !== 1)
    throw new Error("WASM queries and submissions must be standalone operations");
  const results: Record<string, unknown>[] = [];
  for (const operation of message.ops as unknown[]) {
    if (!record(operation) || operation.schema_version !== 1 || operation.generation !== generation
      || (operation.action !== "frame" && operation.action !== "query"
        && operation.action !== "submit_selection")) {
      throw new Error("WASM stream operations must be current-generation frames, queries, or submissions");
    }
    const result = runStream(operation);
    results.push(result);
    // A rejected operation ends the batch; the controller decides what is fatal.
    if (result.success !== true) break;
  }
  // Append one native presentation snapshot after the committed frame batch.
  // STATE_SYNC remains private until its end notification has been reduced.
  const last = results[results.length - 1];
  if (last?.success === true && record(last.status) && last.status.synchronizing === false
      && frameBatch) {
    const status = last.status;
    if (!integer(status.revision, 0) || typeof status.request_id !== "string"
        || typeof message.event_cursor !== "string")
      throw new Error("Native presentation correlation is invalid");
    results.push(runStream({ schema_version: 1, action: "presentation", generation,
      revision: status.revision, request_id: status.request_id, event_cursor: message.event_cursor }));
  }
  worker.postMessage({ schema_version: 1, type: "stream", generation, id: message.id, results });
}

function dispose(requestGeneration: number): void {
  try {
    if (runtime && !aborted) {
      const status = runtime._qsan_client_shutdown();
      if (status !== 0) throw new Error(`WASM client shutdown failed (${status})`);
    }
    worker.postMessage({ schema_version: 1, type: "disposed", generation: requestGeneration });
  } finally {
    runtime = undefined;
    phase = "disposed";
    worker.close();
  }
}

async function receive(value: unknown): Promise<void> {
  if (phase === "disposed") return;
  const message = record(value) ? value : {};
  const requestGeneration = integer(message.generation, 0) ? message.generation : generation ?? 0;
  const id = integer(message.id, 1) ? message.id : undefined;
  // A delayed message from another session must not mutate the live engine.
  if (generation !== undefined && requestGeneration !== generation) {
    reportError(new Error("Stale WASM session generation"), requestGeneration, id);
    return;
  }
  try {
    if (message.schema_version !== 1 || !integer(message.generation, 0)) {
      throw new Error("Invalid WASM Worker message");
    }
    if (message.type === "dispose") dispose(requestGeneration);
    else if (message.type === "prepare") await prepare(requestGeneration);
    else if (message.type === "initialize") await initialize(requestGeneration, message.identity, message.content);
    else if (message.type === "stream") stream(message);
    else throw new Error("Unknown WASM Worker request");
  } catch (error) {
    // Content stages before native initialization leave the prepared engine reusable.
    const reusable = recoverable && !aborted && message.type === "initialize";
    phase = reusable ? "initializing" : "failed";
    reportError(error, requestGeneration, id, reusable);
  } finally {
    recoverable = false;
  }
}

// Async module loading and asset hashing must never overlap another request.
let queue = Promise.resolve();
worker.onmessage = event => { queue = queue.then(() => receive(event.data)); };

export {};
