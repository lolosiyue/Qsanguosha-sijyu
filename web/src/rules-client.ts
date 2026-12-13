import { RULES_BRIDGE_SCHEMA, isRulesIdentity, rulesErrorMessage, verifyNativeIdentity, canonical } from "./rules-identity";
import { installRulesCardCatalog, installRulesTranslations, resetRulesTranslations, validateRulesTranslations } from "./i18n";
import { Command, asNumber, asString, isObject, type JsonObject } from "./protocol";
import { RulesReopen, type LiveSession } from "./session";
import { gameActionModel, isSharedPresentation, type GameActionModel, type SharedPresentation } from "./game-presentation";
import { installPackageAssets, resetPackageAssets } from "./package-assets";

export interface RulesSelection {
  card_ids: number[];
  targets: string[];
  skill_name: string;
  skill_instance_id: number;
  user_string: string;
  // Rearrangement prompts answer with two ordered lists instead of one set.
  top: number[];
  bottom: number[];
}

// Native detail for one ViewAs candidate. Only `available` decides activation;
// the rest explains a disabled button and sizes the subcard step.
export interface RulesSkill {
  name: string;
  instance_id: number;
  available: boolean;
  status: string;
  v2: boolean;
  subcard_min: number;
  subcard_max: number;
  usage_scope: string;
  usage_used: number;
  invalid: boolean;
  response_or_use: boolean;
  expand_pile: string;
}

export interface RulesEvaluation {
  schema_version: number;
  generation: number;
  revision: number;
  request_id: string;
  known: boolean;
  reason: string;
  can_confirm: boolean;
  card_text: string;
  selectable_cards: number[];
  // Zone of each selectable/selected card: hand, equip, hand_pile, expand_pile
  // or sibling_pile. A shell groups by this instead of guessing from ownership.
  card_zones: Record<string, string>;
  selection_min: number;
  selection_max: number;
  // The shared ClientCore InteractionRequest this answer belongs to.
  interaction: JsonObject;
  skills: RulesSkill[];
  declarations: string[];
  // SkillDialogInfo for the selected skill: guhuo, juguan, tiansuan or empty.
  // The shell implements the shape, never a per-general branch.
  declaration_dialog: JsonObject;
  next_targets: { candidates: string[]; max_votes: Record<string, number> };
  player_metrics?: JsonObject;
  wire: { command: number; reply_to: string; payload: JsonObject } | null;
}

// Prompts whose whole answer is native: a set the Room already sent, its
// count contract and the canonical reply. No ViewAs card is built for these.
const ENUMERATED_COMMANDS: readonly number[] = [
  Command.SKILL_GUANXING, Command.SKILL_GONGXIN, Command.SKILL_YIJI
];

const NATIVE_COMMANDS: readonly number[] = [
  Command.PLAY_CARD, Command.RESPONSE_CARD, Command.ASK_PEACH, Command.NULLIFICATION,
  Command.DISCARD_CARD, Command.EXCHANGE_CARD, ...ENUMERATED_COMMANDS
];

export function isEnumeratedCommand(command: number): boolean {
  return ENUMERATED_COMMANDS.includes(command);
}

// The committed native view of the connection. The browser never computes it.
interface NativeStatus {
  generation: number;
  revision: number;
  requestId: string;
  active: boolean;
  synchronizing: boolean;
  failed: boolean;
}

interface Query {
  key: string;
  revision: number;
  requestId: string;
}

interface Submission {
  requestId: string;
  resolve(wire: JsonObject): void;
  reject(error: Error): void;
}

const UNBOUND: NativeStatus = { generation: -1, revision: -1, requestId: "",
  active: false, synchronizing: false, failed: false };
// Frames are small and already validated by the native decoder one at a time.
const FRAME_BATCH = 64;
const FRAME_BACKLOG = 4096;
// A load fails only after this long without a Worker progress report.
const LOAD_IDLE_MS = 90000;
const PREPARE_TIMEOUT = "WASM 加载超时；请确认 rules 资源已部署";

