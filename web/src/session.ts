/// <reference types="vite/client" />
import {
  asBool,
  asNumber,
  asString,
  asStringList,
  Command,
  SELF_REFERENCE,
  decodeMessage,
  encodeMessage,
  isObject,
  nextId,
  type JsonObject,
  type ProtocolMessage
} from "./protocol";
import { isRulesIdentity, rulesCompatibilityError, rulesErrorMessage } from "./rules-identity";
import { ClientGameState, type PresentationEvent } from "./state";
import { autoTableBgUrl, imagePathToUrl, isLightbox, lightboxBackgroundUrl } from "./backdrop";
import { playNotificationAudio } from "./audio";

const env = import.meta.env;
function firebaseConfig(hello: JsonObject = {}) {
  const field = (override: string | undefined, key: string) =>
    override?.trim() || (typeof hello[key] === "string" ? hello[key].trim() : "");
  const apiKey = field(env?.VITE_FIREBASE_API_KEY, "firebase_api_key");
  const project = field(env?.VITE_FIREBASE_PROJECT_ID, "firebase_project_id");
  const domain = field(env?.VITE_FIREBASE_AUTH_DOMAIN, "firebase_auth_domain");
  const googleClient = field(env?.VITE_FIREBASE_GOOGLE_CLIENT_ID, "firebase_google_client_id");
  const enabled = env?.VITE_FIREBASE_AUTH_ENABLED !== "false" && !!apiKey && !!project && !!domain;
  return { apiKey, project, domain, googleClient, enabled };
}

export type FirebaseConfig = ReturnType<typeof firebaseConfig>;

function safeServer(address: string): boolean {
  try {
    const url = new URL(address);
    return url.protocol === "wss:" || (url.protocol === "ws:"
      && ["localhost", "127.0.0.1", "[::1]"].includes(url.hostname));
  } catch {
    return false;
  }
}

interface Credentials {
  apiKey: string;
  server: string;
  id: string;
  refresh: string;
  renewAt: number;
}

// A page-local identity. No SDK persistence, storage, or auth cookies.
let credentials: Credentials | undefined;
let renewal: Promise<void> | undefined;
let timer: number | undefined;
let pending: AbortController | undefined;

function logout(): void {
  credentials = undefined;
  window.clearTimeout(timer);
  pending?.abort();
  pending = undefined;
  renewal = undefined;
}

interface GoogleOAuth {
  initTokenClient(config: {
    client_id: string;
    scope: string;
    include_granted_scopes: boolean;
    callback: (result: { access_token?: string; error?: string }) => void;
    error_callback: () => void;
  }): { requestAccessToken(): void };
}

function googleOAuth(): GoogleOAuth | undefined {
  return (window as Window & { google?: { accounts?: { oauth2?: GoogleOAuth } } }).google?.accounts?.oauth2;
}

async function exchange(server: string, apiKey: string, body: string | URLSearchParams,
                        method: "signInWithPassword" | "signUp" | "signInWithIdp" = "signInWithPassword"): Promise<void> {
  const refreshing = typeof body !== "string";
  const endpoint = refreshing ? "https://securetoken.googleapis.com/v1/token"
    : "https://identitytoolkit.googleapis.com/v1/accounts:" + method;
  const controller = new AbortController();
  pending = controller;
  const timeout = window.setTimeout(() => controller.abort(), 12000);
  try {
    const response = await fetch(endpoint + "?key=" + encodeURIComponent(apiKey), {
      method: "POST", credentials: "omit", cache: "no-store", redirect: "error",
      signal: controller.signal, referrerPolicy: "no-referrer",
      headers: refreshing ? {} : { "Content-Type": "application/json" }, body
    });
    if (!response.ok) throw new Error();
    const data = await response.json();
    const id = refreshing ? data.id_token : data.idToken;
    const refresh = refreshing ? data.refresh_token : data.refreshToken;
    const seconds = Number(refreshing ? data.expires_in : data.expiresIn);
    if (controller.signal.aborted || typeof id !== "string" || !id
        || typeof refresh !== "string" || !refresh
        || !Number.isInteger(seconds) || seconds < 1 || seconds > 86400)
      throw new Error();
    const delay = seconds * 1000 - Math.min(60000, seconds * 100);
    const current = credentials = { server, apiKey, id, refresh, renewAt: Date.now() + delay };
    window.clearTimeout(timer);
    timer = window.setTimeout(() => {
      if (credentials === current) void renew(current).catch(() => { /* retry on signup */ });
    }, delay);
  } catch {
    throw new Error(refreshing ? "登录已失效，请重新登录。"
      : method === "signInWithIdp" ? "Google 登录失败，请重试。"
      : method === "signUp" ? "注册失败，请检查邮箱、密码和网络。" : "登录失败，请检查邮箱、密码和网络。");
  } finally {
    window.clearTimeout(timeout);
    if (pending === controller) pending = undefined;
  }
}

