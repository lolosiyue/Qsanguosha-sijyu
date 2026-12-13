import { applySceneBackground, lobbyBackgroundUrl } from "./backdrop";
import type { PartyInfo } from "./party";
import { drawQr } from "./qr";
import { el } from "./ui-dom";

// The party host's own screen: how phones find this machine. It never connects to a game.
export function renderHostPage(party: PartyInfo | null): void {
  applySceneBackground(lobbyBackgroundUrl());
  const panel = el("section", { class: "form host-panel", "aria-labelledby": "host-heading" }, [
    el("p", { class: "eyebrow" }, ["QSANGUOSHA · PARTY"]),
    el("h2", { id: "host-heading" }, ["扫码加入"])
  ]);
  document.getElementById("app")?.replaceChildren(el("div", { class: "app host" }, [panel]));
  if (!party || party.join_urls.length === 0) {
    panel.append(el("p", { class: "status" }, ["此页面仅在派对主机上提供。"]), el("a", { href: "/" }, ["打开游戏"]));
    return;
  }
  const urls = party.join_urls;
  const canvas = el("canvas", { class: "host-qr", role: "img", "aria-label": "加入网址二维码" });
  const qrError = el("p", { class: "status" }, ["QR 无法编码"]);
  const address = el("code", { class: "host-url" });
  const choices = el("div", { class: "host-choices", role: "group", "aria-label": "选择网络地址" });
  const select = (index: number): void => {
    address.textContent = urls[index];
    try {
      drawQr(canvas, urls[index], 480);
      canvas.hidden = false;
      qrError.hidden = true;
    } catch {
      canvas.hidden = true;
      qrError.hidden = false;
    }
    [...choices.children].forEach((button, item) => button.setAttribute("aria-pressed", String(item === index)));
  };
  urls.forEach((url, index) => {
    const button = el("button", { type: "button" }, [url.replace(/^https?:\/\//, "").replace(/\/$/, "")]);
    button.addEventListener("click", () => select(index));
    choices.append(button);
  });
  panel.append(canvas, qrError, address);
  if (urls.length > 1) panel.append(choices);
  panel.append(
    el("p", { class: "form-intro" }, ["手机连接与本机相同的 Wi-Fi，用相机扫描二维码；本机若弹出 Windows 防火墙提示，请选择允许。"]),
    el("a", { href: "/" }, ["在本机打开游戏"])
  );
  select(0);
}