export interface RulesProgress {
  stage: string;
  loaded?: number;
  total?: number;
  // "stored" when the stage was served from the Worker's artifact store.
  note?: string;
}

// One Engine per connection, fed the exact transport frames in arrival order.
// Native state is the only rules state: a query carries a selection plus the
// correlation the runtime itself reported, never a browser-composed snapshot.
export class RulesController {
  result: RulesEvaluation | null = null;
  presentation: SharedPresentation | null = null;
  status = "idle";
  error = "";
  /** Current Worker load stage; null when nothing is loading. */
  progress: RulesProgress | null = null;
  /** Completed load stages of the current connection, oldest first. */
  timings: { stage: string; ms: number; note?: string }[] = [];
  private stageStarted = 0;
  // A pre-socket load of cached content, whose failure falls back to the cold path.
  private cachedLoad = false;
  private worker: Worker | null = null;
  private generation = -1;
  private ready = false;
  private registryCount = 0;
  private frames: Record<string, unknown>[] = [];
  private desired: { requestId: string; selection: RulesSelection } | null = null;
  private desiredKey = "";
  private rejectedKey = "";
  private native: NativeStatus = UNBOUND;
  private inFlight: { query: Query | null; submission: Submission | null; id: number } | null = null;
  private receiving = false;
  private completingSubmission: Submission | null = null;
  private resultKey = "";
  private eventCursor = "0";
  private actionModelKey = "";
  private actionModelRevision = 0;
  private sequence = 0;
  private timer: ReturnType<typeof setTimeout> | undefined;
  private session: LiveSession | null = null;
  private disposed = false;
  private identity: JsonObject | null = null;
  private identityWait: { resolve(value: JsonObject): void; reject(error: Error): void } | null = null;

  private code: JsonObject | null = null;
  private content: JsonObject | null = null;
  private admitted = false;
  private pendingTranslations: unknown = null;
  private prepareWait: { resolve(): void; reject(error: Error): void } | null = null;

  async initialize(session: LiveSession, hello?: JsonObject): Promise<JsonObject | RulesReopen | null> {
    const generation = session.generation;
    session.setNativeSubmitter((requestId, intent) => this.submitSelection(requestId, intent));
    if (!hello) {
      this.releaseWorker();
      this.session = session;
      this.generation = generation;
      this.error = "";
      this.timings = [];
      if (this.disposed) throw new Error("rules_reload_required");
      // Capture Hello even while a new content VM is being prepared.
      session.setFrameSink((value, outgoing, frame) => this.observe(value, outgoing, frame));
      await this.prepareWorker();
      this.assertLive(session, generation);
      const cached = this.readCache();
      if (cached && cached.identity.code_id === this.code?.code_id) {
        this.cachedLoad = true;
        const loaded = await this.loadContent(cached.identity, cached.content).then(() => true, (error: unknown) => {
          console.warn("[rules] cached content failed to load:", error instanceof Error ? error.message : String(error));
          return false;
        });
        this.cachedLoad = false;
        this.assertLive(session, generation);
        if (loaded) {
          installPackageAssets(cached.content);
          return this.identity;
        }
        // Only a missed shortcut: continue on the cold path with this or a fresh Worker.
        this.clearCache();
        if (!this.worker) {
          await this.prepareWorker();
          this.assertLive(session, generation);
        }
      }
      return null;
    }
    const identity = await verifyNativeIdentity(hello.rules_bundle);
    this.assertLive(session, generation);
    if (identity.code_id !== this.code?.code_id)
      throw new Error(`rules_version_mismatch: server code ${identity.code_id}, runtime code ${this.code?.code_id}`);
    if (!isObject(hello.rules_content)) throw new Error("rules_content_unsupported");
    const content = hello.rules_content;
    if (!this.ready || this.identity?.bundle_id !== identity.bundle_id
        || canonical(this.content) !== canonical(content)) {
      // The second Hello must find exactly what the socket-less load installed.
      if (session.contentReopened) throw new Error("rules_reload_required");
      if (!session.isLocal) {
        // Loading can outlast the server's signup window. Keep the content, let the
        // session drop this socket, load with none open, then reconnect once.
        this.saveCache(identity, content);
        return new RulesReopen(() => this.loadServerContent(session, generation, identity, content, false));
      }
      await this.loadServerContent(session, generation, identity, content, true);
    }
    this.assertLive(session, generation);
    installPackageAssets(content);
    installRulesTranslations(this.pendingTranslations);
    this.admitted = true;
    this.saveCache(identity, content);
    this.pump();
    return this.identity;
  }