function renew(current: Credentials): Promise<void> {
  if (!renewal) {
    const request = exchange(current.server, current.apiKey, new URLSearchParams({
      grant_type: "refresh_token", refresh_token: current.refresh
    })).finally(() => {
      if (renewal === request) renewal = undefined;
    });
    renewal = request;
  }
  return renewal;
}

export const firebaseLogin = {
  logout,
  signedIn: (server?: string) => !!credentials && (!server || credentials.server === server),
  async login(server: string, email: string, password: string, config: FirebaseConfig, register: boolean): Promise<void> {
    logout();
    if (!config.enabled || !window.isSecureContext || !safeServer(server))
      throw new Error("请使用 HTTPS 页面和 WSS 服务器，或在本机登录。");
    await exchange(server, config.apiKey, JSON.stringify({ email, password, returnSecureToken: true }),
      register ? "signUp" : "signInWithPassword");
  },
  prepareGoogle(config: FirebaseConfig, ready: () => void, failed: () => void): void {
    if (!config.enabled || !config.googleClient || !window.isSecureContext) return failed();
    if (googleOAuth()) return ready();
    const script = document.createElement("script");
    script.src = "https://accounts.google.com/gsi/client";
    script.onload = () => googleOAuth() ? ready() : failed();
    script.onerror = failed;
    document.head.append(script);
  },
  async google(server: string, config: FirebaseConfig): Promise<void> {
    logout();
    const oauth = googleOAuth();
    if (!window.isSecureContext || !safeServer(server) || !config.enabled || !config.googleClient || !oauth)
      throw new Error("Google 登录不可用。");
    const controller = pending = new AbortController();
    const timeout = window.setTimeout(() => controller.abort(), 120000);
    let token: string;
    try {
      token = await new Promise<string>((resolve, reject) => {
        controller.signal.onabort = () => reject();
        oauth.initTokenClient({
          client_id: config.googleClient, scope: "openid email profile", include_granted_scopes: false,
          callback: result => result.access_token && !result.error ? resolve(result.access_token) : reject(),
          error_callback: () => reject()
        }).requestAccessToken();
      });
      if (controller.signal.aborted) throw new Error();
    } catch {
      throw new Error("Google 登录取消、超时或失败。");
    } finally {
      window.clearTimeout(timeout);
      if (pending === controller) pending = undefined;
    }
    await exchange(server, config.apiKey, JSON.stringify({
      requestUri: window.location.origin + "/",
      postBody: new URLSearchParams({ providerId: "google.com", access_token: token }).toString(),
      returnSecureToken: true
    }), "signInWithIdp");
  },
  async token(server: string): Promise<string> {
    if (credentials?.server !== server)
      throw new Error("服务器已更改，请重新登录。");
    if (Date.now() >= credentials.renewAt || renewal) await renew(credentials);
    if (credentials?.server !== server) throw new Error("请重新登录。");
    return credentials.id;
  }
};

export type SessionPhase =
  | "idle"
  | "connecting"
  | "hello"
  | "signup"
  | "setup"
  | "active"
  | "finished"
  | "failed";

export type FirebaseLoginResult = { firebaseIdToken: string } | { useFirebaseLogin: true };

