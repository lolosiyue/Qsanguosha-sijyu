import { assetImg, generalFaceUrls } from "./assets";
import { drawQr } from "./qr";
import { tr } from "./i18n";
import { asBool, asNumber, asString } from "./protocol";
import { defaultWsUrl, firebaseLogin, roomShareUrl } from "./session";
import { el } from "./ui-dom";
import type { UiBind } from "./ui-types";

const LOAD_STAGE_TEXT: Record<string, string> = {
  download: "下载规则",
  verify: "校验规则",
  compile: "编译规则引擎",
  fetch_content: "下载内容",
  install_content: "安装内容",
  verify_content: "核对内容",
  engine: "初始化规则引擎"
};

function stageText(stage: string): string {
  return LOAD_STAGE_TEXT[stage] ?? "加载规则";
}

export function connectProgressText({ session, rules }: UiBind): string {
  const progress = rules.progress;
  let text = "正在连接服务器";
  if (progress) {
    text = stageText(progress.stage) + (progress.note === "stored" ? "（本地）" : "");
    const { loaded = 0, total } = progress;
    if (total !== undefined && total > 0)
      text += progress.stage === "download" ? ` ${Math.min(100, Math.floor(loaded * 100 / total))}%` : ` ${loaded}/${total}`;
    else if (progress.stage === "download" && loaded > 0)
      text += ` ${(loaded / 1048576).toFixed(1)} MB`;
  }
  const elapsed = Math.max(0, Math.floor((performance.now() - session.connectStartedAt) / 1000));
  return `${text} · 已用 ${elapsed} 秒`;
}

function loginDialog(server: string, update: () => void): void {
  const dialog = el("dialog", { class: "firebase-login", "aria-label": "Firebase 登录" });
  const form = el("form", { class: "form" });
  const email = el("input", { type: "email", required: "", autocomplete: "username", autofocus: "" });
  const password = el("input", { type: "password", required: "", autocomplete: "off" });
  const error = el("div", { class: "error", role: "alert" });
  const submit = el("button", { type: "submit", class: "primary" }, ["登录"]);
  const cancel = el("button", { type: "button" }, ["取消"]);
  const cancelLogin = () => { firebaseLogin.logout(); dialog.close(); };
  cancel.onclick = cancelLogin;
  dialog.oncancel = cancelLogin;
  form.append(
    el("h2", {}, ["Firebase 登录"]),
    el("small", {}, [firebaseLogin.project + " · " + firebaseLogin.domain]),
    el("label", { class: "field" }, ["邮箱", email]),
    el("label", { class: "field" }, ["密码", password]),
    el("small", {}, ["登录凭证将发送至 " + server + "，请确认服务器可信。"]),
    error, submit, cancel
  );
  form.onsubmit = async event => {
    event.preventDefault();
    submit.disabled = true;
    error.textContent = "正在登录…";
    const attempt = firebaseLogin.login(server, email.value.trim(), password.value);
    password.value = "";
    try {
      await attempt;
      if (!dialog.open) return;
      update();
      dialog.close();
    } catch (reason) {
      error.textContent = (reason as Error).message;
      submit.disabled = false;
    }
  };
  dialog.onclose = () => {
    form.reset();
    dialog.remove();
  };
  dialog.append(form);
  document.body.append(dialog);
  dialog.showModal();
}