  private assertLive(session: LiveSession, generation: number): void {
    if (generation !== session.generation || generation !== this.generation || this.disposed)
      throw new Error("rules_reload_required");
  }

  private async loadServerContent(session: LiveSession, generation: number, identity: JsonObject,
                                  content: JsonObject, keepFrames: boolean): Promise<void> {
    // After a reopen, the dropped socket's Hello must not precede the next one natively.
    const frames = keepFrames ? this.frames : [];
    this.frames = frames;
    if (this.ready || this.status === "failed" || !this.worker) {
      this.releaseWorker();
      this.frames = frames;
      await this.prepareWorker();
      this.assertLive(session, generation);
      if (identity.code_id !== this.code?.code_id) throw new Error("rules_version_mismatch");
    }
    await this.loadContent(identity, content);
    this.assertLive(session, generation);
  }

  private prepareWorker(): Promise<void> {
    return new Promise((resolve, reject) => {
      this.prepareWait = { resolve, reject };
      this.startWorker();
    });
  }

  private loadContent(identity: JsonObject, content: JsonObject): Promise<JsonObject> {
    this.content = content;
    this.status = "loading";
    return new Promise((resolve, reject) => {
      this.identityWait = { resolve, reject };
      this.armTimeout(LOAD_IDLE_MS, "rules_reload_required");
      this.worker?.postMessage({ schema_version: 1, type: "initialize", generation: this.generation,
        identity, content });
    });
  }

  private markStage(next: string | null): void {
    const current = this.progress?.stage;
    if (current === next) return;
    const now = performance.now();
    if (current) {
      const ms = Math.round(now - this.stageStarted);
      const note = this.progress?.note;
      this.timings.push({ stage: current, ms, note });
      console.info(`[rules] ${current} ${ms} ms${note ? ` (${note})` : ""}`);
    }
    this.stageStarted = now;
  }

  private readCache(): { identity: JsonObject; content: JsonObject } | null {
    try {
      const value: unknown = JSON.parse(localStorage.getItem("qsan-rules-content-v1") ?? "null");
      return isObject(value) && isRulesIdentity(value.identity) && isObject(value.content)
        ? { identity: value.identity, content: value.content } : null;
    } catch { return null; }
  }

  private saveCache(identity: JsonObject, content: JsonObject): void {
    try { localStorage.setItem("qsan-rules-content-v1", JSON.stringify({ identity, content })); }
    catch { /* Storage is optional; the next connection can negotiate from Hello. */ }
  }

  private clearCache(): void {
    try { localStorage.removeItem("qsan-rules-content-v1"); } catch { /* Optional cache. */ }
  }

  constructor(private readonly onChange: () => void) {}

  supports(command: number): boolean {
    return NATIVE_COMMANDS.includes(command);
  }

  // True while the shell should read its set and counts from the native
  // structured request rather than from raw wire payload fields.
  enumerated(command: number): boolean {
    return isEnumeratedCommand(command);
  }

  // Correlation is the runtime's own generation/revision/request, not the
  // reducer's: the two count different events and the Worker trails the socket.
  private key(revision: number, requestId: string, selection: RulesSelection): string {
    return JSON.stringify([this.generation, revision, requestId, selection]);
  }