export interface SessionOptions {
  wsUrl: string;
  firebaseIdToken?: string;
  useFirebaseLogin?: boolean;
  promptFirebaseLogin?: (server: string, config: FirebaseConfig) => Promise<FirebaseLoginResult | null>;
  screenName: string;
  avatar: string;
  reconnect: boolean;
  roomId?: number;
  local?: boolean;
  transportFactory?: () => SessionTransport;
}

// Both transports carry the same Protocol V2 frames and native rules ingress.
export interface SessionTransport {
  readonly readyState: number;
  send(frame: string): void;
  close(): void;
  addEventListener(type: "message", listener: (event: MessageEvent) => void): void;
  addEventListener(type: "error" | "close", listener: () => void): void;
}

export interface ActiveInteraction {
  command: number;
  messageId: string;
  payload: JsonObject;
}

type Listener = () => void;

// The native rules runtime observes exact transport bytes in arrival order.
export type FrameSink = (generation: number, outgoing: boolean, frame: string) => void;

// A rules provider's answer to a Hello whose content is not loaded yet: the session
// drops that socket, awaits load() with none open, and connects once more.
export class RulesReopen {
  constructor(readonly load: () => Promise<void>) {}
}

export type RulesProvider = (session: LiveSession, hello?: JsonObject) => Promise<JsonObject | RulesReopen | null>;

export class LiveSession {
  readonly state = new ClientGameState();
  generation = 0;
  phase: SessionPhase = "idle";
  error = "";
  interaction: ActiveInteraction | null = null;
  interactionError = "";
  private socket: SessionTransport | null = null;
  private local = false;
  private outgoing = { value: 0n };
  private lastIncoming = 0n;
  private signupId = "";
  private syncActive = false;
  private syncId = "";
  private listeners = new Set<Listener>();
  private transportClosed = false;
  private nativeCaughtUp = true;
  private sending = false;
  private drainingTransport = false;
  private deferredTransport: (() => void)[] = [];
  private submitting: ActiveInteraction | null = null;
  private tableBackground: string | null = null;
  private rulesBundle: JsonObject | null = null;
  private rulesProvider: RulesProvider | null = null;
  private reopened = false;
  private legacyHello = false;
  private startedAt = 0;
  private frameSink: FrameSink | null = null;
  private focusDeadline: number | null = null;
  private focusCommand = Command.MOVE_FOCUS as number;
  private interactionDeadline: number | null = null;
  private nativeSubmitter: ((requestId: string, intent: JsonObject) => Promise<JsonObject>) | null = null;

  /** Display hint only; the native ClientCore owns request expiry. */
  remainingInteractionMs(): number | null {
    return this.interaction && this.interactionDeadline !== null
      ? Math.max(0, this.interactionDeadline - performance.now()) : null;
  }

  private clearInteraction(): void {
    this.interactionDeadline = null;
    this.interaction = null;
    this.interactionError = "";
  }

  setFrameSink(sink: FrameSink | null): void {
    this.frameSink = sink;
  }

  setRulesProvider(provider: RulesProvider): void {
    this.rulesProvider = provider;
  }

  setNativeSubmitter(submitter: ((requestId: string, intent: JsonObject) => Promise<JsonObject>) | null): void {
    this.nativeSubmitter = submitter;
  }

  hydrateNativeView(view: JsonObject, requestId?: string, events?: readonly PresentationEvent[]): void {
    // The controller only publishes a snapshot after all observed frames have
    // drained. A raw end marker never commits a second, browser-owned snapshot.
    if (this.syncId) return;
    const wsUrl = this.state.connectionValue("ws_url");
    this.state.hydrateNativeView(view);
    // Publish native text together with its committed view before notifying
    // either the ordinary battle log or the accessible snapshot presenter.
    if (events !== undefined) this.state.presentationEvents = structuredClone([...events]);
    if (wsUrl !== undefined) this.state.setConnectionValue("ws_url", wsUrl);
    this.state.setGameValue("table_bg", this.tableBackground ?? autoTableBgUrl(this.state));
    this.state.setGameValue("table_bg_locked", this.tableBackground !== null);
    this.syncActive = false;
    if (requestId !== undefined && this.interaction?.messageId !== requestId)
      this.clearInteraction();
    if (asBool(this.state.gameValue("game_over"))) {
      this.focusDeadline = null;
      this.clearInteraction();
      this.phase = "finished";
      this.error = "";
    }
    this.notify();
  }