export function connectForm(bind: UiBind): HTMLElement {
  const { session, ui, route } = bind;
  const form = el("form", { class: "form connect-form", "aria-labelledby": "connect-heading" });
  const name = el("input", { id: "connect-name", "data-focus-key": "connect-name", value: ui.name, placeholder: "例如：赵云", autocomplete: "nickname" });
  const avatar = el("input", { id: "connect-avatar", "data-focus-key": "connect-avatar", value: ui.avatar, placeholder: "例如：caocao", autocomplete: "off" });
  const ws = el("input", { id: "connect-ws", "data-focus-key": "connect-ws", value: ui.ws, placeholder: "ws://host:9528", inputmode: "url", autocomplete: "url", "aria-describedby": "connect-ws-help" });
  const token = el("input", { type: "password", autocomplete: "off", placeholder: "选填，仅用于可信服务器" });
  ws.addEventListener("input", () => { token.value = ""; });
  const reconnect = el("input", { id: "connect-reconnect", "data-focus-key": "connect-reconnect", type: "checkbox" });
  reconnect.checked = ui.reconnect;
  name.addEventListener("input", () => { ui.name = name.value; });
  avatar.addEventListener("input", () => { ui.avatar = avatar.value; });
  ws.addEventListener("input", () => { ui.ws = ws.value; });
  reconnect.addEventListener("change", () => { ui.reconnect = reconnect.checked; });
  const submit = el("button", { class: "primary", type: "submit" }, [
    route.roomId === undefined ? "加入当前房间" : `加入房间 ${route.roomId}`
  ]);
  submit.disabled = session.phase === "connecting";
  form.append(
    el("h2", { id: "connect-heading" }, [route.roomId === undefined ? "连接至服务器" : `加入房间 ${route.roomId}`]),
    el("p", { class: "form-intro" }, ["保留你的昵称与头像，输入服务器地址即可开始。"]),
    el("label", { class: "field" }, ["昵称", name, el("small", {}, ["其他玩家会看见的名称。"])]),
    el("label", { class: "field" }, ["头像代号", avatar, el("small", {}, ["使用现有武将美术代号，例如 caocao。"])]),
    el("label", { class: "field" }, ["WebSocket 地址", ws, el("small", { id: "connect-ws-help" }, ["服务器提供的连接地址，通常以 ws:// 开头。"])]),
    el("label", { class: "field" }, ["Firebase ID token", token, el("small", {}, ["从运营者的登录页获取，仅限 WSS 或本机。"])]),
    el("label", { class: "check-field" }, [reconnect, "重新接回既有席位"]),
    submit
  );
  if (firebaseLogin.enabled) {
    const login = el("button", { type: "button" });
    const update = () => {
      token.value = "";
      token.disabled = firebaseLogin.signedIn();
      login.textContent = token.disabled ? "已登录 · 退出登录" : "使用 Firebase 登录";
    };
    const logout = () => { firebaseLogin.logout(); update(); };
    ws.addEventListener("input", logout);
    login.onclick = () => {
      if (firebaseLogin.signedIn()) logout();
      else loginDialog(ws.value.trim() || defaultWsUrl(), update);
    };
    update();
    token.closest("label")!.before(login);
  }
  if (session.phase === "connecting")
    form.append(el("p", { class: "status connect-progress" }, [connectProgressText(bind)]));
  if (session.error)
    form.append(el("p", { class: "error" }, [session.error]));
  // Where a failed load spent its time, readable on a phone without a console.
  if (session.phase === "failed" && bind.rules.timings.length)
    form.append(el("small", { class: "load-timings" }, [
      `加载耗时：${bind.rules.timings.map(({ stage, ms, note }) =>
        `${stageText(stage)}${note === "stored" ? "（本地）" : ""} ${ms} ms`).join(" · ")}`
    ]));
  form.addEventListener("submit", (event) => {
    event.preventDefault();
    ui.name = name.value.trim() || "web-player";
    ui.avatar = avatar.value.trim() || "caocao";
    ui.ws = ws.value.trim() || defaultWsUrl();
    ui.reconnect = reconnect.checked;
    localStorage.setItem("qsan-name", ui.name);
    localStorage.setItem("qsan-avatar", ui.avatar);
    session.connect({
      wsUrl: ui.ws,
      firebaseIdToken: token.value.trim(),
      useFirebaseLogin: firebaseLogin.signedIn(),
      screenName: ui.name,
      avatar: ui.avatar,
      reconnect: ui.reconnect,
      roomId: route.roomId
    });
    token.value = "";
  });
  return form;
}