  private idle(): boolean {
    return this.frames.length === 0 && this.inFlight === null && this.completingSubmission === null;
  }

  current(session: LiveSession, selection: RulesSelection): boolean {
    return !this.disposed && this.result !== null && this.idle()
      && session.phase === "active" && !session.synchronizing
      && this.generation === session.generation
      && this.native.requestId === (session.interaction?.messageId ?? "")
      && this.resultKey === this.key(this.native.revision, this.native.requestId, selection);
  }

  actionModel(): GameActionModel | null {
    const selection = this.desired?.selection;
    if (!this.result || !selection || !this.session || !this.current(this.session, selection)) return null;
    const key = JSON.stringify([this.native.generation, this.native.revision,
      this.native.requestId, this.resultKey, selection]);
    if (key !== this.actionModelKey) {
      this.actionModelKey = key;
      this.actionModelRevision = this.actionModelRevision >= Number.MAX_SAFE_INTEGER
        ? 1 : this.actionModelRevision + 1;
    }
    return gameActionModel(this.result, selection, String(this.native.generation),
      String(this.actionModelRevision));
  }

  currentPresentation(): SharedPresentation | null {
    const view = this.presentation;
    return view && this.native.generation === this.generation && this.native.active
      && !this.native.failed && !this.native.synchronizing
      && view.session_generation === String(this.native.generation)
      && view.presentation_revision === String(this.native.revision)
      && view.request_id === this.native.requestId ? view : null;
  }

  /** Submit a response intent; native ingress alone produces the transport wire. */
  submitSelection(requestId: string, selection: JsonObject): Promise<JsonObject> {
    if (this.disposed || !this.worker || !this.ready || !this.admitted
        || !this.idle() || !this.native.active || this.native.failed
        || this.native.synchronizing || this.native.requestId !== requestId
        || this.session?.generation !== this.generation)
      return Promise.reject(new Error("询问已更新，请重新选择"));
    return new Promise((resolve, reject) => {
      const key = `submit:${this.native.revision}:${requestId}:${JSON.stringify(selection)}`;
      this.dispatch([{ schema_version: 1, action: "submit_selection", generation: this.generation,
        revision: this.native.revision, request_id: requestId, selection: structuredClone(selection) }], null,
        { requestId, resolve, reject });
      this.status = "submitting";
      this.resultKey = key;
    });
  }

  // Exact bytes, in transport order, including every frame this client sent.
  private observe(generation: number, outgoing: boolean, frame: string): void {
    if (this.disposed || generation !== this.generation || !this.worker
        || this.status === "failed")
      return;
    if (this.frames.length >= FRAME_BACKLOG) {
      this.fail("规则数据流积压过多；请重新连接");
      return;
    }
    this.frames.push({ schema_version: 1, action: "frame", generation,
      direction: outgoing ? "outgoing" : "incoming", frame });
    this.pump();
  }

  update(session: LiveSession, selection: RulesSelection): void {
    if (this.disposed)
      return;
    this.session = session;
    if (this.generation !== session.generation) {
      this.releaseWorker();
      this.generation = session.generation;
      this.status = "idle";
      this.error = "";
    }
    const interaction = session.interaction;
    if (session.phase !== "active" || session.synchronizing || !interaction
        || !this.supports(interaction.command)) {
      this.desired = null;
      this.desiredKey = "";
      return;
    }
    const key = JSON.stringify([interaction.messageId, selection]);
    if (key === this.desiredKey)
      return;
    this.desired = { requestId: interaction.messageId, selection };
    this.desiredKey = key;
    // Failures stay visible until a new connection; a fresh Engine cannot be
    // given the frames this one already consumed.
    if (this.status === "failed")
      return;
    this.pump();
  }