  nativeStreamDrained(): void {
    this.nativeCaughtUp = true;
    if (this.transportClosed && this.phase !== "finished" && this.phase !== "failed") {
      this.phase = "failed";
      this.error = this.error || "连接已关闭";
      this.clearInteraction();
      this.notify();
    }
  }

  nativeStreamFailed(detail: string): void {
    if (this.phase !== "finished") this.fail(detail);
  }

  private observeFrame(outgoing: boolean, frame: string): void {
    this.nativeCaughtUp = this.frameSink === null;
    this.frameSink?.(this.generation, outgoing, frame);
  }

  private deliverTransport(deliver: () => void): void {
    // Local transports can synchronously answer send(). Observe the successful
    // outgoing frame first, then let those replies enter the same native queue.
    this.deferredTransport.push(deliver);
    this.flushTransport();
  }

  private flushTransport(): void {
    if (this.sending || this.drainingTransport) return;
    this.drainingTransport = true;
    try {
      // A handler can send again. Append its synchronous replies behind all
      // already-received events rather than recursively reordering the queue.
      while (this.deferredTransport.length) this.deferredTransport.shift()!();
    } finally {
      this.drainingTransport = false;
    }
  }

  private transportEnded(socket: SessionTransport, detail: string): void {
    if (this.socket !== socket) return;
    this.socket = null;
    this.transportClosed = true;
    if (this.phase !== "finished") this.error = this.error || detail;
    // Do not advance generation: the last GAME_OVER may still be in the Worker.
    if (this.nativeCaughtUp) this.nativeStreamDrained();
    this.notify();
  }

  get synchronizing(): boolean { return this.syncActive; }
  get isLocal(): boolean { return this.local; }
  /** True once this connect() has reopened its socket to load rules content. */
  get contentReopened(): boolean { return this.reopened; }
  /** performance.now() of the latest connect(). */
  get connectStartedAt(): number { return this.startedAt; }

  onChange(listener: Listener): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  private notify(): void {
    for (const listener of this.listeners)
      listener();
  }

  // Everything scoped to one transport. A content reopen keeps the generation and
  // the connection values; connect() resets those separately.
  private resetSocketState(): void {
    this.outgoing = { value: 0n };
    this.lastIncoming = 0n;
    this.signupId = "";
    this.syncActive = false;
    this.syncId = "";
    this.transportClosed = false;
    this.nativeCaughtUp = true;
    this.deferredTransport = [];
    this.submitting = null;
    this.focusDeadline = null;
    this.phase = "connecting";
    this.error = "";
    this.clearInteraction();
  }

  connect(options: SessionOptions): void {
    this.disconnect();
    this.local = options.local === true;
    this.reopened = false;
    this.startedAt = performance.now();
    this.resetSocketState();
    this.tableBackground = null;
    this.state.reset();
    this.state.setConnectionValue("ws_url", options.wsUrl);
    this.state.setConnectionValue("screen_name", options.screenName);
    this.rulesBundle = null;
    this.notify();
    const generation = this.generation;
    // Prepare code and optionally warm the last successful content before connecting.
    void Promise.resolve().then(() => {
      if (generation !== this.generation) return null;
      if (!this.rulesProvider) throw new Error("rules_reload_required");
      return this.rulesProvider(this);
    }).then(identity => {
      if (generation !== this.generation) return;
      if (identity !== null && !isRulesIdentity(identity)) throw new Error("rules_identity_invalid");
      this.rulesBundle = identity;
      if ((options.firebaseIdToken || options.useFirebaseLogin) && !safeServer(options.wsUrl))
        throw new Error("Firebase 登录需要 WSS 或本机服务器。");
      this.openSocket(options);
    }).catch(error => {
      if (generation === this.generation)
        this.fail(error instanceof Error ? error.message : String(error));
    });
  }