export function sharePanel(bind: UiBind, compact = false): HTMLElement {
  const roomId = asNumber(bind.session.state.connectionValue("room_id"), -1);
  const box = el("div", { class: compact ? "share share-mini" : "share" });
  if (roomId < 0 || bind.session.phase !== "active")
    return box;
  const url = roomShareUrl(roomId);
  const copy = el("button", {}, [compact ? "复制网址" : "复制链接"]);
  // Plain-HTTP LAN origins have no Clipboard API: show and select the address instead.
  const selectUrl = () => {
    let text = box.querySelector("code");
    if (!text) {
      text = el("code", {}, [url]);
      box.append(text);
    }
    const range = document.createRange();
    range.selectNodeContents(text);
    window.getSelection()?.removeAllRanges();
    window.getSelection()?.addRange(range);
    copy.textContent = "请手动复制";
  };
  copy.addEventListener("click", () => {
    const clipboard = navigator.clipboard;
    if (!clipboard || typeof clipboard.writeText !== "function") {
      selectUrl();
      return;
    }
    void clipboard.writeText(url).then(() => { copy.textContent = "已复制"; }, selectUrl);
  });
  const canvas = el("canvas");
  try {
    drawQr(canvas, url, compact ? 64 : 180);
  } catch {
    canvas.replaceWith(el("p", { class: "status" }, ["QR 无法编码"]));
  }
  if (compact)
    box.append(canvas, copy);
  else
    box.append(el("code", {}, [url]), copy, canvas);
  return box;
}

export function waitingRoom(bind: UiBind): HTMLElement {
  const { session } = bind;
  bind.ui.presentation ??= {};
  const root = el("section", { class: "wait-panel", "aria-labelledby": "waiting-heading" });
  const roomId = asNumber(session.state.connectionValue("room_id"), -1);
  const mode = asString(session.state.connectionValue("mode")) || asString(session.state.setup.mode) || "一般房";
  const count = session.state.playerNames.length;
  root.append(el("div", { class: "section-heading" }, [
    el("div", {}, [el("h2", { id: "waiting-heading" }, ["等待房"]), el("p", { class: "status" }, [`${mode} · ${count} 位玩家${roomId >= 0 ? ` · 房号 ${roomId}` : ""}`])]),
    el("span", { class: "phase-badge" }, [session.phase === "active" ? "已连接" : "准备中"])
  ]));
  const roster = el("div", { class: "waiting-roster", role: "list", "aria-label": "房内玩家" });
  for (const name of session.state.playerNames) {
    const player = session.state.player(name);
    const avatar = asString(player?.avatar);
    const hasReadyState = player ? Object.prototype.hasOwnProperty.call(player, "ready") : false;
    const readyState = hasReadyState ? asBool(player?.ready) : false;
    const stateText = hasReadyState ? (readyState ? "已准备" : "等待准备") : "状态未提供";
    const row = el("article", { class: `waiting-player${readyState ? " is-ready" : ""}`, role: "listitem" });
    if (avatar)
      row.append(assetImg(generalFaceUrls(avatar), "", "portrait"));
    row.append(el("div", { class: "waiting-player-copy" }, [
      el("strong", {}, [asString(player?.screen_name, name)]),
      el("span", { class: "status" }, [`${tr(avatar)} · ${stateText}`])
    ]));
    roster.append(row);
  }
  root.append(roster);
  const ready = el("button", { class: "primary" }, ["准备"]);
  ready.addEventListener("click", () => session.setReady(true));
  const robots = el("button", {}, ["加满机器人"]);
  robots.addEventListener("click", () => session.addRobots());
  const canAct = session.phase === "active";
  ready.disabled = !canAct;
  robots.disabled = !canAct;
  const chat = el("input", { id: "waiting-chat", "data-focus-key": "waiting-chat", value: bind.ui.presentation?.chatDraft || "", placeholder: "输入房内消息", autocomplete: "off", "aria-label": "房内聊天消息" });
  chat.addEventListener("input", () => { if (bind.ui.presentation) bind.ui.presentation.chatDraft = chat.value; });
  const send = el("button", { type: "button" }, ["发送"]);
  send.disabled = !canAct;
  chat.disabled = !canAct;
  send.addEventListener("click", () => {
    if (canAct && chat.value.trim()) {
      const message = chat.value.trim();
      if (bind.ui.presentation) bind.ui.presentation.chatDraft = "";
      chat.value = "";
      session.chat(message);
    }
  });
  const chatForm = el("form", { class: "waiting-chat" });
  chatForm.addEventListener("submit", (event) => { event.preventDefault(); send.click(); });
  chatForm.append(el("label", { for: "waiting-chat" }, ["房内聊天"]), chat, send);
  root.append(el("div", { class: "waiting-actions" }, [ready, robots]), chatForm);
  return root;
}