  private startWorker(): void {
    this.status = "loading";
    try {
      const worker = new Worker(new URL("./rules-worker.ts", import.meta.url), { type: "module" });
      this.worker = worker;
      worker.addEventListener("message", (event: MessageEvent) => {
        if (this.worker !== worker || this.disposed)
          return;
        try {
          this.receiving = true;
          this.receive(event.data);
        } catch (error) {
          this.fail(error instanceof Error ? error.message : String(error));
        } finally {
          this.receiving = false;
          this.pump();
          this.notifyDrained();
        }
      });
      worker.addEventListener("error", (event) => {
        if (this.worker === worker)
          this.fail(event.message || "WASM Worker 加载失败");
      });
      worker.addEventListener("messageerror", () => {
        if (this.worker === worker)
          this.fail("无法读取 WASM Worker 回复");
      });
      this.armTimeout(LOAD_IDLE_MS, PREPARE_TIMEOUT);
      worker.postMessage({ schema_version: 1, type: "prepare", generation: this.generation });
    } catch (error) {
      this.fail(error instanceof Error ? error.message : String(error), false);
    }
  }

  private receive(message: unknown): void {
    if (!isObject(message) || message.schema_version !== 1 || message.generation !== this.generation)
      throw new Error("WASM Worker 回复版本或连接不符");
    if (message.type === "error") {
      // Keep the Worker's bounded native log visible when initialization fails.
      console.warn("WASM runtime failure:", asString(message.stage), asString(message.error),
        Array.isArray(message.logs) ? message.logs.join("\n") : "");
      this.fail(asString(message.error) || "WASM 规则执行失败", true, message.recoverable === true);
      return;
    }
    if (message.type === "progress") {
      if (typeof message.stage !== "string" || !message.stage) return;
      this.markStage(message.stage);
      this.progress = { stage: message.stage,
        loaded: Number.isSafeInteger(message.loaded) ? message.loaded as number : undefined,
        total: Number.isSafeInteger(message.total) ? message.total as number : undefined,
        note: typeof message.note === "string" ? message.note : undefined };
      // Only a pending load is idle-timed; a progress report must never extend a
      // dispatch deadline sharing the same timer slot.
      if (this.status === "loading" && this.inFlight === null && (this.prepareWait || this.identityWait))
        this.armTimeout(LOAD_IDLE_MS, this.prepareWait ? PREPARE_TIMEOUT : "rules_reload_required");
      return;
    }
    if (message.type === "prepared") {
      if (!this.prepareWait || !isObject(message.code) || typeof message.code.code_id !== "string")
        throw new Error("rules_identity_invalid");
      this.code = message.code;
      this.markStage(null);
      this.progress = null;
      this.clearTimeout();
      this.status = "prepared";
      const waiting = this.prepareWait;
      this.prepareWait = null;
      waiting.resolve();
      return;
    }
    if (message.type === "ready") {
      if (this.ready || !isObject(message.info) || message.info.schema_version !== RULES_BRIDGE_SCHEMA
          || !Number.isSafeInteger(message.info.card_count) || !Array.isArray(message.info.registry))
        throw new Error("WASM 卡牌目录格式错误");
      const count = message.info.card_count as number;
      const registry = message.info.registry;
      if (count <= 0 || registry.length !== count)
        throw new Error("WASM 卡牌目录不完整");
      const records: JsonObject[] = [];
      for (let id = 0; id < count; ++id) {
        const entry = registry[id];
        if (!isObject(entry) || entry.id !== id || typeof entry.object_name !== "string"
            || typeof entry.suit !== "number" || typeof entry.number !== "number")
          throw new Error("WASM 卡牌目录识别不符");
        records.push(entry);
      }
      if (!isRulesIdentity(message.info.rules_bundle)) throw new Error("rules_identity_invalid");
      this.identity = message.info.rules_bundle;
      const translations = validateRulesTranslations(message.info.translations);
      installRulesCardCatalog(records);
      this.pendingTranslations = translations;
      this.registryCount = count;
      this.ready = true;
      this.markStage(null);
      this.progress = null;
      this.clearTimeout();
      this.status = "ready";
      const waiting = this.identityWait;
      this.identityWait = null;
      waiting?.resolve(this.identity);
      this.pump();
      this.onChange();
      return;
    }
    if (message.type !== "stream" || !this.inFlight || message.id !== this.inFlight.id)
      throw new Error("WASM Worker 查询关联不符");
    const results = (message as unknown as { results: unknown }).results;
    if (!Array.isArray(results) || results.length === 0)
      throw new Error("WASM 规则数据流回复格式错误");
    const last: unknown = results[results.length - 1];
    if (!isObject(last) || last.schema_version !== 1 || typeof last.success !== "boolean"
        || typeof last.reason !== "string")
      throw new Error("WASM 规则数据流回复格式错误");
    const query = this.inFlight.query;
    const submission = this.inFlight.submission;
    this.clearTimeout();
    // The runtime reports what it has committed; the browser never assumes it.
    this.native = nativeStatus(last.status);
    if (this.native.generation !== this.generation)
      throw new Error("WASM 规则数据流连接不符");
    this.inFlight = null;
    if (submission !== null) {
      if (!last.success) {
        submission.reject(new Error(rulesErrorMessage(last.reason)));
      } else if (!isObject(last.wire) || last.wire.type !== "reply"
          || !Number.isSafeInteger(last.wire.command) || last.wire.reply_to !== submission.requestId
          || last.wire.has_payload !== true || !isObject(last.wire.payload)) {
        submission.reject(new Error("native_reply_invalid"));
        throw new Error("native_reply_invalid");
      } else {
        // Let the Promise consumer send/observe this reserved wire before any
        // queued frame, render callback or preview can pump the native stream.
        this.completingSubmission = submission;
        submission.resolve(last.wire);
        queueMicrotask(() => {
          if (this.completingSubmission !== submission) return;
          this.completingSubmission = null;
          this.pump();
          this.notifyDrained();
        });
      }
      this.status = "ready";
    } else if (!last.success) {
      // A refused frame leaves native state unusable until a new connection.
      // A refused query only means this exact selection has no committed answer.
      if (query === null) {
        this.fail(last.reason);
        return;
      }
      this.rejectedKey = query.key;
      this.result = null;
      this.resultKey = "";
      this.status = "unsupported";
      this.error = rulesErrorMessage(last.reason);
    } else if (query !== null) {
      const parsed: unknown = last.evaluation;
      if (!isRulesEvaluation(parsed) || parsed.generation !== this.generation
          || parsed.revision !== query.revision || parsed.request_id !== query.requestId)
        throw new Error("WASM 规则结果格式或 request 不符");
      this.result = parsed;
      this.resultKey = query.key;
      this.status = parsed.known ? "ready" : "unsupported";
      this.error = parsed.known ? "" : parsed.reason;
    }
    let hydrated = false;
    const presentation: unknown = last.presentation;
    if (query === null && isSharedPresentation(presentation)) {
      if (presentation.session_generation !== String(this.native.generation)
          || presentation.presentation_revision !== String(this.native.revision)
          || presentation.request_id !== this.native.requestId)
        throw new Error("WASM presentation snapshot correlation mismatch");
      const previousEvents = this.presentation?.session_generation === presentation.session_generation
        ? this.presentation.events : [];
      const seen = new Set<string>();
      const events = [...previousEvents, ...presentation.events]
        .filter((event, index) => {
          const key = `${event.generation}:${event.sequence}`;
          if (seen.has(key)) return false;
          seen.add(key);
          // First appearance only: acceptance drivers collect the battle log from the console.
          if (index >= previousEvents.length)
            console.info("[BATTLE_LOG]", event.payload?.log_type ?? event.command, event.text);
          return true;
        })
        .slice(-200);
      this.presentation = { ...presentation, events };
      this.eventCursor = presentation.event_cursor;
      // Frames received while this batch ran still belong to a later snapshot.
      // Publish only after the observed transport queue reaches its commit.
      if (this.frames.length === 0 && this.session?.generation === this.generation) {
        this.session.hydrateNativeView(presentation.state, this.native.requestId, events);
        hydrated = true;
      }
    }
    this.pump();
    if (!hydrated) this.onChange();
  }