  private promptLogin(options: SessionOptions, hello?: JsonObject): void {
    if (!safeServer(options.wsUrl)) throw new Error("Firebase 登录需要 WSS 或本机服务器。");
    if (!options.promptFirebaseLogin) throw new Error("服务器要求 Firebase 登录。");
    // Give the player unlimited input time. A fresh generation also resets
    // native rules ingress so the probe Hello cannot reach the new session.
    this.disconnect();
    const generation = this.generation;
    this.phase = "connecting";
    this.notify();
    void options.promptFirebaseLogin(options.wsUrl, firebaseConfig(hello)).then(result => {
      if (this.generation !== generation) return;
      if (!result) throw new Error("已取消登录。");
      this.connect({ ...options, ...result, promptFirebaseLogin: undefined });
    }).catch(error => {
      if (this.generation === generation) this.fail((error as Error).message);
    });
  }

  private openSocket(options: SessionOptions): void {
    const socket: SessionTransport = options.transportFactory?.() ?? new WebSocket(options.wsUrl);
    this.socket = socket;
    socket.addEventListener("message", (event) => this.deliverTransport(() => {
      if (this.socket !== socket)
        return;
      if (typeof event.data !== "string") {
        this.fail("binary frames are rejected");
        return;
      }
      // Deliver the exact bytes before this reducer forms any opinion of them.
      this.observeFrame(false, event.data);
      try {
        this.handle(decodeMessage(event.data), options);
      } catch (error) {
        this.fail(error instanceof Error ? error.message : String(error));
      }
    }));
    socket.addEventListener("error", () => this.deliverTransport(() => {
      this.transportEnded(socket, this.local ? "单机对局执行失败" : "WebSocket 连接失败");
      socket.close();
    }));
    socket.addEventListener("close", () => this.deliverTransport(() => {
      this.transportEnded(socket, "连接已关闭");
    }));
    this.notify();
  }

  // The server's signup window starts at Hello, so content loads with no socket open
  // and only the second Hello signs up. The generation stays: the rules Worker is
  // bound to it. Detaching first makes the old socket's close/error events stale.
  private async reopenSocket(options: SessionOptions, generation: number, reopen: RulesReopen): Promise<void> {
    if (this.reopened) throw new Error("rules_reload_required");
    this.reopened = true;
    const socket = this.socket;
    this.socket = null;
    socket?.close();
    this.resetSocketState();
    this.notify();
    await reopen.load();
    if (generation === this.generation && this.phase === "connecting" && !this.socket)
      this.openSocket(options);
  }

  disconnect(): void {
    const socket = this.socket;
    this.socket = null;
    socket?.close();
    this.syncActive = false;
    this.syncId = "";
    this.transportClosed = false;
    this.nativeCaughtUp = true;
    this.deferredTransport = [];
    this.submitting = null;
    ++this.generation;
    this.focusDeadline = null;
    this.clearInteraction();
  }

  sendControl(command: number, payload: JsonObject): void {
    if (this.phase === "finished")
      throw new Error("对局已结束");
    this.send({
      v: 2,
      type: "notification",
      source: "client",
      destination: "room",
      message_id: nextId(this.outgoing),
      command,
      payload
    });
  }

  sendReply(command: number, replyTo: string, payload: JsonObject): void {
    // DOM handlers and Worker previews can outlive a request or STATE_SYNC.
    if (this.phase !== "active" || this.syncActive || !this.interaction
        || this.interaction.command !== command || this.interaction.messageId !== replyTo)
      throw new Error("询问已更新，请重新选择");
    if (this.submitting) throw new Error("native_submission_pending");
    if (this.nativeSubmitter) {
      const generation = this.generation;
      const intent = payload;
      const interaction = this.interaction;
      this.submitting = interaction;
      void this.nativeSubmitter(replyTo, intent).then(wire => {
        if (generation !== this.generation || this.interaction !== interaction
            || this.phase !== "active" || this.syncActive)
          throw new Error("询问已更新，请重新选择");
        if (!wire || wire.type !== "reply" || !Number.isSafeInteger(wire.command)
            || wire.reply_to !== replyTo || wire.has_payload !== true
            || !isObject(wire.payload)) throw new Error("native_reply_invalid");
        this.send({ v: 2, type: "reply", source: "client", destination: "room",
          message_id: nextId(this.outgoing), reply_to: wire.reply_to,
          command: wire.command as number, payload: wire.payload });
        if (this.interaction === interaction) this.clearInteraction();
        this.notify();
      }).catch(error => {
        if (generation === this.generation && this.interaction === interaction) {
          this.interactionError = error instanceof Error ? error.message : String(error);
          this.notify();
        }
      }).finally(() => {
        if (this.submitting === interaction) this.submitting = null;
      });
      return;
    }
    throw new Error("native_submitter_unavailable");
  }

  setReady(ready: boolean): void {
    this.sendControl(Command.READY, { schema_version: 1, ready });
  }

  addRobots(): void {
    this.sendControl(Command.ADD_ROBOT, {
      schema_version: 1,
      fill_remaining: true,
      count: 0
    });
  }

  chat(text: string): void {
    this.sendControl(Command.SPEAK, { schema_version: 1, text });
  }

  trust(trusted: boolean): void {
    this.sendControl(Command.TRUST, { schema_version: 1, trusted });
  }

  preshowSkill(skillName: string, preshowed: boolean): void {
    // Match Client::requestSkillPreshow; the server owns skill eligibility.
    this.sendControl(Command.PRESHOW, {
      schema_version: 1,
      skill_name: skillName,
      preshowed
    });
  }

  surrender(): void {
    this.sendControl(Command.SURRENDER, { schema_version: 1, requested: true });
  }

  private send(message: ProtocolMessage): void {
    if (!this.socket || this.socket.readyState !== WebSocket.OPEN)
      throw new Error("WebSocket is not open");
    const frame = encodeMessage(message);
    this.sending = true;
    try {
      this.socket.send(frame);
      if (message.command === Command.SIGNUP && message.payload.firebase_id_token) {
        delete message.payload.firebase_id_token;
        this.observeFrame(true, encodeMessage(message));
      } else {
        this.observeFrame(true, frame);
      }
    } finally {
      this.sending = false;
      this.flushTransport();
    }
  }

  private fail(detail: string): void {
    // Keep the wire/runtime reason available when the UI groups compatibility errors.
    console.warn("Web session failed:", detail);
    this.phase = "failed";
    this.error = rulesErrorMessage(detail);
    this.disconnect();
    this.notify();
  }