  // Ingest every observed frame before answering anything: a query may only run
  // against fully committed state, and STATE_SYNC is native's own gate.
  private pump(): void {
    if (this.disposed || !this.worker || !this.ready || !this.admitted || this.inFlight
        || this.receiving || this.completingSubmission || this.status === "failed")
      return;
    if (this.frames.length) {
      this.dispatch(this.frames.splice(0, FRAME_BATCH), null);
      return;
    }
    const desired = this.desired;
    if (!desired || this.native.generation !== this.generation || !this.native.active
        || this.native.failed || this.native.synchronizing
        || this.native.requestId !== desired.requestId)
      return;
    const key = this.key(this.native.revision, desired.requestId, desired.selection);
    if (key === this.resultKey || key === this.rejectedKey)
      return;
    if (this.session?.state.cardIdSpace !== this.registryCount) {
      this.fail("服务器卡牌目录与已加载规则不符；需要相符的规则套件", false);
      return;
    }
    this.status = "evaluating";
    this.error = "";
    this.dispatch([{ schema_version: 1, action: "query", generation: this.generation,
      revision: this.native.revision, request_id: desired.requestId,
      selection: { ...desired.selection } }],
      { key, revision: this.native.revision, requestId: desired.requestId });
  }

  private notifyDrained(): void {
    if (this.ready && this.admitted && this.idle() && this.status !== "failed"
        && this.session?.generation === this.generation)
      this.session.nativeStreamDrained();
  }

  private dispatch(ops: Record<string, unknown>[], query: Query | null,
                    submission: Submission | null = null): void {
    const id = ++this.sequence;
    this.inFlight = { query, submission, id };
    this.armTimeout(10000, "WASM 规则数据流超时；请重新连接");
    this.worker?.postMessage({ schema_version: 1, type: "stream",
      generation: this.generation, id, ops, event_cursor: this.eventCursor });
  }

  private armTimeout(milliseconds: number, message: string): void {
    this.clearTimeout();
    this.timer = setTimeout(() => this.fail(message), milliseconds);
  }

  private clearTimeout(): void {
    if (this.timer !== undefined)
      clearTimeout(this.timer);
    this.timer = undefined;
  }

  private fail(message: string, notify = true, reusable = false): void {
    const waiting = this.identityWait;
    if (this.cachedLoad && waiting) {
      // The pre-socket cached load is a shortcut; initialize() resumes on the cold
      // path. A content-stage failure leaves the Worker in its prepared state.
      this.identityWait = null;
      this.cachedLoad = false;
      this.clearTimeout();
      this.progress = null;
      if (reusable) {
        this.content = null;
        this.status = "prepared";
      } else {
        this.releaseWorker();
      }
      waiting.reject(new Error(message));
      return;
    }
    this.identityWait?.reject(new Error(message));
    this.identityWait = null;
    this.releaseWorker();
    this.status = "failed";
    this.error = rulesErrorMessage(message);
    if (this.session?.generation === this.generation)
      this.session.nativeStreamFailed(message);
    if (notify)
      this.onChange();
  }