  private handle(message: ProtocolMessage, options: SessionOptions): void {
    const incoming = BigInt(message.message_id);
    if (incoming <= this.lastIncoming)
      throw new Error("message_id must increase");

    if (message.command === Command.WARN && message.type === "notification")
      throw new Error(asString(message.payload.code) || asString(message.payload.message));

    if (this.phase === "connecting") {
      if (message.command !== Command.CHECK_VERSION
          || message.type !== "notification"
          || message.source !== "lobby")
        throw new Error("first frame must be SERVER_HELLO");
      this.lastIncoming = incoming;
      const required = message.payload.firebase_auth_required;
      if (required !== undefined && typeof required !== "boolean")
        throw new Error("invalid firebase_auth_required");
      this.legacyHello = required === undefined;
      if (required && !options.firebaseIdToken && !options.useFirebaseLogin)
        return this.promptLogin(options, message.payload);
      this.phase = "hello";
      this.state.setCardIdSpace(asNumber(message.payload.card_count));
      const generation = this.generation;
      void Promise.resolve().then(() => {
        if (generation !== this.generation || this.phase !== "hello") return null;
        if (!this.rulesProvider) throw new Error("rules_reload_required");
        return this.rulesProvider(this, message.payload);
      }).then(async identity => {
        if (generation !== this.generation || this.phase !== "hello") return;
        if (identity instanceof RulesReopen) return this.reopenSocket(options, generation, identity);
        const compatibility = rulesCompatibilityError(message.payload.rules_bundle, identity);
        if (compatibility) throw new Error(compatibility);
        this.rulesBundle = identity;
        const signup: JsonObject = {
          schema_version: 2,
          reconnect_requested: options.reconnect,
          screen_name: options.screenName,
          avatar: options.avatar,
          rules_bundle: identity
        };
        if (required !== false && options.useFirebaseLogin) {
          signup.firebase_id_token = await firebaseLogin.token(options.wsUrl);
          if (generation !== this.generation || this.phase !== "hello") return;
        } else if (required !== false && options.firebaseIdToken) {
          signup.firebase_id_token = options.firebaseIdToken;
          delete options.firebaseIdToken;
        }
        if (options.roomId !== undefined)
          signup.room_id = options.roomId;
        this.signupId = nextId(this.outgoing);
        this.phase = "signup";
        this.send({
          v: 2,
          type: "request",
          source: "client",
          destination: "lobby",
          message_id: this.signupId,
          command: Command.SIGNUP,
          payload: signup
        });
        this.notify();
      }).catch(error => {
        if (generation === this.generation)
          this.fail(error instanceof Error ? error.message : String(error));
      });
      return;
    }

    if (this.phase === "hello")
      throw new Error("unexpected frame before rules negotiation completed");

    if (this.phase === "signup") {
      if (message.command !== Command.SIGNUP || message.type !== "reply"
          || message.reply_to !== this.signupId)
        throw new Error("expected correlated SIGNUP reply");
      this.lastIncoming = incoming;
      if (!asBool(message.payload.accepted)) {
        const code = asString(message.payload.error_code);
        if (this.legacyHello && code === "firebase_token_required" && !options.useFirebaseLogin
            && options.promptFirebaseLogin)
          return this.promptLogin(options);
        if (code === "firebase_subject_mismatch") throw new Error("请使用原账号重新连接。");
        if (code.startsWith("firebase_")) throw new Error("服务器未能验证登录凭证，请重新登录或联系管理员。");
        throw new Error(code || asString(message.payload.message));
      }
      this.state.setSelfName(asString(message.payload.player_id));
      this.state.setConnectionValue("reconnected", asBool(message.payload.reconnected));
      this.state.setConnectionValue("room_id", asNumber(message.payload.room_id));
      this.phase = "setup";
      this.notify();
      return;
    }

    if (this.phase === "setup") {
      if (message.command !== Command.SETUP || message.type !== "notification")
        throw new Error("expected SETUP");
      this.lastIncoming = incoming;
      this.state.setup = message.payload;
      this.phase = "active";
      this.send({
        v: 2,
        type: "notification",
        source: "client",
        destination: "room",
        message_id: nextId(this.outgoing),
        command: Command.READY,
        payload: { schema_version: 1, ready: true }
      });
      this.notify();
      return;
    }

    this.lastIncoming = incoming;
    // Command results (e.g. delay-test ack) share the command id but carry
    // CommandResultPayload, not NetworkDelayPayload. Echo only the probe.
    if (message.type === "reply") {
      this.notify();
      return;
    }

    if (message.command === Command.NETWORK_DELAY_TEST
        && message.type === "notification"
        && isObject(message.payload)) {
      const nonce = asString(message.payload.nonce)
        || (typeof message.payload.nonce === "number" ? String(message.payload.nonce) : "");
      if (!nonce)
        throw new Error("NETWORK_DELAY_TEST nonce is missing");
      this.send({
        v: 2,
        type: "request",
        source: "client",
        destination: "room",
        message_id: nextId(this.outgoing),
        command: Command.NETWORK_DELAY_TEST,
        payload: { schema_version: 1, nonce }
      });
    }

    if (message.type === "request" && message.destination === "client") {
      if (this.phase === "finished")
        return;
      this.clearInteraction();
      this.interaction = {
        command: message.command,
        messageId: message.message_id,
        payload: message.payload
      };
      // MOVE_FOCUS precedes the request; consume its deadline only once.
      this.interactionDeadline = this.focusCommand === Command.MOVE_FOCUS || this.focusCommand === message.command
        ? this.focusDeadline : null;
      this.focusDeadline = null;
      this.notify();
      return;
    }

    if (message.command === Command.STATE_SYNC) {
      const phase = asString(message.payload.phase);
      const syncId = asString(message.payload.sync_id);
      if (phase === "begin") {
        if (this.syncId)
          throw new Error("state snapshot already active");
        this.syncActive = true;
        this.focusDeadline = null;
        this.clearInteraction();
        this.syncId = syncId;
        this.tableBackground = null;
      } else if (phase !== "end" || !this.syncId || syncId !== this.syncId) {
        throw new Error("STATE_SYNC end does not match begin");
      } else {
        // Keep synchronizing=true until the native committed view arrives.
        this.syncId = "";
      }
    }

    if (message.type === "notification") {
      // A STATE_SYNC replay restores the table silently, like the desktop "marshalling" flag.
      if (!this.syncActive)
        playNotificationAudio(message.command, message.payload, this.state);
      if (message.command === Command.GAME_START)
        this.tableBackground = null;
      if (message.command === Command.CHANGE_TABLE_BG) {
        const path = imagePathToUrl(asString(message.payload.path));
        if (path) this.tableBackground = path;
      }
      // Room::setUiElement: the SPA has no theme packs, so only the table slot applies.
      if (message.command === Command.SET_UI_THEME) {
        const kind = asString(message.payload.kind);
        if (kind === "reset" || (kind === "slot" && asString(message.payload.id) === "table-bg"))
          this.tableBackground = kind === "reset" ? null : imagePathToUrl(asString(message.payload.value)) || null;
      }
      if (message.command === Command.ANIMATE && isLightbox(asNumber(message.payload.animation))) {
        const path = lightboxBackgroundUrl(asString(message.payload.first_argument));
        if (path !== undefined) this.tableBackground = path;
      }
      // Native ingress is the sole gameplay reducer. The shell only keeps
      // transport focus/deadline state until its native projection arrives.
      if (message.command === Command.MOVE_FOCUS && !this.syncActive) {
        this.focusDeadline = null;
        this.focusCommand = asNumber(message.payload.command, Command.MOVE_FOCUS);
        if (asStringList(message.payload.player_names)
            .some(name => name === this.state.selfName || name === SELF_REFERENCE)) {
          const countdown = message.payload.countdown;
          // Countdown::USE_SPECIFIED carries milliseconds; zero maximum is unlimited.
          // NO_LIMIT and unresolved USE_DEFAULT must not invent a local timeout.
          if (isObject(countdown) && countdown.type === 1
              && Number.isSafeInteger(countdown.maximum) && Number(countdown.maximum) > 0
              && Number.isSafeInteger(countdown.current) && Number(countdown.current) >= 0)
            this.focusDeadline = performance.now()
              + Math.max(0, Number(countdown.maximum) - Number(countdown.current));
        }
      }
    }

    this.notify();
  }
}


let defaultWsPort = 9528;

/** A party host announces its WebSocket port; an explicit ?ws= still wins. */
export function setDefaultWsPort(port: number): void {
  defaultWsPort = port;
}

export function defaultWsUrl(search = window.location.search): string {
  const query = new URLSearchParams(search).get("ws");
  if (query)
    return query;
  const host = window.location.hostname || "127.0.0.1";
  return `ws://${host}:${defaultWsPort}`;
}

export function parseRoute(pathname = window.location.pathname): {
  roomId?: number;
  reconnect: boolean;
} {
  const match = pathname.match(/\/room\/(\d+)\/?$/);
  const reconnect = new URLSearchParams(window.location.search).get("reconnect") === "1";
  if (!match)
    return { reconnect };
  return { roomId: Number(match[1]), reconnect };
}

export function roomShareUrl(roomId: number): string {
  return `${window.location.origin}/room/${roomId}`;
}