  private releaseWorker(): void {
    this.inFlight?.submission?.reject(new Error("rules_reload_required"));
    this.completingSubmission?.reject(new Error("rules_reload_required"));
    this.completingSubmission = null;
    resetPackageAssets();
    this.prepareWait?.reject(new Error("rules_reload_required"));
    this.prepareWait = null;
    this.code = null;
    this.content = null;
    this.admitted = false;
    this.pendingTranslations = null;
    resetRulesTranslations();
    this.identityWait?.reject(new Error("rules_reload_required"));
    this.identityWait = null;
    this.identity = null;
    this.progress = null;
    this.clearTimeout();
    const old = this.worker;
    this.worker = null;
    this.ready = false;
    this.frames = [];
    this.native = UNBOUND;
    this.presentation = null;
    this.eventCursor = "0";
    this.actionModelKey = "";
    this.actionModelRevision = 0;
    this.desired = null;
    this.desiredKey = "";
    this.rejectedKey = "";
    this.inFlight = null;
    this.result = null;
    this.resultKey = "";
    if (old) {
      // Give an idle VM a chance to shut down; a stuck native call is bounded.
      const stop = setTimeout(() => old.terminate(), 250);
      old.addEventListener("message", (event) => {
        if (event.data?.type === "disposed") {
          clearTimeout(stop);
          old.terminate();
        }
      });
      try {
        old.postMessage({ schema_version: 1, type: "dispose", generation: this.generation });
      } catch {
        clearTimeout(stop);
        old.terminate();
      }
    }
  }

  dispose(): void {
    this.disposed = true;
    this.session?.setFrameSink(null);
    this.releaseWorker();
    this.status = "idle";
  }
}

function nativeStatus(value: unknown): NativeStatus {
  if (!isObject(value) || !Number.isSafeInteger(value.generation)
      || !Number.isSafeInteger(value.revision) || typeof value.request_id !== "string"
      || typeof value.active !== "boolean" || typeof value.synchronizing !== "boolean"
      || typeof value.failed !== "boolean")
    throw new Error("WASM 规则数据流状态格式错误");
  return { generation: asNumber(value.generation), revision: asNumber(value.revision),
    requestId: asString(value.request_id), active: value.active,
    synchronizing: value.synchronizing, failed: value.failed };
}

function isSkill(skill: unknown): boolean {
  return isObject(skill) && typeof skill.name === "string"
    && Number.isSafeInteger(skill.instance_id) && typeof skill.available === "boolean"
    && typeof skill.status === "string" && typeof skill.v2 === "boolean"
    && typeof skill.invalid === "boolean" && typeof skill.response_or_use === "boolean"
    && typeof skill.usage_scope === "string" && typeof skill.expand_pile === "string"
    && Number.isSafeInteger(skill.subcard_min) && Number.isSafeInteger(skill.subcard_max)
    && Number.isSafeInteger(skill.usage_used);
}

export function isRulesEvaluation(value: unknown): value is RulesEvaluation {
  if (!isObject(value) || value.schema_version !== 1 || typeof value.known !== "boolean"
      || typeof value.can_confirm !== "boolean" || typeof value.reason !== "string"
      || typeof value.card_text !== "string" || !Array.isArray(value.selectable_cards)
      || !value.selectable_cards.every((id) => Number.isSafeInteger(id) && Number(id) >= 0)
      || !isObject(value.card_zones)
      || !Object.values(value.card_zones).every((zone) => typeof zone === "string")
      || !Number.isSafeInteger(value.selection_min) || !Number.isSafeInteger(value.selection_max)
      || !isObject(value.interaction)
      || !Array.isArray(value.declarations) || !value.declarations.every((name) => typeof name === "string")
      || !isObject(value.declaration_dialog)
      || !Array.isArray(value.skills) || !value.skills.every(isSkill) || !isObject(value.next_targets)
      || !Array.isArray(value.next_targets.candidates)
      || !value.next_targets.candidates.every((name) => typeof name === "string")
      || !isObject(value.next_targets.max_votes)
      || !Object.values(value.next_targets.max_votes).every((votes) => Number.isSafeInteger(votes)
        && Number(votes) >= 0))
    return false;
  return value.wire === null || (isObject(value.wire) && Number.isSafeInteger(value.wire.command)
    && typeof value.wire.reply_to === "string" && isObject(value.wire.payload));
}
